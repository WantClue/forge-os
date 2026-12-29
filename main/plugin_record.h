#pragma once
#include <stddef.h>
#include <stdint.h>
#include "plugin_manifest.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
// Records and uploads are too large for internal RAM while mining. free() works.
#define PLUGIN_MALLOC(size) heap_caps_malloc(size, MALLOC_CAP_SPIRAM)
#else
#include <stdlib.h>
#define PLUGIN_MALLOC(size) malloc(size)
#endif

#define PLUGIN_PARTITION "plugins"
#define PLUGIN_DATA_NAMESPACE "data" // what plugins save, one blob per slot
#define ID_LIMIT 24
#define SOURCE_LIMIT 8192

// One blob per slot keeps the source, its manifest and its desired state together.
typedef struct {
    uint8_t version;
    uint8_t enabled;
    char id[ID_LIMIT + 1];
    uint8_t verified; // 1: had a valid signature when it was installed
    plugin_manifest_t manifest; // grants hold what the user approved
    char source[SOURCE_LIMIT];
} plugin_record_t;
#define RECORD_VERSION 2
#define RECORD_HEADER offsetof(plugin_record_t, source)
_Static_assert(RECORD_HEADER == 530, "stored record layout changed");
