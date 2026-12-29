#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "plugin_validate.h"
#ifdef ESP_PLATFORM
#include "http_server.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#endif

#define PLUGIN_ROOT "/api/plugins"
#define PLUGIN_PARTITION "plugins"
#ifdef ESP_PLATFORM
#include "plugin_storage.h"
#endif
#define SLOT_COUNT 8
#define ID_LIMIT 24
#define SOURCE_LIMIT 8192

// One blob per slot keeps the source and its desired state together.
// HTTP handlers are serialized on the server task. No VM executes these blobs.
typedef struct {
    uint8_t version;
    uint8_t enabled;
    char id[ID_LIMIT + 1];
    char source[SOURCE_LIMIT];
} plugin_record_t;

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

#define REJECT(status, message) respond(req, status, "{\"error\":\"" message "\"}")
#define STORAGE_ERROR() REJECT("503 Service Unavailable", "plugin storage unavailable")

static esp_err_t manage(httpd_req_t *req, nvs_handle_t handle, plugin_record_t *record,
                        operation_t op, const char *id, const char *source)
{
    char json[1024] = "[";
    size_t pos = 1;
    char free_slot = 0;
    char key[2] = {0};
    for (int i = 0; i < SLOT_COUNT; ++i) {
        key[0] = '0' + i;
        size_t size = sizeof(*record);
        esp_err_t err = nvs_get_blob(handle, key, record, &size);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            if (!free_slot) free_slot = key[0];
            continue;
        }
        if (err != ESP_OK || size <= offsetof(plugin_record_t, source) || record->version != 1 ||
            record->enabled > 1 || !valid_id(record->id, strnlen(record->id, sizeof(record->id)))) {
            return STORAGE_ERROR();
        }
        if (op == LIST) {
            int n = snprintf(json + pos, sizeof(json) - pos,
                "%s{\"id\":\"%s\",\"enabled\":%s,\"running\":false,\"bytes\":%u}",
                pos == 1 ? "" : ",", record->id, record->enabled ? "true" : "false",
                (unsigned)(size - offsetof(plugin_record_t, source)));
            if (n < 0 || (size_t)n >= sizeof(json) - pos - 1) return STORAGE_ERROR();
            pos += n;
            continue;
        }
        if (strcmp(record->id, id)) continue;
        if (op == INSTALL) return REJECT("409 Conflict", "plugin already installed");
        if (op == REMOVE) {
            err = nvs_erase_key(handle, key);
        } else if (record->enabled != (op == ENABLE)) {
            record->enabled = op == ENABLE;
            err = nvs_set_blob(handle, key, record, size);
        }
        if (err != ESP_OK || nvs_commit(handle) != ESP_OK) return STORAGE_ERROR();
        return respond(req, "200 OK", "{\"ok\":true}");
    }
    if (op == LIST) {
        json[pos] = ']';
        json[pos+1] = 0;
        return respond(req, "200 OK", json);
    }
    if (op != INSTALL) return REJECT("404 Not Found", "plugin not found");
    if (!free_slot) return REJECT("507 Insufficient Storage", "no free slots");
    key[0] = free_slot;
    memset(record, 0, sizeof(*record));
    record->version = 1;
    strcpy(record->id, id);
    memcpy(record->source, source, req->content_len);
    size_t size = offsetof(plugin_record_t, source) + req->content_len;
    if (nvs_set_blob(handle, key, record, size) != ESP_OK || nvs_commit(handle) != ESP_OK)
        return STORAGE_ERROR();
    return respond(req, "201 Created", "{\"enabled\":false,\"running\":false}");
}

static esp_err_t plugin_request(httpd_req_t *req)
{
    const char *expected = CONFIG_FORGE_PLUGIN_TOKEN;
    char token[65] = {0};
    size_t len = strlen(expected);
    if (len < 32 || len >= sizeof(token))
        return REJECT("503 Service Unavailable", "plugin API not configured");
    if (is_network_allowed(req) != ESP_OK ||
        httpd_req_get_hdr_value_str(req, "X-Forge-Token", token, sizeof(token)) != ESP_OK)
        return REJECT("401 Unauthorized", "unauthorized");
    unsigned diff = 0;
    for (size_t i = 0; i <= len; ++i) diff |= token[i] ^ expected[i];
    if (diff) return REJECT("401 Unauthorized", "unauthorized");

    operation_t op;
    char id[ID_LIMIT + 1] = {0};
    if (!parse_route(req, &op, id)) return REJECT("400 Bad Request", "invalid plugin path");
    char *source = NULL;
    if (op == INSTALL || op == VALIDATE) {
        if (!req->content_len) return REJECT("400 Bad Request", "empty source");
        if (req->content_len > SOURCE_LIMIT) return REJECT("413 Payload Too Large", "source exceeds 8192 bytes");
        source = malloc(req->content_len);
        if (!source) return REJECT("503 Service Unavailable", "out of memory");
        for (size_t offset = 0; offset < req->content_len;) {
            int n = httpd_req_recv(req, source + offset, req->content_len - offset);
            if (n <= 0) {
                free(source);
                return REJECT("400 Bad Request", "incomplete upload");
            }
            offset += n;
        }
        int result = plugin_validate(source, req->content_len);
        if (op == VALIDATE || result != LUA_OK) {
            free(source);
            if (result == LUA_ERRMEM) return REJECT("422 Unprocessable Entity", "parser memory limit");
            if (result != LUA_OK) return REJECT("422 Unprocessable Entity", "invalid Lua source");
            return respond(req, "200 OK", "{\"valid\":true}");
        }
    } else if (req->content_len) return REJECT("400 Bad Request", "unexpected body");

    // HTTP handlers run serially. Never block miner startup or claim flash
    // on an unauthorized request. Latch initialization failures until reboot.
    static bool attempted;
    static esp_err_t storage_status = ESP_FAIL;
    if (!attempted) {
        attempted = true;
        storage_status = plugin_storage_init();
    }
    if (storage_status != ESP_OK) {
        free(source);
        return STORAGE_ERROR();
    }
    plugin_record_t *record = malloc(sizeof(*record));
    nvs_handle_t handle;
    esp_err_t result;
    if (record && nvs_open_from_partition(PLUGIN_PARTITION, "lua", NVS_READWRITE, &handle) == ESP_OK) {
        result = manage(req, handle, record, op, id, source);
        nvs_close(handle);
    } else {
        result = STORAGE_ERROR();
    }
    free(record);
    free(source);
    return result;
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
