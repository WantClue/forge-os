#ifndef TIME_SYNC_H_
#define TIME_SYNC_H_

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#define TIME_SYNC_DEFAULT_SERVER "pool.ntp.org"
#define TIME_SYNC_DEFAULT_TIMEZONE "UTC0"
#define TIME_SYNC_MAX_LEN 64

// The system clock always runs in UTC. The timezone only changes how
// localtime()/strftime() render it, so TLS and stratum are unaffected.

// Applies the stored timezone. Call once at boot; needs no network.
void time_sync_init(void);

// Starts SNTP against the stored server. Call once the station has an IP.
void time_sync_start(void);

// True once an NTP reply has set the clock since boot.
bool time_sync_is_synced(void);

// Empty strings count as valid: they reset to the default
bool time_sync_valid_server(const char * server);
bool time_sync_valid_timezone(const char * posix_tz);

// Validate, store and apply live. Return ESP_ERR_INVALID_ARG for bad input.
esp_err_t time_sync_set_server(const char * server);
esp_err_t time_sync_set_timezone(const char * posix_tz);

// Local time as ISO 8601 with offset, e.g. 2026-12-19T14:03:00+01:00
void time_sync_format_local(char * out, size_t len);

#endif // TIME_SYNC_H_
