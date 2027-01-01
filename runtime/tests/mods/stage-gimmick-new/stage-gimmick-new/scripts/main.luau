-- stage-gimmick-new (docs/mod-system-phase5.md step 6, the R4d check): script callbacks on the new object type 0xF80 of
-- stage-gimmick-new:yard (base brt_a), whose only object comes from the record the composed .obj_reg adds. init, update
-- and exit call vanilla() (the type has no callbacks of the game: init answers 1); update counts per object against the
-- stage's Update frame (stage.update), and stage.exit logs the summary.
local YARD = "stage-gimmick-new:yard"
local KEY = "stage-gimmick-new:beacon"

opga.log.info(string.format("loaded: gimmick.init %s, gimmick.exit %s, gimmick.update %s",
    tostring(opga.api.has("gimmick.init")), tostring(opga.api.has("gimmick.exit")), tostring(opga.api.has("gimmick.update"))))

local frame = 0
opga.hook.provide("stage.update", YARD, function(ctx, vanilla)
    frame = ctx.frame
    vanilla()
end)

local per = {}
local inits, exits = 0, 0

opga.hook.provide("gimmick.init", KEY, function(ctx, vanilla)
    inits += 1
    local answer = vanilla()
    opga.log.info(string.format("init %s object 0x%X type 0x%X record 0x%X at frame %d: x %.2f y %.2f z %.2f -> %d", ctx.gimmick,
        ctx.object, ctx.type, ctx.record, frame, ctx.x, ctx.y, ctx.z, answer))
    return answer
end)

opga.hook.provide("gimmick.update", KEY, function(ctx, vanilla)
    local o = per[ctx.object]
    if not o then
        o = { n = 0, first = frame, last = frame }
        per[ctx.object] = o
        opga.log.info(string.format("first update %s object 0x%X type 0x%X at frame %d: x %.2f y %.2f z %.2f state %d flags 0x%X",
            ctx.gimmick, ctx.object, ctx.type, frame, ctx.x, ctx.y, ctx.z, ctx.state, ctx.flags))
    end
    o.n += 1
    o.last = frame
    vanilla()
end)

opga.hook.provide("gimmick.exit", KEY, function(ctx, vanilla)
    exits += 1
    local o = per[ctx.object]
    opga.log.info(string.format("exit %s object 0x%X at frame %d: %d update(s), frames %d-%d", ctx.gimmick, ctx.object, frame,
        o and o.n or 0, o and o.first or -1, o and o.last or -1))
    vanilla()
end)

opga.hook.provide("stage.exit", YARD, function(ctx, vanilla)
    local objects, updates, span = 0, 0, 0
    for _, o in per do
        objects += 1
        updates += o.n
        span += o.last - o.first + 1
    end
    opga.log.info(string.format("summary %s: %d object(s), %d update(s), %d object-frame(s)", KEY, objects, updates, span))
    opga.log.info(string.format("stage exit at frame %d: %d init(s), %d exit(s)", frame, inits, exits))
    vanilla()
end)
