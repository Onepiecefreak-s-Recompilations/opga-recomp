-- effect-script (docs/mod-system-phase9.md step 11): the item-effect filters in a forced Versus round, with effect-add.
--   item_effect.armor       armoured (before half) while effect-add:wall is on and the attack class is below 0x18;
--                           the after half counts the hits absorbed
--   item_effect.can_guard   denies guarding while effect-add:haste is on (effect-add:edge acts as the sword, whose
--                           guard refusal the game makes itself, so the veto would never be asked for it)
--   item_effect.free_skill  the support call (move 0x15) is free while effect-add:haste is on
-- The counts are logged at battle.end.
opga.log.info(string.format("loaded: item_effect.armor %s, item_effect.can_guard %s, status.effect_get %s",
    tostring(opga.api.has("item_effect.armor")), tostring(opga.api.has("item_effect.can_guard")),
    tostring(opga.api.has("status.effect_get"))))

local armored, absorbed, denied, freed = 0, 0, 0, 0

local function on(player, effect)
    local e = opga.status.effect_get(player, effect)
    return e ~= nil and e.active
end

opga.hook.filter("item_effect.armor", {
    before = function(ctx)
        if on(ctx.player, "effect-add:wall") and ctx.attack_class < 0x18 then
            ctx.armored = true
            armored += 1
        end
    end,
    after = function(ctx)
        if ctx.absorbed then absorbed += 1 end
    end,
})

opga.hook.veto("item_effect.can_guard", function(ctx)
    if on(ctx.player, "effect-add:haste") then
        denied += 1
        return false
    end
    return true
end)

opga.hook.filter("item_effect.free_skill", function(ctx, free)
    if ctx.phase == "check" and ctx.first <= 0x15 and 0x15 <= ctx.last and on(ctx.player, "effect-add:haste") then
        freed += 1
        return true
    end
    return free
end)

opga.hook.event("battle.end", function(ctx)
    opga.log.info(string.format("battle.end: armor %d armoured, %d absorbed; can_guard %d denied; free_skill %d freed",
        armored, absorbed, denied, freed))
end)
