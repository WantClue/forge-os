#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "cJSON.h"

// What a plugin says about itself and which capabilities it asks for:
// {
//   "name": "ntfy Alerts", "version": "1.1.0",
//   "author": "WantClue", "description": "...",      (both optional)
//   "permissions": ["stats", "net:ntfy.sh"]
// }
// Unknown permissions are refused, so a plugin written for a newer firmware
// can't be installed with part of its permissions missing.

#define PLUGIN_MAX_HOSTS 4
#define PLUGIN_HOST_LIMIT 63

// Bit values are stored in flash. Append only, never renumber.
enum {
    PLUGIN_CAP_STATS   = 1u << 0, // read mining statistics
    PLUGIN_CAP_BLOCKS  = 1u << 1, // told when this miner finds a block
    PLUGIN_CAP_LED     = 1u << 2, // control the status LED
    PLUGIN_CAP_CARD    = 1u << 3, // show a card on the dashboard
    PLUGIN_CAP_STORAGE = 1u << 4, // keep data between restarts
    PLUGIN_CAP_FAN     = 1u << 5, // change the fan speed
    PLUGIN_CAP_TUNING  = 1u << 6, // change frequency and voltage
    PLUGIN_CAP_MINING  = 1u << 7, // pause and resume mining
};

static const struct { const char *name; uint16_t bit; } plugin_caps[] = {
    {"stats",   PLUGIN_CAP_STATS},
    {"blocks",  PLUGIN_CAP_BLOCKS},
    {"led",     PLUGIN_CAP_LED},
    {"card",    PLUGIN_CAP_CARD},
    {"storage", PLUGIN_CAP_STORAGE},
    {"fan",     PLUGIN_CAP_FAN},
    {"tuning",  PLUGIN_CAP_TUNING},
    {"mining",  PLUGIN_CAP_MINING},
};
#define PLUGIN_CAP_COUNT (sizeof(plugin_caps) / sizeof(plugin_caps[0]))

// Capabilities plugin_vm.h implements. The others can be installed, but such a
// plugin can't be enabled yet.
#define PLUGIN_CAPS_SUPPORTED (PLUGIN_CAP_STATS | PLUGIN_CAP_BLOCKS | PLUGIN_CAP_LED | PLUGIN_CAP_STORAGE)

typedef struct {
    uint16_t caps;
    char hosts[PLUGIN_MAX_HOSTS][PLUGIN_HOST_LIMIT + 1]; // unused entries are empty
} plugin_grants_t;

// Stored in flash as is: a layout change needs a new record version.
typedef struct {
    char name[33];
    char version[16];
    char author[33];
    char description[161];
    plugin_grants_t grants;
} plugin_manifest_t;
_Static_assert(sizeof(plugin_manifest_t) == 502, "stored manifest layout changed");

// Lower case DNS name with at least two labels. The last label has to start
// with a letter, which rules out IPv4 addresses.
static inline bool plugin_valid_host(const char *host)
{
    size_t len = strlen(host);
    if (!len || len > PLUGIN_HOST_LIMIT) return false;
    const char *last = strrchr(host, '.');
    if (!last || !(last[1] >= 'a' && last[1] <= 'z')) return false;
    char prev = '.';
    for (size_t i = 0; i < len; ++i) {
        char c = host[i];
        bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && c != '-' && c != '.') return false;
        if ((c == '.' && (prev == '.' || prev == '-')) || (c == '-' && prev == '.')) return false;
        prev = c;
    }
    return prev != '-';
}

static inline bool plugin_parse_grants(const cJSON *list, plugin_grants_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!cJSON_IsArray(list)) return false;
    size_t hosts = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        if (!cJSON_IsString(item)) return false;
        const char *name = item->valuestring;
        if (!strncmp(name, "net:", 4)) {
            const char *host = name + 4;
            if (hosts == PLUGIN_MAX_HOSTS || !plugin_valid_host(host)) return false;
            for (size_t i = 0; i < hosts; ++i) if (!strcmp(out->hosts[i], host)) return false;
            strcpy(out->hosts[hosts++], host);
            continue;
        }
        uint16_t bit = 0;
        for (size_t i = 0; i < PLUGIN_CAP_COUNT; ++i)
            if (!strcmp(plugin_caps[i].name, name)) bit = plugin_caps[i].bit;
        if (!bit || (out->caps & bit)) return false; // unknown or listed twice
        out->caps |= bit;
    }
    return true;
}

static inline bool plugin_grants_supported(const plugin_grants_t *grants)
{
    return !(grants->caps & ~PLUGIN_CAPS_SUPPORTED) && !grants->hosts[0][0];
}

// Copies a printable string. A missing optional field becomes "".
static inline bool plugin_copy_text(const cJSON *object, const char *key, bool required, char *out, size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    out[0] = 0;
    if (!item) return !required;
    if (!cJSON_IsString(item)) return false;
    const char *text = item->valuestring;
    size_t len = strlen(text);
    if (len >= size || (required && !len)) return false;
    for (size_t i = 0; i < len; ++i)
        if ((unsigned char)text[i] < 0x20 || text[i] == 0x7f) return false;
    memcpy(out, text, len + 1);
    return true;
}

// Returns NULL, or the reason the manifest was refused.
static inline const char *plugin_parse_manifest(const cJSON *json, plugin_manifest_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!cJSON_IsObject(json)) return "missing manifest";
    if (!plugin_copy_text(json, "name", true, out->name, sizeof(out->name))) return "invalid name";
    if (!plugin_copy_text(json, "version", true, out->version, sizeof(out->version))) return "invalid version";
    if (!plugin_copy_text(json, "author", false, out->author, sizeof(out->author))) return "invalid author";
    if (!plugin_copy_text(json, "description", false, out->description, sizeof(out->description)))
        return "invalid description";
    if (!plugin_parse_grants(cJSON_GetObjectItemCaseSensitive(json, "permissions"), &out->grants))
        return "invalid or unsupported permissions";
    return NULL;
}

static inline bool plugin_add_grants(cJSON *object, const char *key, const plugin_grants_t *grants)
{
    cJSON *list = cJSON_AddArrayToObject(object, key);
    if (!list) return false;
    for (size_t i = 0; i < PLUGIN_CAP_COUNT; ++i) {
        if (!(grants->caps & plugin_caps[i].bit)) continue;
        cJSON *item = cJSON_CreateString(plugin_caps[i].name);
        if (!item) return false;
        cJSON_AddItemToArray(list, item);
    }
    for (size_t i = 0; i < PLUGIN_MAX_HOSTS; ++i) {
        if (!grants->hosts[i][0]) continue;
        char name[PLUGIN_HOST_LIMIT + 5] = "net:";
        strcat(name, grants->hosts[i]);
        cJSON *item = cJSON_CreateString(name);
        if (!item) return false;
        cJSON_AddItemToArray(list, item);
    }
    return true;
}
