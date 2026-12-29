#include <assert.h>
#include <string.h>
#include "plugin_validate.h"
int main(void) {
    const char *src = "while true do end";
    assert(plugin_validate(src, strlen(src)) == LUA_OK);
    assert(plugin_validate("local =", 7) == LUA_ERRSYNTAX);
    assert(plugin_validate("\033Lua", 4) == LUA_ERRSYNTAX);
    assert(plugin_validate("--\0", 3) == LUA_ERRSYNTAX);
    return 0;
}
