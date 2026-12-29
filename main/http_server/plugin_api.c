#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "plugin_validate.h"
#include "plugin_manifest.h"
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

// Lua source grows when it is escaped as JSON.
#define BODY_LIMIT 24576

// One blob per slot keeps the source, its manifest and its desired state
// together. HTTP handlers are serialized on the server task. No VM executes
// these blobs yet.
typedef struct {
    uint8_t version;
    uint8_t enabled;
    char id[ID_LIMIT + 1];
    plugin_manifest_t manifest; // grants hold what the user approved
    char source[SOURCE_LIMIT];
} plugin_record_t;
#define RECORD_VERSION 2
#define RECORD_HEADER offsetof(plugin_record_t, source)
_Static_assert(RECORD_HEADER == 530, "stored record layout changed");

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

static esp_err_t list_plugins(httpd_req_t *req, nvs_handle_t handle, plugin_record_t *record)
{
    cJSON *list = cJSON_CreateArray();
    for (int i = 0; i < SLOT_COUNT; ++i) {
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
            !cJSON_AddBoolToObject(item, "running", false) ||
            !cJSON_AddNumberToObject(item, "bytes", source_len) ||
            !cJSON_AddStringToObject(item, "name", m->name) ||
            !cJSON_AddStringToObject(item, "version", m->version) ||
            !cJSON_AddStringToObject(item, "author", m->author) ||
            !cJSON_AddStringToObject(item, "description", m->description) ||
            !plugin_add_grants(item, "permissions", &m->grants)) {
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

static esp_err_t manage(httpd_req_t *req, nvs_handle_t handle, plugin_record_t *record,
                        operation_t op, const char *id, const plugin_record_t *incoming, size_t incoming_len)
{
    if (op == LIST) return list_plugins(req, handle, record);

    char free_slot = 0;
    char key[2] = {0};
    for (int i = 0; i < SLOT_COUNT; ++i) {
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
        if (op == REMOVE) {
            err = nvs_erase_key(handle, key);
        } else if (record->enabled != (op == ENABLE)) {
            record->enabled = op == ENABLE;
            err = nvs_set_blob(handle, key, record, RECORD_HEADER + source_len);
        }
        if (err != ESP_OK || nvs_commit(handle) != ESP_OK) return STORAGE_ERROR();
        return respond(req, "200 OK", "{\"ok\":true}");
    }
    if (op != INSTALL) return REJECT("404 Not Found", "plugin not found");
    if (!free_slot) return REJECT("507 Insufficient Storage", "no free slots");
    key[0] = free_slot;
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

// {"manifest": {...}, "approved": [...], "source": "..."}
// "approved" has to repeat the manifest's permissions, with any hosts in the
// same order. A client must only send it after the user agreed to that list.
// Returns NULL, or the reason the package was refused.
static const char *parse_package(const cJSON *package, bool need_approval, plugin_record_t *record, size_t *source_len)
{
    memset(record, 0, sizeof(*record));
    record->version = RECORD_VERSION;
    const char *problem = plugin_parse_manifest(cJSON_GetObjectItemCaseSensitive(package, "manifest"), &record->manifest);
    if (problem) return problem;

    if (need_approval) {
        plugin_grants_t approved;
        if (!plugin_parse_grants(cJSON_GetObjectItemCaseSensitive(package, "approved"), &approved) ||
            memcmp(&approved, &record->manifest.grants, sizeof(approved))) return "permissions not approved";
    }

    const cJSON *source = cJSON_GetObjectItemCaseSensitive(package, "source");
    if (!cJSON_IsString(source) || !source->valuestring[0]) return "empty source";
    *source_len = strlen(source->valuestring);
    if (*source_len > SOURCE_LIMIT) return "source exceeds 8192 bytes";
    int result = plugin_validate(source->valuestring, *source_len);
    if (result == LUA_ERRMEM) return "parser memory limit";
    if (result != LUA_OK) return "invalid Lua source";
    memcpy(record->source, source->valuestring, *source_len);
    return NULL;
}

// Reads and checks the request body. On failure *result holds the outcome of
// the error response that was sent.
static bool receive_package(httpd_req_t *req, bool need_approval, plugin_record_t *record,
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
    char *body = malloc(req->content_len);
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
    const char *problem = parse_package(package, need_approval, record, source_len);
    cJSON_Delete(package);
    if (problem) {
        *result = REJECT("422 Unprocessable Entity", problem);
        return false;
    }
    return true;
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
    plugin_record_t *incoming = NULL;
    size_t incoming_len = 0;
    if (op == INSTALL || op == VALIDATE) {
        incoming = malloc(sizeof(*incoming));
        if (!incoming) return REJECT("503 Service Unavailable", "out of memory");
        esp_err_t outcome = ESP_FAIL;
        bool ok = receive_package(req, op == INSTALL, incoming, &incoming_len, &outcome);
        if (!ok || op == VALIDATE) {
            free(incoming);
            return ok ? respond(req, "200 OK", "{\"valid\":true}") : outcome;
        }
        strcpy(incoming->id, id);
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
        free(incoming);
        return STORAGE_ERROR();
    }
    plugin_record_t *record = malloc(sizeof(*record));
    nvs_handle_t handle;
    esp_err_t result;
    if (record && nvs_open_from_partition(PLUGIN_PARTITION, "lua", NVS_READWRITE, &handle) == ESP_OK) {
        result = manage(req, handle, record, op, id, incoming, incoming_len);
        nvs_close(handle);
    } else {
        result = STORAGE_ERROR();
    }
    free(record);
    free(incoming);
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
