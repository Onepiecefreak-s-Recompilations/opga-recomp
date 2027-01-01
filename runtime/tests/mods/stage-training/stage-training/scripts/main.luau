-- stage-training (docs/mod-system-phase5.md step 10): Training on stage-training:arena instead of Eden Rock (0xC). The
-- filter returns a stage name of this mod (a string id resolved through the stage registry).
opga.log.info(string.format("loaded: training.stage %s", tostring(opga.api.has("training.stage"))))

opga.hook.filter("training.stage", function(ctx, stage)
    opga.log.info(string.format("training.stage: vanilla 0x%X, got 0x%X -> arena", ctx.vanilla, stage))
    return "arena"
end)
