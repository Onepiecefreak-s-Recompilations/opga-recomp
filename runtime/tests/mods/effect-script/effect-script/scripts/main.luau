-- effect-script (docs/mod-system-phase9.md step 11): the item-effect filters in a forced Versus round, with effect-add.
--   item_effect.armor       armoured (before half) while effect-add:wall is on and the attack class is below 0x18;
--                           the after half counts the hits absorbed
--   item_effect.can_guard   denies guarding while effect-add:haste is on (effect-add:edge acts as the sword, whose
--                           guard refusal the game makes itself, so the veto would never be asked for it)
--   item_effect.free_skill  the support call (move 0x15) is free while effect-add:haste is on
--   ai.choose_command       the CPU vanilla:luf (the armor run's level 4 P2) never grabs: its grab pick, AI attack 7
--                           (action 0xD of the steps 0xB, 0xE and 0x12; step 0xB presses pad word 0x8020, A with the
--                           analog R), becomes attack 0 step 0xB (action 0, A); every other pick is the game's. The armour
--                           leaves grabs and throws to the game (attack classes 0x18-0x1B, reactions 7, 8, 0x10-0x13):
--                           one run's CPU grabbed P1 and landed no hit the armour takes in 900 frames (P248; seen: picks of
--                           attack 7, then P1 damage 90 and 50 without an armor line, the grab and its throw).
-- The counts are logged at battle.end.
opga.log.info(string.format("loaded: item_effect.armor %s, item_effect.can_guard %s, status.effect_get %s",
    tostring(opga.api.has("item_effect.armor")), tostring(opga.api.has("item_effect.can_guard")),
    tostring(opga.api.has("status.effect_get"))))

local armored, absorbed, denied, freed = 0, 0, 0, 0
local picks, grabs = 0, 0

opga.hook.provide("ai.choose_command", "vanilla:luf", function(ctx, vanilla)
    local pick = vanilla()
    if pick.attack < 0 then return pick end
    picks += 1
    if pick.attack == 7 then
        grabs += 1
        return { attack = 0, step = 0xB }
    end
    return pick
end)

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
    opga.log.info(string.format("battle.end: ai.choose_command %d picks, %d grabs replaced", picks, grabs))
end)
