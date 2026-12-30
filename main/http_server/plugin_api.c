#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include "plugin_record.h"
#include "plugin_runtime.h"
#include "plugin_signature.h"
#ifdef ESP_PLATFORM
#include "http_server.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#endif

#define PLUGIN_ROOT "/api/plugins"
#ifdef ESP_PLATFORM
#include "plugin_storage.h"
#endif

// Lua source grows when it is escaped as JSON.
#define BODY_LIMIT 24576

// Held while records are read or changed, so that what is stored and what is
// running stay in step. HTTP handlers run on one task, plugin_autostart() on
// another.
static pthread_mutex_t storage_lock = PTHREAD_MUTEX_INITIALIZER;

// Version 1 had the source right after the id and no manifest.
#define V1_HEADER (offsetof(plugin_record_t, id) + ID_LIMIT + 1)

typedef enum { LIST, VALIDATE, INSTALL, ENABLE, DISABLE, REMOVE } operation_t;

static bool valid_id(const char *id, size_t len)
{
    if (!len || len > ID_LIMIT) return false;
    for (size_t i = 0; i < len; ++i) {
        char c = id[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(c >= '0' && c <= '9') && c != '-' && c != '_') return false;
    }
    return true;
}

static bool parse_route(httpd_req_t *req, operation_t *op, char *id)
{
    if (req->method == HTTP_GET && !strcmp(req->uri, PLUGIN_ROOT)) {
        *op = LIST;
    } else if (req->method == HTTP_POST && !strcmp(req->uri, PLUGIN_ROOT "/validate")) {
        *op = VALIDATE;
    } else {
        if (strncmp(req->uri, PLUGIN_ROOT "/", sizeof(PLUGIN_ROOT))) return false;
        const char *path = req->uri + sizeof(PLUGIN_ROOT);
        size_t len = strcspn(path, "/");
        if (!valid_id(path, len)) return false;
        memcpy(id, path, len);
        id[len] = 0;
        const char *suffix = path + len;
        if (req->method == HTTP_PUT && !*suffix) *op = INSTALL;
        else if (req->method == HTTP_DELETE && !*suffix) *op = REMOVE;
        else if (req->method == HTTP_POST && !strcmp(suffix, "/enable")) *op = ENABLE;
        else if (req->method == HTTP_POST && !strcmp(suffix, "/disable")) *op = DISABLE;
        else return false;
    }
    return true;
}

static esp_err_t respond(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_sendstr(req, json);
    // On early rejection, do not reuse a connection with unread body bytes.
    return status[0] == '2' ? err : ESP_FAIL;
}

static esp_err_t reject(httpd_req_t *req, const char *status, const char *message)
{
    char json[96];
    snprintf(json, sizeof(json), "{\"error\":\"%s\"}", message);
    return respond(req, status, json);
}

#define REJECT(status, message) reject(req, status, message)
#define STORAGE_ERROR() REJECT("503 Service Unavailable", "plugin storage unavailable")

// Reads one slot. Version 1 records come back converted, without permissions;
// flash is only updated when the plugin is enabled or disabled.
static esp_err_t load_record(nvs_handle_t handle, const char *key, plugin_record_t *record, size_t *source_len)
{
    size_t size = sizeof(*record);
    esp_err_t err = nvs_get_blob(handle, key, record, &size);
    if (err != ESP_OK) return err;
    if (size <= V1_HEADER || record->enabled > 1 ||
        !valid_id(record->id, strnlen(record->id, sizeof(record->id)))) return ESP_FAIL;
    if (record->version == 1) {
        *source_len = size - V1_HEADER;
        if (*source_len > SOURCE_LIMIT) return ESP_FAIL;
        memmove(record->source, (char *)record + V1_HEADER, *source_len);
        memset(&record->manifest, 0, sizeof(record->manifest));
        strcpy(record->manifest.name, record->id);
        record->verified = 0;
        record->version = RECORD_VERSION;
        return ESP_OK;
    }
    if (record->version != RECORD_VERSION || size <= RECORD_HEADER) return ESP_FAIL;
    *source_len = size - RECORD_HEADER;

    plugin_manifest_t *m = &record->manifest;
    m->name[sizeof(m->name) - 1] = 0;
    m->version[sizeof(m->version) - 1] = 0;
    m->author[sizeof(m->author) - 1] = 0;
    m->description[sizeof(m->description) - 1] = 0;
    for (size_t i = 0; i < PLUGIN_MAX_HOSTS; ++i) m->grants.hosts[i][PLUGIN_HOST_LIMIT] = 0;
    return ESP_OK;
}

