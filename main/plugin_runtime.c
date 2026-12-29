#include "plugin_runtime.h"

#include <pthread.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "global_state.h"
#include "nvs.h"
#include "plugin_vm.h"
#include "system.h"

// Lua's parser recurses, so it needs a large stack. Internal RAM is scarce
// while mining, so that stack is in PSRAM. PSRAM is unreachable during flash
// access: nothing running on it may read or write flash, NVS included.
#define LUA_STACK 24576
#define LUA_STACK_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
// Writes plugin data on the plugin task's behalf, from internal RAM.
#define SAVE_STACK 4096
#define POLL_MS 250
#define STOP_TIMEOUT_MS 5000
#define SAVE_INTERVAL_MS 60000 // at most one flash write per minute and plugin

static const char *TAG = "plugins";

typedef struct {
    char id[ID_LIMIT + 1]; // empty: free
    char key;              // storage slot
    volatile bool stop;
    // Waiting to be started, owned by whoever takes them
    plugin_record_t *record;
    plugin_vm_t *new_vm;
    size_t source_len;
    plugin_status_t status;
    // Only touched by the plugin task
    plugin_vm_t *vm;
    int64_t next_save_ms;
} run_slot_t;

static GlobalState *miner;
static TaskHandle_t task;
static run_slot_t slots[PLUGIN_RUN_MAX];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; // guards slots

// ---------- What a plugin can reach ----------

static int64_t host_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void host_breathe(void)
{
    vTaskDelay(1);
}

static void host_log(plugin_vm_t *vm, const char *line)
{
    run_slot_t *slot = vm->user;
    char text[PLUGIN_LOG_WIDTH];
    snprintf(text, sizeof(text), "%s", line);
    for (char *c = text; *c; ++c) if ((unsigned char)*c < 0x20 || *c == 0x7f) *c = ' ';

    pthread_mutex_lock(&lock);
    memcpy(slot->status.log[slot->status.log_count++ % PLUGIN_LOG_LINES], text, sizeof(text));
    pthread_mutex_unlock(&lock);
    ESP_LOGI(TAG, "[%s] %s", slot->id, text);
}

static uint32_t blocks_found(void)
{
    system_block_info_t info;
    SYSTEM_get_block_info(miner, &info);
    return (uint32_t)info.count;
}

static void host_stats(plugin_stats_t *out)
{
    const PowerManagementModule *power = &miner->POWER_MANAGEMENT_MODULE;
    const SystemModule *system = &miner->SYSTEM_MODULE;
    out->hashrate = miner->HASHRATE_MONITOR_MODULE.hashrate;
    out->power = power->power;
    out->temp = power->chip_temp[0] > power->chip_temp[1] ? power->chip_temp[0] : power->chip_temp[1];
    out->vr_temp = power->vr_temp;
    out->best_diff = (float)system->best_nonce_diff;
    out->shares_accepted = (uint32_t)system->shares_accepted;
    out->shares_rejected = (uint32_t)system->shares_rejected;
    out->blocks_found = blocks_found();
    out->uptime = (uint32_t)((esp_timer_get_time() - system->start_time) / 1000000);
}

static void host_blink(void)
{
    SYSTEM_blink_led(miner);
}

static const plugin_host_t host = {
    .now_ms = host_now_ms,
    .breathe = host_breathe,
    .log = host_log,
    .stats = host_stats,
    .blink = host_blink,
};

// ---------- Saved data ----------

static struct {
    TaskHandle_t task;
    SemaphoreHandle_t done;
    char key;
    const void *data;
    size_t len;
    esp_err_t err;
} saver;

static void save_task(void *arg)
{
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const char key[2] = {saver.key, 0};
        nvs_handle_t handle;
        saver.err = nvs_open_from_partition(PLUGIN_PARTITION, PLUGIN_DATA_NAMESPACE, NVS_READWRITE, &handle);
        if (saver.err == ESP_OK) {
            saver.err = nvs_set_blob(handle, key, saver.data, saver.len);
            if (saver.err == ESP_OK) saver.err = nvs_commit(handle);
            nvs_close(handle);
        }
        xSemaphoreGive(saver.done);
    }
}

static bool start_saver(void)
{
    if (saver.task) return true;
    if (!saver.done) saver.done = xSemaphoreCreateBinary();
    if (saver.done && xTaskCreate(save_task, "plugin_save", SAVE_STACK, NULL, 1, &saver.task) == pdPASS) return true;
    saver.task = NULL;
    return false;
}

