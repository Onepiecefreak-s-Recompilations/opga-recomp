-- script-options (docs/mod-system-phase3.md step 5): opga.options.get at top level, at each scene.change, and a line
-- whenever a value changes (the Mods page writes the live store; a script sees it at its next call).
local get = opga.options.get
local function show()
    return string.format("fast=%s level=%s mode=%s missing=%s", tostring(get("fast")), tostring(get("level")),
        tostring(get("mode")), tostring(get("missing")))
end

local last = show()
opga.log.info("options at load: " .. last)
opga.hook.event("scene.change", function() opga.log.info("options at scene.change: " .. show()) end)
opga.hook.event("frame", function(ctx)
    local now = show()
    if now ~= last then
        opga.log.info(string.format("options changed at frame %d: %s", ctx.number, now))
        last = now
    end
end)
