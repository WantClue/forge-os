#pragma once
// Sandboxed Lua state for one plugin. No ESP-IDF dependencies, so the host
// tests run the same code. All calls for one VM come from one task; only
// *stop may be written by another.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "lualib.h"
#include "plugin_manifest.h"
#include "plugin_validate.h"

#define VM_HOOK_STEP 1000
#define VM_INSTRUCTION_LIMIT 200000
#define VM_TIME_LIMIT_MS 5000
#define VM_TIMERS 4
#define VM_STORE_LIMIT 1024
#define VM_LOG_LINES_PER_CALL 10
#define VM_FIND_LIMIT 64

typedef struct {
    float hashrate; // GH/s
    float power;    // W
    float temp;     // hottest ASIC, degrees C
    float vr_temp;
    float best_diff;
    uint32_t shares_accepted;
    uint32_t shares_rejected;
    uint32_t blocks_found;
    uint32_t uptime; // s
} plugin_stats_t;

typedef struct plugin_vm plugin_vm_t;

typedef struct {
    int64_t (*now_ms)(void);
    void (*breathe)(void); // called during long callbacks, lets idle tasks run
    void (*log)(plugin_vm_t *vm, const char *line);
    void (*stats)(plugin_stats_t *out);
    void (*blink)(void);
} plugin_host_t;

struct plugin_vm {
    // Set by the owner before plugin_vm_open()
    const plugin_host_t *host;
    void *user;
    uint16_t caps;
    const volatile bool *stop;
    char store[VM_STORE_LIMIT];
    size_t store_len;
    bool has_store;

    bool store_dirty; // set by forge.save, cleared by the owner
    char error[128];

    lua_State *L;
    lua_budget_t budget;
    bool expired;
    uint32_t instructions;
    int64_t started_ms;
    int log_quota;
    int block_ref; // 0: none
    struct { int ref; uint32_t period_ms; int64_t due_ms; } timers[VM_TIMERS];
    int timer_count;
};

static inline plugin_vm_t *vm_of(lua_State *L)
{
    return *(plugin_vm_t **)lua_getextraspace(L);
}

static inline void vm_hook(lua_State *L, lua_Debug *ar)
{
    (void)ar;
    plugin_vm_t *vm = vm_of(L);
    vm->instructions += VM_HOOK_STEP;
    if (*vm->stop || vm->instructions > VM_INSTRUCTION_LIMIT ||
        vm->host->now_ms() - vm->started_ms > VM_TIME_LIMIT_MS) vm->expired = true;
    if (vm->expired) luaL_error(L, "time limit exceeded");
    if (vm->instructions % (VM_HOOK_STEP * 10) == 0) vm->host->breathe();
}

// Like the standard pcall, but a plugin can't catch its own time limit.
static inline int vm_pcall(lua_State *L)
{
    luaL_checkany(L, 1);
    int status = lua_pcall(L, lua_gettop(L) - 1, LUA_MULTRET, 0);
    if (vm_of(L)->expired) return luaL_error(L, "time limit exceeded");
    lua_pushboolean(L, status == LUA_OK);
    lua_insert(L, 1);
    return lua_gettop(L);
}

// string.find without patterns: matching one can take exponential time in C,
// where the instruction hook never runs.
static inline int vm_find(lua_State *L)
{
    size_t len, wanted;
    const char *text = luaL_checklstring(L, 1, &len);
    const char *part = luaL_checklstring(L, 2, &wanted);
    lua_Integer init = luaL_optinteger(L, 3, 1);
    luaL_argcheck(L, wanted <= VM_FIND_LIMIT, 2, "search text too long");
    luaL_argcheck(L, init >= 1, 3, "must be positive");
    for (size_t i = (size_t)init - 1; i <= len && wanted <= len - i; ++i) {
        if (memcmp(text + i, part, wanted)) continue;
        lua_pushinteger(L, (lua_Integer)(i + 1));
        lua_pushinteger(L, (lua_Integer)(i + wanted));
        return 2;
    }
    lua_pushnil(L);
    return 1;
}

static inline int vm_api_log(lua_State *L)
{
    plugin_vm_t *vm = vm_of(L);
    const char *line = luaL_checkstring(L, 1);
    if (vm->log_quota > 0) {
        --vm->log_quota;
        vm->host->log(vm, line);
    }
    return 0;
}

