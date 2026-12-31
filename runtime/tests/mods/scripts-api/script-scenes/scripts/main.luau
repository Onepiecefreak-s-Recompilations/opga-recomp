-- script-scenes (docs/mod-system-phase3.md step 5): opga.log at load, at every scene.change and every 120 frames; one
-- queued action.
local function scene(s)
    if s == nil then return "?" end
    return string.format("(%d, %d, %d)", s.type, s.sub, s.arg)
end

opga.log.info(string.format("loaded: api %s, scene.change %s, frame %s, battle.hit_result %s", opga.api.version,
    tostring(opga.api.has("scene.change")), tostring(opga.api.has("frame")), tostring(opga.api.has("battle.hit_result"))))
opga.actions.ping("load")

local changes = 0
opga.hook.event("scene.change", function(ctx)
    changes += 1
    opga.log.info(string.format("scene.change %d: from %s to %s, branch 0x%02X, result %d", changes, scene(ctx.from),
        scene(ctx.to), ctx.branch, ctx.result))
end)

local frames = 0
opga.hook.event("frame", function(ctx)
    frames += 1
    if frames ~= ctx.number then
        opga.log.error(string.format("frame count %d, but the point says %d", frames, ctx.number))
    end
    if frames % 120 == 0 then opga.log.info(string.format("frame %d", frames)) end
end)
