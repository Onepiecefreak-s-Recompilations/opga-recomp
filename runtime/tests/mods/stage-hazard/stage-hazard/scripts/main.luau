-- stage-hazard (docs/mod-system-phase5.md step 4): script providers on slots 9-17 of stage-hazard:field (0x40, base
-- fsm_a, a Versus round of two idle players).
--   stage.handle_event event 6 (the round runs) starts the push, event 7 (after the KO) ends it;
--   stage.push         P1 (ctx.player 1) gets PUSH_X added to its push velocity every call: it drifts along +x;
--   stage.ground_query the floor is 1.0 higher inside the box around P1's start (measured on fsm_a in a no-mod run);
--   stage.over_floor   no position is over a floor (the enemy spawner is not used in Versus);
--   line_query, material_at, attack_contact, body_contact, fighter_late, slot16: vanilla() passed through, counted.
-- stage.exit logs the counts.
local FIELD = "stage-hazard:field"
local START_X, START_Z = 0.0, 3.0  -- P1's start on fsm_a (the no-mod run: 0.000 1.858 3.000; P2 at z -3)
local BOX = 3.0                     -- half size of the raised box in x
local BOX_Z = 1.5                   -- and in z (P2 stays outside)
local PUSH_X = 0.005                -- per push call of P1, from the round start (event 6) to the KO (event 7)
local fighting = false

opga.log.info(string.format("loaded: stage.push %s, stage.ground_query %s, stage.over_floor %s, stage.material_at %s",
    tostring(opga.api.has("stage.push")), tostring(opga.api.has("stage.ground_query")),
    tostring(opga.api.has("stage.over_floor")), tostring(opga.api.has("stage.material_at"))))

local n = { push = 0, pushed = 0, ground = 0, raised = 0, line = 0, hits = 0, over = 0, material = 0, attack = 0,
    body = 0, late = 0, slot16 = 0 }

opga.hook.provide("stage.push", FIELD, function(ctx, vanilla)
    n.push += 1
    vanilla()
    if ctx.player == 1 and fighting then
        n.pushed += 1
        ctx.push_x = PUSH_X
        if n.pushed == 1 then opga.log.info(string.format("push: P1 kind %d at %.3f %.3f %.3f", ctx.kind, ctx.x, ctx.y, ctx.z)) end
    end
end)

opga.hook.provide("stage.handle_event", FIELD, function(ctx, vanilla)
    if ctx.event == 6 then fighting = true end
    if ctx.event == 7 then fighting = false end
    vanilla()
end)

opga.hook.provide("stage.ground_query", FIELD, function(ctx, vanilla)
    n.ground += 1
    local h = vanilla()
    if math.abs(ctx.x - START_X) <= BOX and math.abs(ctx.z - START_Z) <= BOX_Z and h > -1.0e30 then
        n.raised += 1
        return h + 1.0
    end
    return h
end)

opga.hook.provide("stage.over_floor", FIELD, function(ctx, vanilla)
    n.over += 1
    return false
end)

opga.hook.provide("stage.line_query", FIELD, function(ctx, vanilla)
    n.line += 1
    local hit = vanilla()
    if hit then n.hits += 1 end
    return hit
end)

opga.hook.provide("stage.material_at", FIELD, function(ctx, vanilla)
    n.material += 1
    return vanilla()
end)

opga.hook.provide("stage.attack_contact", FIELD, function(ctx, vanilla)
    n.attack += 1
    return vanilla()
end)

opga.hook.provide("stage.body_contact", FIELD, function(ctx, vanilla)
    n.body += 1
    vanilla()
end)

opga.hook.provide("stage.fighter_late", FIELD, function(ctx, vanilla)
    n.late += 1
    return vanilla()
end)

opga.hook.provide("stage.slot16", FIELD, function(ctx, vanilla)
    n.slot16 += 1
    return vanilla()
end)

opga.hook.provide("stage.exit", FIELD, function(ctx, vanilla)
    vanilla()
    opga.log.info(string.format("exit %s: push %d (P1 %d), ground %d (raised %d), line %d (hits %d), over_floor %d, material %d, attack %d, body %d, fighter_late %d, slot16 %d",
        ctx.stage, n.push, n.pushed, n.ground, n.raised, n.line, n.hits, n.over, n.material, n.attack, n.body, n.late, n.slot16))
end)
