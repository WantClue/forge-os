#include "forge_lua.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#define LUA_HEAP_LIMIT (64u * 1024u)
#define LUA_INSTRUCTION_LIMIT 50000
static const char *TAG = "forge_lua";

// Firmware-owned source only. This is not a sandbox for untrusted plugins.
static const char smoke_script[] =
    "local values = {6, 7}\n"
    "return string.format('%d', math.floor(values[1] * values[2])) == '42' "
    "and table.concat(values, ',') == '6,7'";

typedef struct {
    size_t used;
    size_t peak;
} lua_budget_t;

static void *limited_alloc(void *ud, void *ptr, size_t old_size, size_t size)
{
    lua_budget_t *budget = ud;
    // For new allocations Lua passes a type tag, not a byte count.
    size_t remaining = budget->used - (ptr ? old_size : 0);
    if (!size) {
        free(ptr);
        budget->used = remaining;
        return NULL;
    }
    if (size > LUA_HEAP_LIMIT - remaining) {
        return NULL;
    }
    void *result = realloc(ptr, size);
    if (result) {
        budget->used = remaining + size;
        if (budget->used > budget->peak) {
            budget->peak = budget->used;
        }
    }
    return result;
}

static void stop_script(lua_State *L, lua_Debug *ar)
{
    (void)ar;
    luaL_error(L, "instruction limit exceeded");
}

// Library initialization also allocates, so run it inside lua_pcall.
static int prepare(lua_State *L)
{
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    return 0;
}

static int run_script(const char *source)
{
    lua_budget_t budget = {0};
    lua_State *L = lua_newstate(limited_alloc, &budget, luaL_makeseed(NULL));
    if (!L) {
        return LUA_ERRMEM;
    }
    lua_pushcfunction(L, prepare);
    int status = lua_pcall(L, 0, 0, 0);
    if (status == LUA_OK) {
        status = luaL_loadbufferx(L, source, strlen(source), "@smoke.lua", "t");
    }
    if (status == LUA_OK) {
        lua_sethook(L, stop_script, LUA_MASKCOUNT, LUA_INSTRUCTION_LIMIT);
        status = lua_pcall(L, 0, 1, 0);
        if (status == LUA_OK && !(lua_isboolean(L, -1) && lua_toboolean(L, -1))) {
            status = LUA_ERRRUN;
        }
    }
    lua_close(L);
    ESP_LOGI(TAG, "Lua peak allocation: %u bytes", (unsigned)budget.peak);
    return status;
}

static void smoke_task(void *arg)
{
    (void)arg;
    int status = run_script(smoke_script);
    if (status == LUA_OK) {
        ESP_LOGI(TAG, "Forge Lua smoke test passed");
    } else {
        ESP_LOGW(TAG, "Lua smoke test failed (status %d)", status);
    }
    vTaskDelete(NULL);
}

void forge_lua_start(void)
{
    if (xTaskCreate(smoke_task, "forge_lua", 8192, NULL, 1, NULL) != pdPASS) {
        ESP_LOGW(TAG, "Skipping Lua test: task allocation failed");
    }
}