static bool add_status(cJSON *item, const char *id)
{
    static const char *const names[] = {
        [PLUGIN_STOPPED] = "stopped", [PLUGIN_RUNNING] = "running", [PLUGIN_FINISHED] = "finished",
        [PLUGIN_FAILED] = "failed", [PLUGIN_HELD] = "held",
    };
    plugin_status_t status;
    plugin_runtime_status(id, &status);
    cJSON *log;
    if (!cJSON_AddBoolToObject(item, "running", status.state == PLUGIN_RUNNING) ||
        !cJSON_AddStringToObject(item, "state", names[status.state]) ||
        !cJSON_AddNumberToObject(item, "memory", status.memory) ||
        !cJSON_AddStringToObject(item, "error", status.error) ||
        !(log = cJSON_AddArrayToObject(item, "log"))) return false;
    unsigned first = status.log_count > PLUGIN_LOG_LINES ? status.log_count - PLUGIN_LOG_LINES : 0;
    for (unsigned i = first; i < status.log_count; ++i) {
        cJSON *line = cJSON_CreateString(status.log[i % PLUGIN_LOG_LINES]);
        if (!line) return false;
        cJSON_AddItemToArray(log, line);
    }
    return true;
}

static esp_err_t list_plugins(httpd_req_t *req, nvs_handle_t handle, plugin_record_t *record)
{
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < PLUGIN_SLOT_COUNT; ++i) {
        const char key[2] = {'0' + i, 0};
        size_t source_len = 0;
        esp_err_t err = load_record(handle, key, record, &source_len);
        if (err == ESP_ERR_NVS_NOT_FOUND) continue;
        if (err != ESP_OK) {
            cJSON_Delete(list);
            return STORAGE_ERROR();
        }
        const plugin_manifest_t *m = &record->manifest;
        cJSON *item = cJSON_CreateObject();
        if (!item || !cJSON_AddItemToArray(list, item) ||
            !cJSON_AddStringToObject(item, "id", record->id) ||
            !cJSON_AddBoolToObject(item, "enabled", record->enabled) ||
            !cJSON_AddBoolToObject(item, "verified", record->verified == 1) ||
            !cJSON_AddNumberToObject(item, "bytes", source_len) ||
            !cJSON_AddStringToObject(item, "name", m->name) ||
            !cJSON_AddStringToObject(item, "version", m->version) ||
            !cJSON_AddStringToObject(item, "author", m->author) ||
            !cJSON_AddStringToObject(item, "description", m->description) ||
            !plugin_add_grants(item, "permissions", &m->grants) ||
            !add_status(item, record->id)) {
            cJSON_Delete(list);
            return REJECT("503 Service Unavailable", "out of memory");
        }
    }
    char *json = cJSON_PrintUnformatted(list);
    cJSON_Delete(list);
    if (!json) return REJECT("503 Service Unavailable", "out of memory");
    esp_err_t err = respond(req, "200 OK", json);
    cJSON_free(json);
    return err;
}

// Enabled plugins other than this one, or -1 if the storage can't be read.
static int count_other_enabled(nvs_handle_t handle, plugin_record_t *record, const char *id)
{
    int count = 0;
    for (int i = 0; i < PLUGIN_SLOT_COUNT; ++i) {
        const char key[2] = {'0' + i, 0};
        size_t source_len = 0;
        esp_err_t err = load_record(handle, key, record, &source_len);
        if (err == ESP_ERR_NVS_NOT_FOUND) continue;
        if (err != ESP_OK) return -1;
        if (record->enabled && strcmp(record->id, id)) ++count;
    }
    return count;
}