static inline int vm_api_every(lua_State *L)
{
    plugin_vm_t *vm = vm_of(L);
    lua_Number seconds = luaL_checknumber(L, 1);
    luaL_argcheck(L, seconds >= 1 && seconds <= 86400, 1, "must be 1 to 86400 seconds");
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (vm->timer_count == VM_TIMERS) return luaL_error(L, "too many timers");
    lua_settop(L, 2);
    int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    uint32_t period = (uint32_t)(seconds * 1000);
    vm->timers[vm->timer_count].ref = ref;
    vm->timers[vm->timer_count].period_ms = period;
    vm->timers[vm->timer_count].due_ms = vm->host->now_ms() + period;
    ++vm->timer_count;
    return 0;
}

static inline int vm_api_on_block(lua_State *L)
{
    plugin_vm_t *vm = vm_of(L);
    luaL_checktype(L, 1, LUA_TFUNCTION);
    if (vm->block_ref) return luaL_error(L, "on_block is already set");
    lua_settop(L, 1);
    vm->block_ref = luaL_ref(L, LUA_REGISTRYINDEX);
    return 0;
}

static inline int vm_api_stats(lua_State *L)
{
    plugin_stats_t s = {0};
    vm_of(L)->host->stats(&s);
    const struct { const char *name; float value; } numbers[] = {
        {"hashrate", s.hashrate}, {"power", s.power}, {"temp", s.temp},
        {"vr_temp", s.vr_temp}, {"best_diff", s.best_diff},
    };
    const struct { const char *name; uint32_t value; } counters[] = {
        {"shares_accepted", s.shares_accepted}, {"shares_rejected", s.shares_rejected},
        {"blocks_found", s.blocks_found}, {"uptime", s.uptime},
    };
    lua_createtable(L, 0, 9);
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) {
        lua_pushnumber(L, (lua_Number)numbers[i].value);
        lua_setfield(L, -2, numbers[i].name);
    }
    for (size_t i = 0; i < sizeof(counters) / sizeof(counters[0]); ++i) {
        lua_pushinteger(L, (lua_Integer)counters[i].value);
        lua_setfield(L, -2, counters[i].name);
    }
    return 1;
}

static inline int vm_api_blink(lua_State *L)
{
    vm_of(L)->host->blink();
    return 0;
}

static inline int vm_api_load(lua_State *L)
{
    plugin_vm_t *vm = vm_of(L);
    if (vm->has_store) lua_pushlstring(L, vm->store, vm->store_len);
    else lua_pushnil(L);
    return 1;
}

static inline int vm_api_save(lua_State *L)
{
    plugin_vm_t *vm = vm_of(L);
    size_t len;
    const char *text = luaL_checklstring(L, 1, &len);
    luaL_argcheck(L, len <= VM_STORE_LIMIT, 1, "longer than 1024 bytes");
    if (vm->has_store && len == vm->store_len && !memcmp(vm->store, text, len)) return 0;
    memcpy(vm->store, text, len);
    vm->store_len = len;
    vm->has_store = true;
    vm->store_dirty = true;
    return 0;
}

// Replaces the table on top of the stack by one that holds only these names.
static inline void vm_pick(lua_State *L, const char *const *names)
{
    lua_newtable(L);
    for (; *names; ++names) {
        lua_getfield(L, -2, *names);
        lua_setfield(L, -2, *names);
    }
    lua_remove(L, -2);
}

