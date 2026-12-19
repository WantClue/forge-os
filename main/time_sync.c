#include "time_sync.h"

#include <ctype.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "nvs_config.h"

static const char * TAG = "time_sync";

// lwIP keeps the pointer it is given, not a copy, so the server name lives here
static char s_server[TIME_SYNC_MAX_LEN] = TIME_SYNC_DEFAULT_SERVER;
static bool s_started = false;
static atomic_bool s_synced = ATOMIC_VAR_INIT(false);
static SemaphoreHandle_t s_lock = NULL;

static void lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

static void on_time_synced(struct timeval * tv)
{
    atomic_store(&s_synced, true);
    char now[40];
    time_sync_format_local(now, sizeof(now));
    ESP_LOGI(TAG, "Clock synced from %s: %s", s_server, now);
}

bool time_sync_valid_server(const char * s)
{
    size_t len = strlen(s);
    if (len == 0) {
        return true;
    }
    if (len >= TIME_SYNC_MAX_LEN) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = s[i];
        // Hostname, IPv4 or IPv6 literal
        if (!isalnum(c) && c != '.' && c != '-' && c != ':') {
            return false;
        }
    }
    return true;
}

// POSIX TZ, e.g. "CET-1CEST,M3.5.0,M10.5.0/3" or "<+0530>-5:30"
bool time_sync_valid_timezone(const char * s)
{
    size_t len = strlen(s);
    if (len == 0) {
        return true;
    }
    if (len < 3 || len >= TIME_SYNC_MAX_LEN) {
        return false;
    }
    if (!isalpha((unsigned char) s[0]) && s[0] != '<') {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = s[i];
        if (!isalnum(c) && !strchr("+-,./:<>", c)) {
            return false;
        }
    }
    return true;
}

static void apply_timezone(const char * tz)
{
    setenv("TZ", tz, 1);
    tzset();
}

// Caller holds the lock
static void start_sntp_locked(void)
{
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(s_server);
    config.sync_cb = on_time_synced;
    if (esp_netif_sntp_init(&config) != ESP_OK) {
        ESP_LOGE(TAG, "SNTP init failed, TLS connections fail until the clock is set");
        return;
    }
    s_started = true;
    ESP_LOGI(TAG, "SNTP started with %s", s_server);
}

void time_sync_init(void)
{
    s_lock = xSemaphoreCreateMutex();

    char * tz = nvs_config_get_string(NVS_CONFIG_TIMEZONE, TIME_SYNC_DEFAULT_TIMEZONE);
    if (tz != NULL && tz[0] != '\0' && time_sync_valid_timezone(tz)) {
        apply_timezone(tz);
        ESP_LOGI(TAG, "Timezone %s", tz);
    } else {
        apply_timezone(TIME_SYNC_DEFAULT_TIMEZONE);
    }
    free(tz);
}

void time_sync_start(void)
{
    char * server = nvs_config_get_string(NVS_CONFIG_NTP_SERVER, TIME_SYNC_DEFAULT_SERVER);

    lock();
    if (server != NULL && server[0] != '\0' && time_sync_valid_server(server)) {
        strlcpy(s_server, server, sizeof(s_server));
    }
    if (!s_started) {
        start_sntp_locked();
    }
    unlock();

    free(server);
}

bool time_sync_is_synced(void)
{
    return atomic_load(&s_synced);
}

esp_err_t time_sync_set_server(const char * server)
{
    if (server[0] == '\0') {
        server = TIME_SYNC_DEFAULT_SERVER;
    }
    if (!time_sync_valid_server(server)) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_config_set_string(NVS_CONFIG_NTP_SERVER, server);

    lock();
    if (strcmp(server, s_server) != 0) {
        bool was_started = s_started;
        if (was_started) {
            esp_netif_sntp_deinit();
            s_started = false;
        }
        strlcpy(s_server, server, sizeof(s_server));
        // Before WiFi is up time_sync_start() picks the new server up from NVS
        if (was_started) {
            start_sntp_locked();
        }
    }
    unlock();
    return ESP_OK;
}

esp_err_t time_sync_set_timezone(const char * posix_tz)
{
    if (posix_tz[0] == '\0') {
        posix_tz = TIME_SYNC_DEFAULT_TIMEZONE;
    }
    if (!time_sync_valid_timezone(posix_tz)) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_config_set_string(NVS_CONFIG_TIMEZONE, posix_tz);
    apply_timezone(posix_tz);
    ESP_LOGI(TAG, "Timezone set to %s", posix_tz);
    return ESP_OK;
}

void time_sync_format_local(char * out, size_t len)
{
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);

    // strftime's %z gives +0100; ISO 8601 wants +01:00
    char offset[8];
    strftime(offset, sizeof(offset), "%z", &local);
    char stamp[24];
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S", &local);
    if (strlen(offset) == 5) {
        snprintf(out, len, "%s%.3s:%s", stamp, offset, offset + 3);
    } else {
        snprintf(out, len, "%sZ", stamp);
    }
}
