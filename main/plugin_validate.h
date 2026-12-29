#pragma once
#include <stdlib.h>
#include <string.h>
#include "lua.h"
#include "lauxlib.h"

#define LUA_HEAP_LIMIT (64u * 1024u)

typedef struct {
    size_t used;
    size_t peak;
} lua_budget_t;

static void *limited_alloc(void *ud, void *ptr, size_t old_size, size_t size)
{
    lua_budget_t *budget = ud;
    // For new allocations Lua passes a type tag, not a byte count.
    size_t remaining = budget->used - (ptr ? old_size : 0);
    if (!size) {
        free(ptr);
        budget->used = remaining;
        return NULL;
    }
    if (size > LUA_HEAP_LIMIT - remaining) {
        return NULL;
    }
    void *result = realloc(ptr, size);
    if (result) {
        budget->used = remaining + size;
        if (budget->used > budget->peak) {
            budget->peak = budget->used;
        }
    }
    return result;
}

// Parse only. No library initialization, chunk execution or bytecode loading.
static inline int plugin_validate(const char *source, size_t length)
{
    if (!length || memchr(source, 0, length)) return LUA_ERRSYNTAX;
    lua_budget_t budget = {0};
    lua_State *L = lua_newstate(limited_alloc, &budget, luaL_makeseed(NULL));
    if (!L) return LUA_ERRMEM;
    int status = luaL_loadbufferx(L, source, length, "@plugin.lua", "t");
    lua_close(L);
    return status;
}
