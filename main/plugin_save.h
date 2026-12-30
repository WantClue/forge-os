#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "plugin_vm.h"

typedef struct {
    char data[VM_STORE_LIMIT];
    size_t len;
    bool dirty;
    int64_t next_ms;
} pending_save_t;

static inline void save_stage(pending_save_t *s, plugin_vm_t *vm)
{
    memcpy(s->data, vm->store, vm->store_len);
    s->len = vm->store_len;
    s->dirty = true;
    vm->store_dirty = false;
}

static inline bool save_restore(const pending_save_t *s, plugin_vm_t *vm)
{
    if (!s->dirty) return false;
    memcpy(vm->store, s->data, s->len);
    vm->store_len = s->len;
    vm->has_store = true;
    return true;
}

static inline void save_forget(pending_save_t *s)
{
    // Never pass bytes to a new owner or reset the cooldown on slot reuse.
    memset(s->data, 0, sizeof(s->data));
    s->len = 0;
    s->dirty = false;
}

#define SAVE_INTERVAL_MS 300000

static inline void save_complete(pending_save_t *s, int64_t now_ms, bool ok)
{
    s->next_ms = now_ms + SAVE_INTERVAL_MS;
    s->dirty = !ok; // retry failures after the same cooldown
}

static inline bool save_due(const pending_save_t *s, int64_t now_ms)
{
    return s->dirty && now_ms >= s->next_ms;
}
