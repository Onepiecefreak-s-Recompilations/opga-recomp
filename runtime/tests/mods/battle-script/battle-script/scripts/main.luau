-- battle-script (docs/mod-system-phase3.md step 8): halves all damage to player 1 (battle.damage, a before half that
-- writes `amount`), sets every CPU fighter's level to 3 (ai.level), returns bgm_tours (0x80BF) as the stage music
-- (stage.music) and logs each battle event once.
local BGM_TOURS = 0x80BF

opga.log.info(string.format("loaded: battle.damage %s, ai.level %s, stage.music %s, battle.start %s",
    tostring(opga.api.has("battle.damage")), tostring(opga.api.has("ai.level")), tostring(opga.api.has("stage.music")),
    tostring(opga.api.has("battle.start"))))

local halved = 0
opga.hook.filter("battle.damage", function(ctx)
    if ctx.player ~= 0 or ctx.amount >= 0 then return end
    local amount = ctx.amount
    ctx.amount = -((-amount) // 2)
    halved += 1
    if halved <= 3 then
        opga.log.info(string.format("P1 damage %d -> %d (hp taken %d of %d)", amount, ctx.amount, ctx.hp_taken, ctx.max_hp))
    end
end)

local levels = {}
opga.hook.filter("ai.level", function(ctx, level)
    if levels[ctx.player] ~= level then
        levels[ctx.player] = level
        opga.log.info(string.format("ai.level P%d: %d -> 3", ctx.player + 1, level))
    end
    return 3
end)

opga.hook.filter("stage.music", function(ctx, track)
    opga.log.info(string.format("stage.music: type %d stage %d track 0x%X -> 0x%X", ctx.type, ctx.stage, track, BGM_TOURS))
    return BGM_TOURS
end)

local seen = {}
local function once(name, text)
    if seen[name] then return end
    seen[name] = true
    opga.log.info(name .. ": " .. text)
end

opga.hook.event("battle.start", function(ctx)
    once("battle.start", string.format("type %d stage %d wins %d, P1 %d (cpu %d), P2 %d (cpu %d)", ctx.type, ctx.stage,
        ctx.wins_needed, ctx.p1.character, ctx.p1.cpu, ctx.p2.character, ctx.p2.cpu))
end)
opga.hook.event("battle.round_start", function(ctx)
    once("battle.round_start", string.format("round %d, wins %d-%d", ctx.round, ctx.p1_wins, ctx.p2_wins))
end)
opga.hook.event("battle.ko", function(ctx)
    once("battle.ko", string.format("round %d, winner %d", ctx.round, ctx.winner))
end)
opga.hook.event("battle.end", function(ctx)
    once("battle.end", string.format("%s, round %d, wins %d-%d", ctx.reason, ctx.round, ctx.p1_wins, ctx.p2_wins))
end)
