-- status-vanilla (docs/mod-system-phase9.md step 7, the identity fixture of status-script-identity): every vanilla
-- status's tick goes through a provider that returns vanilla() (the hide-and-run of L4 for all 16), status.from_hit has
-- a before and an after half that change nothing, status.applying allows everything; nothing of the game changes.
local names = { "burning", "poison", "spin", "frozen", "oil", "bind", "strong_poison", "spin_model", "frozen_hold",
    "script_timer", "shock_mark", "confusion", "forced_combo", "status_10", "overlay", "carried" }

local calls, hits, applied, ended = 0, 0, 0, 0
for _, name in ipairs(names) do
    opga.hook.provide("status.tick", "vanilla:" .. name, function(ctx, vanilla)
        calls += 1
        return vanilla()
    end)
end

opga.hook.filter("status.from_hit", {
    before = function(ctx) hits += 1 end,
    after = function(ctx) end,
})
opga.hook.veto("status.applying", function(ctx) return true end)
opga.hook.event("status.applied", function(ctx) applied += 1 end)
opga.hook.event("status.ended", function(ctx) ended += 1 end)

opga.hook.event("battle.end", function(ctx)
    opga.log.info(string.format("battle.end: %d tick calls through vanilla(), %d hits, %d applied, %d ended", calls, hits,
        applied, ended))
end)
