-- script-slow (docs/mod-system-phase3.md step 5): frame 30 busy-loops; the per-call limit (100 ms) stops the mod's
-- scripts, even through its own pcall.
opga.hook.event("frame", function(ctx)
    if ctx.number ~= 30 then return end
    opga.log.info("frame 30: busy")
    local start = os.clock()
    pcall(function()
        while os.clock() - start < 1.0 do end
    end)
    opga.log.error("still running after the loop")
end)
