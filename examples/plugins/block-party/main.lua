-- Five blinks after starting show that the plugin works.
local left = 5

forge.on_block(function(count)
  forge.log("Block found! Number " .. count .. " on this miner")
  left = 3600
end)

forge.every(1, function()
  if left > 0 then
    left = left - 1
    forge.blink()
  end
end)
