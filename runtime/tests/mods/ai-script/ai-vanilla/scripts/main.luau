-- ai-vanilla (docs/mod-system-phase6.md step 10, game case ai-identity): every AI provider of vanilla:luf returns
-- vanilla(), so with the same rand seed the CPU's picks equal those of a run without the mod.
-- P189: each provider logs what its vanilla() returned, numbered per player as the calls enter, for ai-identity to
-- compare with the chara probe's lines of the same call: "command <n> P<p> vanilla <attack>/<step>" for each
-- choose_command call whose vanilla() picked an attack (the probe's "ai pick: ... call <n>"), "target <n> P<p> plan <plan>
-- vanilla 1" for each choose_target call whose vanilla() returned 1 (the probe's "ai target: ... call <n> ... returned
-- 1"), "mode P<p> <old> -> <new> at update <n>" for each change of select_mode's vanilla() (the probe's "ai mode:" lines).
-- The count line at battle.ko also counts the vanilla() calls, one per provider call.
local calls = { command = { [0] = 0, [1] = 0 }, mode = { [0] = 0, [1] = 0 }, target = { [0] = 0, [1] = 0 }, tick = 0 }
local ran = { command = 0, mode = 0, target = 0 }
local lastMode = {}

local function hex(v)
    return string.format("0x%X", v)
end

-- vanilla(), counted at every call (a provider that ran the game's code twice for one call shows in the count line).
local function counted(kind, vanilla)
    return function()
        ran[kind] += 1
        return vanilla()
    end
end

opga.hook.event("ai.tick", function(ctx) calls.tick += 1 end)

opga.hook.provide("ai.choose_command", "vanilla:luf", function(ctx, vanilla)
    calls.command[ctx.player] += 1
    local n = calls.command[ctx.player]
    local pick = counted("command", vanilla)()
    if pick.attack >= 0 then
        opga.log.info(string.format("ai-vanilla: command %d P%d vanilla %s/%s", n, ctx.player + 1, hex(pick.attack), hex(pick.step)))
    end
    return pick
end)

opga.hook.provide("ai.select_mode", "vanilla:luf", function(ctx, vanilla)
    calls.mode[ctx.player] += 1
    local n = calls.mode[ctx.player]
    local mode = counted("mode", vanilla)()
    local last = lastMode[ctx.player]
    if last ~= nil and mode ~= last then
        opga.log.info(string.format("ai-vanilla: mode P%d %s -> %s at update %d", ctx.player + 1, hex(last), hex(mode), n))
    end
    lastMode[ctx.player] = mode
    return mode
end)

opga.hook.provide("ai.choose_target", "vanilla:luf", function(ctx, vanilla)
    calls.target[ctx.player] += 1
    local n = calls.target[ctx.player]
    local handled = counted("target", vanilla)()
    if handled ~= 0 then
        opga.log.info(string.format("ai-vanilla: target %d P%d plan %d vanilla 1", n, ctx.player + 1, ctx.plan))
    end
    return handled
end)

opga.hook.event("battle.ko", function(ctx)
    local command = calls.command[0] + calls.command[1]
    local mode = calls.mode[0] + calls.mode[1]
    local target = calls.target[0] + calls.target[1]
    opga.log.info(string.format("ai-vanilla: choose_command %d select_mode %d choose_target %d tick %d; vanilla() calls %d %d %d; last mode P2 %s",
        command, mode, target, calls.tick, ran.command, ran.mode, ran.target, lastMode[1] ~= nil and hex(lastMode[1]) or "-"))
end)
