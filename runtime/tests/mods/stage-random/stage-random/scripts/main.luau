-- stage-random (docs/mod-system-phase5.md step 10): stage.random_pool without the vanilla stages and with
-- stage-random:docks, so every RANDOM / VARIOUS draw takes an added stage.
opga.log.info(string.format("loaded: stage.random_pool %s", tostring(opga.api.has("stage.random_pool"))))

opga.hook.list("stage.random_pool", function(ctx, list)
    local before = #list:ids()
    local removed = 0
    for _, id in ipairs(list:ids()) do
        if string.sub(id, 1, 8) == "vanilla:" and list:remove(id) then removed += 1 end
    end
    local added = list:contains("stage-random:docks") or list:add("stage-random:docks", 0)
    opga.log.info(string.format("stage.random_pool mode %d: %d stage(s) in, %d vanilla removed, docks %s; pool %s", ctx.mode,
        before, removed, tostring(added), table.concat(list:ids(), ",")))
end)
