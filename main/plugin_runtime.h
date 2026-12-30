#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "plugin_record.h"

#define PLUGIN_SLOT_COUNT 8
#define PLUGIN_RUN_MAX 2
#define PLUGIN_LOG_LINES 8
#define PLUGIN_LOG_WIDTH 96
#define PLUGIN_ERROR_SIZE 128

typedef enum {
    PLUGIN_STOPPED,
    PLUGIN_RUNNING,
    PLUGIN_FINISHED, // ran without registering a timer or event
    PLUGIN_FAILED,   // see error
    PLUGIN_HELD,     // not started because the last boot ended badly
} plugin_state_t;

typedef struct {
    plugin_state_t state;
    size_t memory; // bytes in use by the Lua state
    char error[PLUGIN_ERROR_SIZE];
    char log[PLUGIN_LOG_LINES][PLUGIN_LOG_WIDTH]; // ring, line n is at n % PLUGIN_LOG_LINES
    unsigned log_count;
} plugin_status_t;

// Call before the HTTP server starts. global_state is a GlobalState *.
void plugin_runtime_init(void *global_state);

// True when plugins should not start on their own: the miner crashed, hit a
// watchdog or overheated.
bool plugin_runtime_unsafe_boot(void);

// The caller serializes these operations (they run under the storage lock).
// They access flash, so the caller's stack has to be in internal RAM.
// start copies the record. Starting a running plugin does nothing.
bool plugin_runtime_start(char slot, const plugin_record_t *record, size_t source_len);
void plugin_runtime_hold(char slot, const plugin_record_t *record);
// Waits until the plugin is gone. False if it didn't stop in time.
bool plugin_runtime_stop(const char *id);
// After stop, before erasing or reusing the storage key.
void plugin_runtime_forget(char key);

// Parses the source on a temporary task with a large PSRAM stack, without
// running it. Returns NULL, or what is wrong with it.
const char *plugin_runtime_check(const char *source, size_t len);

void plugin_runtime_status(const char *id, plugin_status_t *out);

// In plugin_api.c: starts (or holds) every enabled plugin after boot.
void plugin_autostart(bool hold);
