# Writing a Forge-OS plugin

A plugin is two files: `plugin.json` (see `main/plugin_manifest.h` for the
fields) and `main.lua` with up to 8 KB of Lua. Choose both under
**Plugins > Installed > Sideload a plugin**, then enable it.

Examples: `block-party` blinks the LED, `heartbeat` can be checked entirely in
the browser.

`main.lua` runs once when the plugin starts. Whatever should happen later has to
be registered there with `forge.every` or `forge.on_block`.

| Function | Permission | What it does |
|---|---|---|
| `forge.log(text)` | none | Adds a line to the plugin's log |
| `forge.every(seconds, fn)` | none | Calls `fn` regularly, 1 to 86400 seconds, up to 4 timers |
| `forge.stats()` | `stats` | Table with `hashrate` (GH/s), `power` (W), `temp`, `vr_temp` (°C), `best_diff`, `shares_accepted`, `shares_rejected`, `blocks_found`, `uptime` (s) |
| `forge.on_block(fn)` | `blocks` | Calls `fn(count)` when this miner finds a block |
| `forge.blink()` | `led` | Blinks the status LED once, unless the user turned the LED off |
| `forge.save(text)` | `storage` | Remembers up to 1024 bytes. Changes are combined in RAM across plugin stops and restarts. First save can write immediately, then at most once per 5 minutes per storage slot. Device reset or power loss discards pending changes and resets the cooldown. |
| `forge.load()` | `storage` | Returns the saved text, or `nil` |

Limits: two enabled plugins, 64 KB of memory each, and 200,000 Lua instructions
or 5 seconds per call. A plugin that goes over a limit or raises an error is
stopped until it is turned off and on again or the miner restarts.

From Lua's own libraries, `math` is complete, while `string` and `table` leave
out patterns, `string.rep` and `table.move`. `string.find` searches for plain
text of up to 64 bytes.