// Forgets what the previous plugin in this slot saved.
static bool erase_plugin_data(const char *key)
{
    plugin_runtime_forget(key[0]);
    nvs_handle_t handle;
    if (nvs_open_from_partition(PLUGIN_PARTITION, PLUGIN_DATA_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_erase_key(handle, key);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
}

static esp_err_t manage(httpd_req_t *req, nvs_handle_t handle, plugin_record_t *record,
                        operation_t op, const char *id, const plugin_record_t *incoming, size_t incoming_len)
{
    if (op == LIST) return list_plugins(req, handle, record);

    int others = op == ENABLE ? count_other_enabled(handle, record, id) : 0;
    if (others < 0) return STORAGE_ERROR();

    char free_slot = 0;
    char key[2] = {0};
    for (int i = 0; i < PLUGIN_SLOT_COUNT; ++i) {
        key[0] = '0' + i;
        size_t source_len = 0;
        esp_err_t err = load_record(handle, key, record, &source_len);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            if (!free_slot) free_slot = key[0];
            continue;
        }
        if (err != ESP_OK) return STORAGE_ERROR();
        if (strcmp(record->id, id)) continue;
        if (op == INSTALL) return REJECT("409 Conflict", "plugin already installed");
        if (op == ENABLE) {
            if (!plugin_grants_supported(&record->manifest.grants))
                return REJECT("409 Conflict", "this firmware can't provide all its permissions yet");
            if (others >= PLUGIN_RUN_MAX) return REJECT("409 Conflict", "two plugins are already enabled");
        } else if (!plugin_runtime_stop(id)) {
            return REJECT("503 Service Unavailable", "plugin is busy, try again");
        }
        if (op == REMOVE) {
            err = nvs_erase_key(handle, key);
        } else if (record->enabled != (op == ENABLE)) {
            record->enabled = op == ENABLE;
            err = nvs_set_blob(handle, key, record, RECORD_HEADER + source_len);
        }
        if (err != ESP_OK || nvs_commit(handle) != ESP_OK) return STORAGE_ERROR();
        // Also restarts a plugin that failed or was held after a crash
        if (op == ENABLE && !plugin_runtime_start(key[0], record, source_len))
            return REJECT("503 Service Unavailable", "not enough memory to start the plugin");
        if (op == REMOVE) erase_plugin_data(key); // INSTALL makes sure of it
        return respond(req, "200 OK", "{\"ok\":true}");
    }
    if (op != INSTALL) return REJECT("404 Not Found", "plugin not found");
    if (!free_slot) return REJECT("507 Insufficient Storage", "no free slots");
    key[0] = free_slot;
    if (!erase_plugin_data(key)) return STORAGE_ERROR();
    if (nvs_set_blob(handle, key, incoming, RECORD_HEADER + incoming_len) != ESP_OK || nvs_commit(handle) != ESP_OK)
        return STORAGE_ERROR();
    return respond(req, "201 Created", "{\"enabled\":false,\"running\":false}");
}

// cJSON recurses once per level and would accept enough of them to overflow
// the HTTP task stack. A package needs three.
static bool nesting_ok(const char *json, size_t len)
{
    int depth = 0;
    bool in_string = false;
    for (size_t i = 0; i < len; ++i) {
        char c = json[i];
        if (in_string) {
            if (c == '\\') ++i;
            else if (c == '"') in_string = false;
        } else if (c == '"') {
            in_string = true;
        } else if (c == '{' || c == '[') {
            if (++depth > 4) return false;
        } else if (c == '}' || c == ']') {
            --depth;
        }
    }
    return true;
}

// Without a signature the plugin counts as sideloaded. A wrong one is refused.
static const char *check_signature(const cJSON *package, plugin_record_t *record, size_t source_len)
{
    const cJSON *signature = cJSON_GetObjectItemCaseSensitive(package, "signature");
    if (!signature) return NULL;
    uint8_t bytes[PLUGIN_SIGNATURE_BYTES];
    if (!cJSON_IsString(signature) || !plugin_parse_signature(signature->valuestring, bytes)) return "invalid signature";
    const cJSON *manifest = cJSON_GetObjectItemCaseSensitive(package, "manifest");
    size_t len = 0;
    char *text = plugin_signed_text(record, cJSON_GetObjectItemCaseSensitive(manifest, "permissions"), source_len, &len);
    if (!text) return "out of memory";
    record->verified = plugin_verify(text, len, bytes);
    free(text);
    return record->verified ? NULL : "invalid signature";
}

// {"manifest": {...}, "approved": [...], "source": "...", "signature": "..."}
// "approved" has to repeat the manifest's permissions, with any hosts in the
// same order. A client must only send it after the user agreed to that list.
// Without an id the package is only checked, which needs neither "approved"
// nor "signature". Returns NULL, or the reason the package was refused.
static const char *parse_package(const cJSON *package, const char *id, plugin_record_t *record, size_t *source_len)
{
    memset(record, 0, sizeof(*record));
    record->version = RECORD_VERSION;
    const char *problem = plugin_parse_manifest(cJSON_GetObjectItemCaseSensitive(package, "manifest"), &record->manifest);
    if (problem) return problem;

    if (id) {
        strcpy(record->id, id);
        plugin_grants_t approved;
        if (!plugin_parse_grants(cJSON_GetObjectItemCaseSensitive(package, "approved"), &approved) ||
            memcmp(&approved, &record->manifest.grants, sizeof(approved))) return "permissions not approved";
    }

    const cJSON *source = cJSON_GetObjectItemCaseSensitive(package, "source");
    if (!cJSON_IsString(source) || !source->valuestring[0]) return "empty source";
    *source_len = strlen(source->valuestring);
    if (*source_len > SOURCE_LIMIT) return "source exceeds 8192 bytes";
    problem = plugin_runtime_check(source->valuestring, *source_len);
    if (problem) return problem;
    memcpy(record->source, source->valuestring, *source_len);
    return id ? check_signature(package, record, *source_len) : NULL;
}

// Reads and checks the request body. On failure *result holds the outcome of
// the error response that was sent.
static bool receive_package(httpd_req_t *req, const char *id, plugin_record_t *record,
                            size_t *source_len, esp_err_t *result)
{
    if (!req->content_len) {
        *result = REJECT("400 Bad Request", "empty body");
        return false;
    }
    if (req->content_len > BODY_LIMIT) {
        *result = REJECT("413 Payload Too Large", "package exceeds 24576 bytes");
        return false;
    }
    char *body = PLUGIN_MALLOC(req->content_len);
    if (!body) {
        *result = REJECT("503 Service Unavailable", "out of memory");
        return false;
    }
    for (size_t offset = 0; offset < req->content_len;) {
        int n = httpd_req_recv(req, body + offset, req->content_len - offset);
        if (n <= 0) {
            free(body);
            *result = REJECT("400 Bad Request", "incomplete upload");
            return false;
        }
        offset += n;
    }
    cJSON *package = nesting_ok(body, req->content_len) ? cJSON_ParseWithLength(body, req->content_len) : NULL;
    free(body);
    if (!package) {
        *result = REJECT("400 Bad Request", "invalid JSON");
        return false;
    }
    const char *problem = parse_package(package, id, record, source_len);
    cJSON_Delete(package);
    if (problem) {
        *result = REJECT("422 Unprocessable Entity", problem);
        return false;
    }
    return true;
}

// Latches initialization failures until reboot. Storage lock held.
static esp_err_t mount_storage(void)
{
    static bool attempted;
    static esp_err_t status = ESP_FAIL;
    if (!attempted) {
        attempted = true;
        status = plugin_storage_init();
    }
    return status;
}

static esp_err_t plugin_request(httpd_req_t *req)
{
    if (is_network_allowed(req) != ESP_OK) return REJECT("401 Unauthorized", "unauthorized");
    // Not a secret. Browsers ask before another website may send this header,
    // and set_cors_headers() doesn't allow it: keep it off that list.
    char marker[2];
    if (httpd_req_get_hdr_value_str(req, "X-Forge-Plugins", marker, sizeof(marker)) != ESP_OK || strcmp(marker, "1"))
        return REJECT("403 Forbidden", "X-Forge-Plugins header missing");

    operation_t op;
    char id[ID_LIMIT + 1] = {0};
    if (!parse_route(req, &op, id)) return REJECT("400 Bad Request", "invalid plugin path");
    plugin_record_t *incoming = NULL;
    size_t incoming_len = 0;
    if (op == INSTALL || op == VALIDATE) {
        incoming = PLUGIN_MALLOC(sizeof(*incoming));
        if (!incoming) return REJECT("503 Service Unavailable", "out of memory");
        esp_err_t outcome = ESP_FAIL;
        bool ok = receive_package(req, op == INSTALL ? id : NULL, incoming, &incoming_len, &outcome);
        if (!ok || op == VALIDATE) {
            free(incoming);
            return ok ? respond(req, "200 OK", "{\"valid\":true}") : outcome;
        }
    } else if (req->content_len) return REJECT("400 Bad Request", "unexpected body");

    // Never claim flash on an unauthorized request.
    pthread_mutex_lock(&storage_lock);
    plugin_record_t *record = PLUGIN_MALLOC(sizeof(*record));
    nvs_handle_t handle;
    esp_err_t result;
    if (record && mount_storage() == ESP_OK &&
        nvs_open_from_partition(PLUGIN_PARTITION, "lua", NVS_READWRITE, &handle) == ESP_OK) {
        result = manage(req, handle, record, op, id, incoming, incoming_len);
        nvs_close(handle);
    } else {
        result = STORAGE_ERROR();
    }
    pthread_mutex_unlock(&storage_lock);
    free(record);
    free(incoming);
    return result;
}

void plugin_autostart(bool hold)
{
    if (!plugin_storage_claimed()) return;

    pthread_mutex_lock(&storage_lock);
    plugin_record_t *record = PLUGIN_MALLOC(sizeof(*record));
    nvs_handle_t handle;
    if (record && mount_storage() == ESP_OK &&
        nvs_open_from_partition(PLUGIN_PARTITION, "lua", NVS_READONLY, &handle) == ESP_OK) {
        for (int i = 0; i < PLUGIN_SLOT_COUNT; ++i) {
            const char key[2] = {'0' + i, 0};
            size_t source_len = 0;
            if (load_record(handle, key, record, &source_len) != ESP_OK || !record->enabled ||
                !plugin_grants_supported(&record->manifest.grants)) continue;
            if (hold) plugin_runtime_hold(key[0], record);
            else plugin_runtime_start(key[0], record, source_len);
        }
        nvs_close(handle);
    }
    pthread_mutex_unlock(&storage_lock);
    free(record);
}

esp_err_t plugin_register(httpd_handle_t server)
{
    const httpd_uri_t routes[] = {
        {.uri = PLUGIN_ROOT, .method = HTTP_GET, .handler = plugin_request},
        {.uri = PLUGIN_ROOT "/*", .method = HTTP_PUT, .handler = plugin_request},
        {.uri = PLUGIN_ROOT "/*", .method = HTTP_POST, .handler = plugin_request},
        {.uri = PLUGIN_ROOT "/*", .method = HTTP_DELETE, .handler = plugin_request},
    };
    for (size_t i = 0; i < sizeof(routes)/sizeof(routes[0]); ++i) {
        if (httpd_register_uri_handler(server, &routes[i]) != ESP_OK) return ESP_FAIL;
    }
    return ESP_OK;
}
