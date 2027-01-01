-- stage-script (docs/mod-system-phase5.md step 3): the six slot providers of stage-script:arena (base arb_a), each
-- calling vanilla() (the base's function), counting its calls and logging load, init, each event and exit; and an
-- Update provider keyed to vanilla:fsm_a, which must run on Fusha Village A only.
local ARENA = "stage-script:arena"

opga.log.info(string.format("loaded: stage.load %s, stage.init %s, stage.handle_event %s, stage.exit %s, stage.update %s, stage.draw %s",
    tostring(opga.api.has("stage.load")), tostring(opga.api.has("stage.init")), tostring(opga.api.has("stage.handle_event")),
    tostring(opga.api.has("stage.exit")), tostring(opga.api.has("stage.update")), tostring(opga.api.has("stage.draw"))))

local counts = { load = 0, init = 0, event = 0, update = 0, draw = 0 }
local events = {}
local frameMismatch = false

opga.hook.provide("stage.load", ARENA, function(ctx, vanilla)
    counts.load += 1
    opga.log.info(string.format("load %s id 0x%X stage_man 0x%X work 0x%X", ctx.stage, ctx.id, ctx.stage_man, ctx.work))
    vanilla()
end)

opga.hook.provide("stage.init", ARENA, function(ctx, vanilla)
    counts.init += 1
    opga.log.info(string.format("init %s id 0x%X", ctx.stage, ctx.id))
    vanilla()
end)

opga.hook.provide("stage.handle_event", ARENA, function(ctx, vanilla)
    counts.event += 1
    table.insert(events, tostring(ctx.event))
    opga.log.info(string.format("event %d at update %d", ctx.event, counts.update))
    vanilla()
end)

opga.hook.provide("stage.update", ARENA, function(ctx, vanilla)
    counts.update += 1
    if ctx.frame ~= counts.update and not frameMismatch then
        frameMismatch = true
        opga.log.info(string.format("update: frame %d at call %d", ctx.frame, counts.update))
    end
    if ctx.frame == 1 or ctx.frame % 300 == 0 then opga.log.info(string.format("update frame %d", ctx.frame)) end
    vanilla()
end)

opga.hook.provide("stage.draw", ARENA, function(ctx, vanilla)
    counts.draw += 1
    vanilla()
end)

opga.hook.provide("stage.exit", ARENA, function(ctx, vanilla)
    opga.log.info(string.format("exit %s: load %d, init %d, events %d (%s), update %d, draw %d", ctx.stage, counts.load,
        counts.init, counts.event, table.concat(events, " "), counts.update, counts.draw))
    vanilla()
end)

local fsm = 0
opga.hook.provide("stage.update", "vanilla:fsm_a", function(ctx, vanilla)
    fsm += 1
    if fsm == 1 or fsm % 300 == 0 then
        opga.log.info(string.format("fsm_a update %d (%s id 0x%X frame %d)", fsm, ctx.stage, ctx.id, ctx.frame))
    end
    vanilla()
end)