// Reads flash: only for callers with an internal stack.
static void load_store(plugin_vm_t *vm, char slot_key)
{
    nvs_handle_t handle;
    if (nvs_open_from_partition(PLUGIN_PARTITION, PLUGIN_DATA_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) return;
    const char key[2] = {slot_key, 0};
    size_t len = sizeof(vm->store);
    if (nvs_get_blob(handle, key, vm->store, &len) == ESP_OK) {
        vm->store_len = len;
        vm->has_store = true;
    }
    nvs_close(handle);
}

// ---------- Plugin task ----------

static void save_store(run_slot_t *slot, bool now)
{
    plugin_vm_t *vm = slot->vm;
    if (!vm->store_dirty || (!now && host_now_ms() < slot->next_save_ms)) return;
    vm->store_dirty = false;
    slot->next_save_ms = host_now_ms() + SAVE_INTERVAL_MS;

    saver.key = slot->key;
    saver.data = vm->store;
    saver.len = vm->store_len;
    xTaskNotifyGive(saver.task);
    xSemaphoreTake(saver.done, portMAX_DELAY);
    if (saver.err != ESP_OK) ESP_LOGW(TAG, "[%s] data not saved: %s", slot->id, esp_err_to_name(saver.err));
}

static void close_vm(run_slot_t *slot)
{
    if (!slot->vm) return;
    save_store(slot, true);
    plugin_vm_close(slot->vm);
    heap_caps_free(slot->vm);
    slot->vm = NULL;
}

static void end_plugin(run_slot_t *slot, plugin_state_t state)
{
    char error[PLUGIN_ERROR_SIZE];
    snprintf(error, sizeof(error), "%s", state == PLUGIN_FAILED ? slot->vm->error : "");
    // Save before the new state is visible: from then on the plugin can be
    // started again, which reads the saved data.
    close_vm(slot);
    pthread_mutex_lock(&lock);
    slot->status.state = state;
    slot->status.memory = 0;
    memcpy(slot->status.error, error, sizeof(error));
    pthread_mutex_unlock(&lock);
    if (state == PLUGIN_FAILED) ESP_LOGW(TAG, "[%s] stopped: %s", slot->id, error);
}

static void step(run_slot_t *slot, bool block, uint32_t blocks)
{
    pthread_mutex_lock(&lock);
    bool stop = slot->stop;
    plugin_record_t *record = slot->record;
    plugin_vm_t *new_vm = slot->new_vm;
    size_t source_len = slot->source_len;
    slot->record = NULL;
    slot->new_vm = NULL;
    pthread_mutex_unlock(&lock);

    if (stop) {
        heap_caps_free(record);
        heap_caps_free(new_vm);
        close_vm(slot);
        ESP_LOGI(TAG, "[%s] stopped", slot->id);
        pthread_mutex_lock(&lock);
        memset(slot, 0, sizeof(*slot)); // tells plugin_runtime_stop() we're done
        pthread_mutex_unlock(&lock);
        return;
    }

    bool ok = true;
    if (record) {
        ESP_LOGI(TAG, "[%s] starting", slot->id);
        slot->vm = new_vm;
        slot->next_save_ms = 0;
        ok = plugin_vm_open(slot->vm, record->source, source_len);
        heap_caps_free(record);
        ESP_LOGI(TAG, "task stack minimum free: %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    } else if (slot->vm) {
        ok = plugin_vm_tick(slot->vm) && (!block || plugin_vm_block(slot->vm, blocks));
    }
    if (!slot->vm) return;

    // A stop request also ends a running callback; the next round handles it.
    if (!ok && !slot->stop) {
        end_plugin(slot, PLUGIN_FAILED);
    } else if (ok && plugin_vm_idle(slot->vm)) {
        end_plugin(slot, PLUGIN_FINISHED);
    } else {
        save_store(slot, false);
        pthread_mutex_lock(&lock);
        slot->status.memory = slot->vm->budget.used;
        pthread_mutex_unlock(&lock);
    }
}

static void plugin_task(void *arg)
{
    (void)arg;
    uint32_t known_blocks = blocks_found();
    while (1) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(POLL_MS));
        uint32_t blocks = blocks_found();
        bool block = blocks > known_blocks; // the count can also be reset to 0
        known_blocks = blocks;
        for (int i = 0; i < PLUGIN_RUN_MAX; ++i) step(&slots[i], block, blocks);
    }
}

// ---------- Called by the storage side ----------

void plugin_runtime_init(void *global_state)
{
    miner = global_state;
}

bool plugin_runtime_unsafe_boot(void)
{
    if (miner->SYSTEM_MODULE.overheat_mode) return true;
    switch (esp_reset_reason()) {
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
            return true;
        default:
            return false;
    }
}

