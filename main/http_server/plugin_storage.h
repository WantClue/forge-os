#pragma once
#include <stdint.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_flash.h"
#include "esp_partition.h"
#include "nvs_flash.h"
#endif

// Reserve this range in all future layouts, including factory images. Neither
// runtime descriptor is written to the bootloader's partition table.
#define PLUGIN_BASE 0xf22000u
#define PLUGIN_SIZE 0x20000u
#define PLUGIN_MARK "forge_owner"

static const uint8_t plugin_owner[32] = "ForgeOS:plugins:v1:f22000:20000";

// True if an earlier boot claimed the area. Reads only, so booting never
// claims flash on a miner that doesn't use plugins.
static inline bool plugin_storage_claimed(void)
{
    uint8_t current[sizeof(plugin_owner)];
    return esp_flash_read(NULL, current, PLUGIN_BASE + PLUGIN_SIZE, sizeof(current)) == ESP_OK &&
           !memcmp(current, plugin_owner, sizeof(current));
}

static const esp_partition_t *lookup_partition(const char *label)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, label);
}

static bool supported_layout(void)
{
    uint32_t logical, physical;
    if (esp_flash_get_size(NULL, &logical) != ESP_OK || logical != 0x1000000u ||
        esp_flash_get_physical_size(NULL, &physical) != ESP_OK || physical != logical) return false;

    // Only the stock 30edd82 map. Reject name collisions as well as overlaps.
    static const struct { const char *name; uint32_t start, size, type, subtype; } expected[] = {
        {"nvs",      0x009000, 0x006000, 1, 0x02},
        {"phy_init", 0x00f000, 0x001000, 1, 0x01},
        {"factory",  0x010000, 0x400000, 0, 0x00},
        {"www",      0x410000, 0x300000, 1, 0x82},
        {"ota_0",    0x710000, 0x400000, 0, 0x10},
        {"ota_1",    0xb10000, 0x400000, 0, 0x11},
        {"otadata",  0xf10000, 0x002000, 1, 0x00},
        {"coredump", 0xf12000, 0x010000, 1, 0x03},
    };
    for (size_t i = 0; i < sizeof(expected)/sizeof(expected[0]); ++i) {
        const esp_partition_t *p = lookup_partition(expected[i].name);
        if (!p || p->address != expected[i].start || p->size != expected[i].size ||
            p->type != expected[i].type || p->subtype != expected[i].subtype) return false;
    }
    return !lookup_partition(PLUGIN_PARTITION) && !lookup_partition(PLUGIN_MARK);
}

static bool erased_region(const esp_partition_t *p, size_t start)
{
    uint8_t bytes[256];
    for (size_t pos = start; pos < p->size;) {
        size_t n = p->size - pos;
        if (n > sizeof(bytes)) n = sizeof(bytes);
        if (esp_partition_read(p, pos, bytes, n) != ESP_OK) return false;
        for (size_t i = 0; i < n; ++i) if (bytes[i] != 0xff) return false;
        pos += n;
    }
    return true;
}

// Called once per boot, lazily on the serialized HTTP task. Don't let NVS
// inspect or recover an unknown region before establishing ownership.
static esp_err_t plugin_storage_init(void)
{
    if (!supported_layout()) return ESP_FAIL;
    const esp_partition_t *data, *marker;
    if (esp_partition_register_external(NULL, PLUGIN_BASE, PLUGIN_SIZE, PLUGIN_PARTITION,
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, &data) != ESP_OK ||
        esp_partition_register_external(NULL, PLUGIN_BASE + PLUGIN_SIZE, 4096, PLUGIN_MARK,
            ESP_PARTITION_TYPE_DATA, 0x06, &marker) != ESP_OK) return ESP_FAIL;
    if (lookup_partition(PLUGIN_PARTITION) != data || lookup_partition(PLUGIN_MARK) != marker)
        return ESP_FAIL;

    uint8_t current[sizeof(plugin_owner)];
    if (esp_partition_read(marker, 0, current, sizeof(current)) != ESP_OK ||
        !erased_region(marker, sizeof(current))) return ESP_FAIL;
    if (memcmp(current, plugin_owner, sizeof(plugin_owner))) {
        // Never erase a dirty tail or attempt to repair a torn ownership write.
        if (!erased_region(marker, 0) || !erased_region(data, 0)) return ESP_FAIL;
        if (esp_partition_write(marker, 0, plugin_owner, sizeof(plugin_owner)) != ESP_OK ||
            esp_partition_read(marker, 0, current, sizeof(current)) != ESP_OK ||
            memcmp(current, plugin_owner, sizeof(plugin_owner))) return ESP_FAIL;
    }
    return nvs_flash_init_partition(PLUGIN_PARTITION);
}
