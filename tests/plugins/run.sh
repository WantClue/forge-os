#!/usr/bin/env bash
# Run from any directory after idf.py reconfigure fetches the Lua and cJSON components.
set -eu
cd "$(dirname "$0")/../.."
lua="$PWD/managed_components/espressif__lua/lua"
[[ -f "$lua/lapi.c" ]] || { echo 'Run idf.py reconfigure first' >&2; exit 1; }
cjson=$(find managed_components/espressif__cjson -name cJSON.c 2>/dev/null | head -n 1)
[[ -n "$cjson" ]] || { echo 'cJSON not found, run idf.py reconfigure first' >&2; exit 1; }
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags=(-std=gnu11 -O1 -DLUA_32BITS=1 -DLUAI_MAXCCALLS=16 -I"$lua" -I"$(dirname "$cjson")" -Imain -Imain/http_server)
for src in "$lua"/l*.c; do
    case "${src##*/}" in lua.c|luac.c|ltests.c) continue;; esac
    "${CC:-cc}" "${flags[@]}" -c "$src" -o "$out/$(basename "$src" .c).o"
done
"${CC:-cc}" "${flags[@]}" -c "$cjson" -o "$out/cJSON.o"
ar rcs "$out/lua.a" "$out"/*.o
for test in validate api storage vm save; do
    "${CC:-cc}" "${flags[@]}" -Wall -Werror "tests/plugins/$test.c" "$out/lua.a" -lm -o "$out/$test"
    args=()
    [[ $test == vm ]] && args=(examples/plugins/{block-party,heartbeat}/main.lua)
    timeout 10 "$out/$test" ${args[@]+"${args[@]}"}
    echo "$test: PASS"
done
