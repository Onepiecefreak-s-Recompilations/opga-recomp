-- stage-random-two (docs/mod-system-phase5.md step 10): stage-random-two:drum joins stage.random_pool.
opga.hook.list("stage.random_pool", function(ctx, list)
    local added = list:contains("stage-random-two:drum") or list:add("stage-random-two:drum", 0)
    opga.log.info(string.format("stage.random_pool mode %d: drum %s", ctx.mode, tostring(added)))
end)
