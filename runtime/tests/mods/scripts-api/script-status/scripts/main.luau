-- script-status (docs/mod-system-phase9.md step 7): the five status points and the opga.status namespace at load.
opga.log.info(string.format("loaded: status.from_hit %s, status.applying %s, status.applied %s, status.ended %s, " ..
    "status.tick %s, opga.status %s, get %s, set %s, clear %s", tostring(opga.api.has("status.from_hit")),
    tostring(opga.api.has("status.applying")), tostring(opga.api.has("status.applied")),
    tostring(opga.api.has("status.ended")), tostring(opga.api.has("status.tick")), tostring(opga.api.has("opga.status")),
    type(opga.status.get), type(opga.status.set), type(opga.status.clear)))

opga.hook.filter("status.from_hit", { before = function(ctx) end })
opga.hook.veto("status.applying", function(ctx) return true end)
opga.hook.event("status.applied", function(ctx) end)
opga.hook.event("status.ended", function(ctx) end)
opga.hook.provide("status.tick", "vanilla:poison", function(ctx, vanilla) return vanilla() end)
