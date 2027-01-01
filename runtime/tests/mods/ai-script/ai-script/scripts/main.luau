-- ai-script (docs/mod-system-phase6.md step 10): the four AI points of I8 on the CPU vanilla:luf. ai.choose_command
-- answers { attack = 1, step = 0xB } (the pair of action 0x10) without running the game's picker, ai.select_mode answers
-- mode 4 (3 when the game asks for 4) for the first 120 updates and the game's mode after them (mode 4 makes the Versus
-- CPU pick no attack), ai.choose_target answers 0 (the caller's default plan) for its first 100 calls without running the
-- game's plan, then the game's answer (vanilla()), counting the 1s; ai.tick counts per player.
-- At battle.ko the counts are logged for the check to compare with the chara probe's.
opga.log.info(string.format("loaded: ai.tick %s, ai.choose_command %s, ai.select_mode %s, ai.choose_target %s",
    tostring(opga.api.has("ai.tick")), tostring(opga.api.has("ai.choose_command")), tostring(opga.api.has("ai.select_mode")),
    tostring(opga.api.has("ai.choose_target"))))

local ticks = { [0] = 0, [1] = 0 }
local commands, modes, targets, ones = 0, 0, 0, 0
local wanted = -1

opga.hook.event("ai.tick", function(ctx)
    ticks[ctx.player] += 1
end)

opga.hook.provide("ai.choose_command", "vanilla:luf", function(ctx, vanilla)
    commands += 1
    return { attack = 1, step = 0xB }
end)

opga.hook.provide("ai.select_mode", "vanilla:luf", function(ctx, vanilla)
    modes += 1
    local game = vanilla()
    if modes > 120 then return game end
    wanted = if game == 4 then 3 else 4
    return wanted
end)

opga.hook.provide("ai.choose_target", "vanilla:luf", function(ctx, vanilla)
    targets += 1
    if targets <= 100 then return 0 end
    local game = vanilla()
    if game == 1 then ones += 1 end
    return game
end)

opga.hook.event("battle.ko", function(ctx)
    opga.log.info(string.format("ai-script: ticks P1 %d P2 %d; choose_command %d select_mode %d (mode %d) choose_target %d (1 answered %d)",
        ticks[0], ticks[1], commands, modes, wanted, targets, ones))
end)
