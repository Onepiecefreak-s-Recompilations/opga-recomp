-- ai-vanilla (docs/mod-system-phase6.md step 10, game case ai-identity): every AI provider of vanilla:luf returns
-- vanilla(), so with the same rand seed the CPU's picks equal those of a run without the mod.
local calls = { command = 0, mode = 0, target = 0, tick = 0 }

opga.hook.event("ai.tick", function(ctx) calls.tick += 1 end)
opga.hook.provide("ai.choose_command", "vanilla:luf", function(ctx, vanilla) calls.command += 1; return vanilla() end)
opga.hook.provide("ai.select_mode", "vanilla:luf", function(ctx, vanilla) calls.mode += 1; return vanilla() end)
opga.hook.provide("ai.choose_target", "vanilla:luf", function(ctx, vanilla) calls.target += 1; return vanilla() end)

opga.hook.event("battle.ko", function(ctx)
    opga.log.info(string.format("ai-vanilla: choose_command %d select_mode %d choose_target %d tick %d",
        calls.command, calls.mode, calls.target, calls.tick))
end)