// Only listed functions reach the plugin. Left out on purpose: anything that
// loads code, metatables, coroutines, and C loops the hook can't interrupt
// (patterns, string.rep, table.move).
static inline int vm_prepare(lua_State *L)
{
    static const char *const base[] = {"assert", "error", "ipairs", "next", "pairs", "select",
                                       "tonumber", "tostring", "type", NULL};
    static const char *const string[] = {"byte", "char", "format", "len", "lower", "reverse",
                                         "sub", "upper", NULL};
    static const char *const table[] = {"concat", "insert", "pack", "remove", "sort", "unpack", NULL};
    static const struct { const char *name; lua_CFunction function; uint16_t cap; } api[] = {
        {"log",      vm_api_log,      0},
        {"every",    vm_api_every,    0},
        {"stats",    vm_api_stats,    PLUGIN_CAP_STATS},
        {"on_block", vm_api_on_block, PLUGIN_CAP_BLOCKS},
        {"blink",    vm_api_blink,    PLUGIN_CAP_LED},
        {"load",     vm_api_load,     PLUGIN_CAP_STORAGE},
        {"save",     vm_api_save,     PLUGIN_CAP_STORAGE},
    };

    luaL_requiref(L, LUA_GNAME, luaopen_base, 0);
    vm_pick(L, base);
    int env = lua_gettop(L);
    lua_pushcfunction(L, vm_pcall);
    lua_setfield(L, env, "pcall");

    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 0);
    lua_setfield(L, env, "math");

    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 0);
    vm_pick(L, table);
    lua_setfield(L, env, "table");

    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 0);
    vm_pick(L, string);
    lua_pushcfunction(L, vm_find);
    lua_setfield(L, -2, "find");
    // Methods such as ("x"):rep() go through the metatable, not the global
    lua_pushliteral(L, "");
    lua_getmetatable(L, -1);
    lua_pushvalue(L, -3);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 2);
    lua_setfield(L, env, "string");

    uint16_t caps = vm_of(L)->caps;
    lua_newtable(L);
    for (size_t i = 0; i < sizeof(api) / sizeof(api[0]); ++i) {
        if (api[i].cap && !(caps & api[i].cap)) continue;
        lua_pushcfunction(L, api[i].function);
        lua_setfield(L, -2, api[i].name);
    }
    lua_setfield(L, env, "forge");

    lua_pushvalue(L, env);
    lua_rawseti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    return 0;
}

static inline bool vm_fail(plugin_vm_t *vm)
{
    const char *message = lua_type(vm->L, -1) == LUA_TSTRING ? lua_tostring(vm->L, -1) : "error without a message";
    snprintf(vm->error, sizeof(vm->error), "%s", message);
    lua_settop(vm->L, 0);
    return false;
}

// Calls the function below its arguments with a fresh time budget.
static inline bool vm_call(plugin_vm_t *vm, int args)
{
    vm->expired = false;
    vm->instructions = 0;
    vm->started_ms = vm->host->now_ms();
    vm->log_quota = VM_LOG_LINES_PER_CALL;
    lua_sethook(vm->L, vm_hook, LUA_MASKCOUNT, VM_HOOK_STEP);
    return lua_pcall(vm->L, args, 0, 0) == LUA_OK || vm_fail(vm);
}

// These three return false once the plugin has failed, with vm->error set.
// The only valid call after that is plugin_vm_close().
static inline bool plugin_vm_open(plugin_vm_t *vm, const char *source, size_t len)
{
    vm->L = lua_newstate(limited_alloc, &vm->budget, luaL_makeseed(NULL));
    if (!vm->L) {
        snprintf(vm->error, sizeof(vm->error), "out of memory");
        return false;
    }
    *(plugin_vm_t **)lua_getextraspace(vm->L) = vm;
    lua_pushcfunction(vm->L, vm_prepare);
    if (lua_pcall(vm->L, 0, 0, 0) != LUA_OK) return vm_fail(vm);
    if (luaL_loadbufferx(vm->L, source, len, "@main.lua", "t") != LUA_OK) return vm_fail(vm);
    return vm_call(vm, 0);
}

static inline bool plugin_vm_tick(plugin_vm_t *vm)
{
    for (int i = 0; i < vm->timer_count; ++i) {
        int64_t now = vm->host->now_ms();
        if (now < vm->timers[i].due_ms) continue;
        vm->timers[i].due_ms += vm->timers[i].period_ms;
        if (vm->timers[i].due_ms <= now) vm->timers[i].due_ms = now + vm->timers[i].period_ms;
        lua_rawgeti(vm->L, LUA_REGISTRYINDEX, vm->timers[i].ref);
        if (!vm_call(vm, 0)) return false;
    }
    return true;
}

static inline bool plugin_vm_block(plugin_vm_t *vm, uint32_t count)
{
    if (!vm->block_ref) return true;
    lua_rawgeti(vm->L, LUA_REGISTRYINDEX, vm->block_ref);
    lua_pushinteger(vm->L, (lua_Integer)count);
    return vm_call(vm, 1);
}

// Nothing can call into the plugin any more.
static inline bool plugin_vm_idle(const plugin_vm_t *vm)
{
    return !vm->timer_count && !vm->block_ref;
}

static inline void plugin_vm_close(plugin_vm_t *vm)
{
    if (vm->L) lua_close(vm->L);
    vm->L = NULL;
}
