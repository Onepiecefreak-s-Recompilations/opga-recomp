-- status-script (docs/mod-system-phase9.md step 7): the status hook points and opga.status in a forced Versus round.
--   status.applying  denies burning (vanilla:burning) on player 1 (ctx.player 0)
--   status.tick      vanilla:poison heals 10 HP every 60 frames (elapsed % 60 == 0) instead of the game's case; at
--                    elapsed 120 it sets oil (vanilla:oil, no time limit) through opga.status.set, at elapsed 240 clears
--                    it through opga.status.clear, and logs opga.status.get of the poison each time
--   status.applied / status.ended   logged with their cause
-- vanilla() is never called: the count is logged at battle.end.
opga.log.info(string.format("loaded: status.applying %s, status.tick %s, status.set %s, status.get %s",
    tostring(opga.api.has("status.applying")), tostring(opga.api.has("status.tick")),
    tostring(opga.api.has("status.set")), tostring(opga.api.has("status.get"))))

local vanillaCalls = 0
local heals = 0

opga.hook.veto("status.applying", function(ctx)
    if ctx.player == 0 and ctx.status_id == "vanilla:burning" then
        opga.log.info(string.format("applying denied: P%d %s (%d frames, cause %s)", ctx.player + 1, ctx.status_id,
            ctx.frames, ctx.cause))
        return false
    end
    return true
end)

local function describe(s)
    if s == nil then return "nil" end
    return string.format("%s active %s dur %d elapsed %d order %d", s.name, tostring(s.active), s.duration, s.elapsed,
        s.order)
end

opga.hook.provide("status.tick", "vanilla:poison", function(ctx, vanilla)
    if ctx.elapsed % 60 ~= 0 then return 0 end
    heals += 1
    opga.log.info(string.format("tick: P%d %s elapsed %d: heal 10 (%s)", ctx.player + 1, ctx.status_id, ctx.elapsed,
        describe(opga.status.get(ctx.player, "vanilla:poison"))))
    if ctx.elapsed == 120 then
        opga.log.info(string.format("set oil: %s", tostring(opga.status.set(ctx.player, "vanilla:oil", 0))))
    elseif ctx.elapsed == 240 then
        opga.log.info(string.format("clear oil: %s (%s)", tostring(opga.status.clear(ctx.player, 4)),
            describe(opga.status.get(ctx.player, 4))))
    end
    return 10
end)

opga.hook.event("status.applied", function(ctx)
    opga.log.info(string.format("applied: P%d %s (%d) dur %d cause %s", ctx.player + 1, ctx.status_id, ctx.status,
        ctx.duration, ctx.cause))
end)

opga.hook.event("status.ended", function(ctx)
    opga.log.info(string.format("ended: P%d %s (%d) elapsed %d cause %s", ctx.player + 1, ctx.status_id, ctx.status,
        ctx.elapsed, ctx.cause))
end)

opga.hook.event("battle.end", function(ctx)
    opga.log.info(string.format("battle.end: %d heals, vanilla() called %d times", heals, vanillaCalls))
end)
