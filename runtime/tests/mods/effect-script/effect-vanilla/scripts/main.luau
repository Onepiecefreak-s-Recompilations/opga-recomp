-- effect-vanilla (docs/mod-system-phase9.md step 11): every item_effect point subscribed and passing through.
local calls = 0
opga.hook.filter("item_effect.applying", { before = function(ctx) calls += 1 end, after = function(ctx) end })
opga.hook.filter("item_effect.mirror", function(ctx, bits) calls += 1 return bits end)
opga.hook.filter("item_effect.guard_break", { before = function(ctx) calls += 1 end, after = function(ctx) end })
opga.hook.filter("item_effect.armor", { before = function(ctx) calls += 1 end, after = function(ctx) end })
opga.hook.filter("item_effect.free_skill", function(ctx, free) calls += 1 return free end)
opga.hook.veto("item_effect.can_guard", function(ctx) calls += 1 return true end)
opga.hook.event("battle.end", function(ctx)
    opga.log.info(string.format("battle.end: %d pass-through calls", calls))
end)
