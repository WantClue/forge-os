-- The number of starts is saved, so it keeps counting after a restart.
local starts = (tonumber(forge.load() or "0") or 0) + 1
forge.save(tostring(starts))
forge.log("Start number " .. starts)

forge.every(30, function()
  local s = forge.stats()
  forge.log(string.format("%.0f GH/s, %.1f C, %.1f W, %d accepted, %d rejected",
    s.hashrate, s.temp, s.power, s.shares_accepted, s.shares_rejected))
end)
