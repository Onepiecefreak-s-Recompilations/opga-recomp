-- chara-special (docs/mod-system-phase6.md step 11): the three fighter special providers of chara-special:sand (base
-- vanilla:crc), each calling vanilla() (Crocodile's own Init and Update; Release is 0 for every fighter) and counting
-- its calls; at battle.ko the counts are logged for the check to compare with the runtime's.
local SAND = "chara-special:sand"

opga.log.info(string.format("loaded: fighter.special.init %s, fighter.special.release %s, fighter.special.update %s",
    tostring(opga.api.has("fighter.special.init")), tostring(opga.api.has("fighter.special.release")),
    tostring(opga.api.has("fighter.special.update"))))

local counts = { init = 0, release = 0, update = 0 }
local frameMismatch = false

opga.hook.provide("fighter.special.init", SAND, function(ctx, vanilla)
    counts.init += 1
    opga.log.info(string.format("init %s id 0x%X player %d", ctx.fighter, ctx.id, ctx.player))
    vanilla()
end)

opga.hook.provide("fighter.special.update", SAND, function(ctx, vanilla)
    counts.update += 1
    if ctx.frame ~= counts.update and not frameMismatch then
        frameMismatch = true
        opga.log.info(string.format("update: frame %d at call %d", ctx.frame, counts.update))
    end
    vanilla()
end)

opga.hook.provide("fighter.special.release", SAND, function(ctx, vanilla)
    counts.release += 1
    opga.log.info(string.format("release %s id 0x%X", ctx.fighter, ctx.id))
    vanilla()
end)

opga.hook.event("battle.ko", function(ctx)
    opga.log.info(string.format("chara-special: init %d update %d release %d", counts.init, counts.update, counts.release))
end)
