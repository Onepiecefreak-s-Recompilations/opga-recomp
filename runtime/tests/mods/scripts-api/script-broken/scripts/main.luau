-- script-broken (docs/mod-system-phase3.md step 5): the third frame call raises; the mod's scripts stop, the game and
-- the other mods go on.
local calls = 0
opga.hook.event("frame", function()
    calls += 1
    opga.log.info(string.format("frame call %d", calls))
    if calls == 3 then
        local broken = nil
        return broken.field
    end
end)
opga.hook.event("scene.change", function() opga.log.info("scene.change") end)
