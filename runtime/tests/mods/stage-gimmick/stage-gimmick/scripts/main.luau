-- stage-gimmick (docs/mod-system-phase5.md step 5): script callbacks on two object types of stage-gimmick:deck (base
-- brt_a): wheel (0x114, the stage's own init / exit / update replaced, a draw added) and lamp (0x101, a pack type
-- without callbacks). Every callback calls vanilla(); update and draw count per object against the stage's Update frame
-- (stage.update), and stage.exit logs the summary.
local DECK = "stage-gimmick:deck"
local NAMES = { "wheel", "lamp" }

opga.log.info(string.format("loaded: gimmick.init %s, gimmick.exit %s, gimmick.update %s, gimmick.draw %s",
    tostring(opga.api.has("gimmick.init")), tostring(opga.api.has("gimmick.exit")), tostring(opga.api.has("gimmick.update")),
    tostring(opga.api.has("gimmick.draw"))))

local frame = 0
opga.hook.provide("stage.update", DECK, function(ctx, vanilla)
    frame = ctx.frame
    vanilla()
end)

local per = {}
local draws = {}
local inits, exits = 0, 0

for _, name in NAMES do
    local key = "stage-gimmick:" .. name
    per[key] = {}
    draws[key] = 0
    opga.hook.provide("gimmick.init", key, function(ctx, vanilla)
        inits += 1
        local answer = vanilla()
        opga.log.info(string.format("init %s object 0x%X type 0x%X record 0x%X at frame %d -> %d", ctx.gimmick, ctx.object,
            ctx.type, ctx.record, frame, answer))
        return answer
    end)
    opga.hook.provide("gimmick.update", key, function(ctx, vanilla)
        local o = per[key][ctx.object]
        if not o then
            o = { n = 0, first = frame, last = frame }
            per[key][ctx.object] = o
            opga.log.info(string.format("first update %s object 0x%X type 0x%X at frame %d: x %.2f y %.2f z %.2f state %d flags 0x%X",
                ctx.gimmick, ctx.object, ctx.type, frame, ctx.x, ctx.y, ctx.z, ctx.state, ctx.flags))
        end
        o.n += 1
        o.last = frame
        vanilla()
    end)
    opga.hook.provide("gimmick.exit", key, function(ctx, vanilla)
        exits += 1
        local o = per[key][ctx.object]
        opga.log.info(string.format("exit %s object 0x%X at frame %d: %d update(s), frames %d-%d", ctx.gimmick, ctx.object,
            frame, o and o.n or 0, o and o.first or -1, o and o.last or -1))
        vanilla()
    end)
end

opga.hook.provide("gimmick.draw", "stage-gimmick:wheel", function(ctx, vanilla)
    draws["stage-gimmick:wheel"] += 1
    vanilla()
end)

opga.hook.provide("stage.exit", DECK, function(ctx, vanilla)
    for _, name in NAMES do
        local key = "stage-gimmick:" .. name
        local objects, updates, span = 0, 0, 0
        for _, o in per[key] do
            objects += 1
            updates += o.n
            span += o.last - o.first + 1
        end
        opga.log.info(string.format("summary %s: %d object(s), %d update(s), %d object-frame(s), %d draw(s)", key, objects,
            updates, span, draws[key]))
    end
    opga.log.info(string.format("stage exit at frame %d: %d init(s), %d exit(s)", frame, inits, exits))
    vanilla()
end)
