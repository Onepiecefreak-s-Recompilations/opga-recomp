-- item-script (docs/mod-system-phase9.md step 12): the item behaviour points with the fixture item-add.
opga.hook.veto("item.pickup", function(ctx)
    if ctx.player == 1 and ctx.id == "item-add:crate" then
        opga.log.info(string.format("pickup denied: P%d %s", ctx.player + 1, ctx.id))
        return false
    end
    return true
end)

opga.hook.event("item.picked_up", function(ctx)
    opga.log.info(string.format("picked up: P%d %s type 0x%X", ctx.player + 1, ctx.id, ctx.type))
end)

opga.hook.filter("item.release", {
    before = function(ctx)
        ctx.speed = 2
        opga.log.info(string.format("release: P%d %s mode %d speed x2", ctx.player + 1, ctx.id, ctx.mode))
    end,
})

opga.hook.provide("item.touch", "item-add:tonic", function(ctx, vanilla)
    vanilla()
    ctx.gauge = 100
    opga.log.info(string.format("touch: P%d %s, the data and 100 gauge", ctx.player + 1, ctx.id))
end)

opga.hook.filter("item.break", {
    before = function(ctx)
        opga.log.info(string.format("break: %s type 0x%X mode %d kind %d", ctx.id, ctx.type, ctx.mode, ctx.kind))
    end,
})

-- The firepot (item-add:firepot on vanilla:kagari, whose init sets its update callback): item.callback.update and
-- item.event run through the thunks and call vanilla().
local updates = 0
opga.hook.provide("item.callback.update", "item-add:firepot", function(ctx, vanilla)
    updates = updates + 1
    local result = vanilla()
    if updates == 1 or updates == 120 then
        opga.log.info(string.format("firepot update %d: object 0x%X vanilla() %d", updates, ctx.object, result))
    end
    return result
end)
opga.hook.provide("item.event", "item-add:firepot", function(ctx, vanilla)
    opga.log.info(string.format("firepot event 0x%X", ctx.event))
    vanilla()
end)