// Lock held. Finds the plugin's slot, or claims a free one if asked to.
static run_slot_t *find_slot(const char *id, bool claim)
{
    run_slot_t *free_slot = NULL;
    for (int i = 0; i < PLUGIN_RUN_MAX; ++i) {
        if (!strcmp(slots[i].id, id)) return &slots[i];
        if (!slots[i].id[0]) free_slot = &slots[i];
    }
    if (!claim || !free_slot) return NULL;
    memset(free_slot, 0, sizeof(*free_slot));
    strcpy(free_slot->id, id);
    return free_slot;
}

bool plugin_runtime_start(char key, const plugin_record_t *record, size_t source_len)
{
    uint16_t caps = record->manifest.grants.caps;
    if (!task && xTaskCreateWithCaps(plugin_task, "plugins", LUA_STACK, NULL, 1, &task, LUA_STACK_CAPS) != pdPASS) {
        ESP_LOGE(TAG, "No memory for the plugin task");
        task = NULL;
        return false;
    }
    if ((caps & PLUGIN_CAP_STORAGE) && !start_saver()) {
        ESP_LOGE(TAG, "No memory for the save task");
        return false;
    }

    pthread_mutex_lock(&lock);
    run_slot_t *slot = find_slot(record->id, true);
    bool running = slot && slot->status.state == PLUGIN_RUNNING;
    pthread_mutex_unlock(&lock);
    if (!slot || running) return running;

    size_t size = RECORD_HEADER + source_len;
    plugin_record_t *copy = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    plugin_vm_t *vm = heap_caps_calloc(1, sizeof(*vm), MALLOC_CAP_SPIRAM);
    bool ok = copy && vm;
    if (ok) {
        memcpy(copy, record, size);
        vm->host = &host;
        vm->user = slot;
        vm->caps = caps;
        vm->stop = &slot->stop;
        if (caps & PLUGIN_CAP_STORAGE) load_store(vm, key);
    } else {
        heap_caps_free(copy);
        heap_caps_free(vm);
    }

    pthread_mutex_lock(&lock);
    if (ok) {
        memset(&slot->status, 0, sizeof(slot->status));
        slot->status.state = PLUGIN_RUNNING;
        slot->key = key;
        slot->record = copy;
        slot->new_vm = vm;
        slot->source_len = source_len;
    } else if (slot->status.state == PLUGIN_STOPPED) {
        memset(slot, 0, sizeof(*slot)); // claimed above
    }
    pthread_mutex_unlock(&lock);
    if (ok) xTaskNotifyGive(task);
    return ok;
}

void plugin_runtime_hold(char key, const plugin_record_t *record)
{
    pthread_mutex_lock(&lock);
    run_slot_t *slot = find_slot(record->id, true);
    if (slot && slot->status.state == PLUGIN_STOPPED) {
        slot->key = key;
        slot->status.state = PLUGIN_HELD;
    }
    pthread_mutex_unlock(&lock);
}

bool plugin_runtime_stop(const char *id)
{
    for (int waited = 0; ; waited += 10) {
        pthread_mutex_lock(&lock);
        run_slot_t *slot = find_slot(id, false);
        if (slot && !task) { // only held plugins exist without a task
            memset(slot, 0, sizeof(*slot));
            slot = NULL;
        }
        if (slot) slot->stop = true;
        pthread_mutex_unlock(&lock);
        if (!slot) return true;
        if (waited >= STOP_TIMEOUT_MS) return false;
        xTaskNotifyGive(task);
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void plugin_runtime_status(const char *id, plugin_status_t *out)
{
    memset(out, 0, sizeof(*out));
    pthread_mutex_lock(&lock);
    const run_slot_t *slot = find_slot(id, false);
    if (slot) *out = slot->status;
    pthread_mutex_unlock(&lock);
}

// ---------- Syntax check ----------

typedef struct {
    const char *source;
    size_t len;
    const char *problem;
    SemaphoreHandle_t done;
    StaticSemaphore_t done_buffer;
} check_t;

static void check_task(void *arg)
{
    check_t *check = arg;
    check->problem = plugin_syntax_problem(check->source, check->len);
    xSemaphoreGive(check->done);
    while (1) vTaskSuspend(NULL); // deleted by the caller
}

const char *plugin_runtime_check(const char *source, size_t len)
{
    check_t check = {.source = source, .len = len};
    check.done = xSemaphoreCreateBinaryStatic(&check.done_buffer);
    TaskHandle_t handle;
    if (xTaskCreateWithCaps(check_task, "plugin_check", LUA_STACK, &check, uxTaskPriorityGet(NULL),
                            &handle, LUA_STACK_CAPS) != pdPASS) return "out of memory";
    // Parsing at most 8 KB always ends; nothing is executed.
    xSemaphoreTake(check.done, portMAX_DELAY);
    vTaskDeleteWithCaps(handle);
    return check.problem;
}
