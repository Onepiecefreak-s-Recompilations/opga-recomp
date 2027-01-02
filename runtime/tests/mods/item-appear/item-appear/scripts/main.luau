-- item-appear (docs/mod-system-phase9.md step 15): the spawning points with the fixtures item-add and item-appear's data.
local lists = 0
opga.hook.list("item.appear", function(ctx, list)
    lists += 1
    if ctx.entry == 0 then
        opga.log.info(string.format("appear: stage %s entry %d list %s: %s", ctx.stage_id, ctx.entry, ctx.list, table.concat(list:ids(), ",")))
    end
end)

opga.hook.filter("item.drop_level", function(ctx, entry)
    opga.log.info(string.format("drop level: battle type %d setting %d vanilla %d -> %d limit %d", ctx.battle_type, ctx.setting, ctx.vanilla, entry, ctx.limit))
    return entry
end)

opga.hook.filter("item.odds_blend", function(ctx, blend)
    opga.log.info(string.format("odds blend: battle type %d wait %.1f blend %.1f", ctx.battle_type, ctx.wait, blend))
    return blend
end)

local drops = 0
opga.hook.event("item.spawned", function(ctx)
    drops += 1
    opga.log.info(string.format("spawned: %s type 0x%X point %d object 0x%X", ctx.id, ctx.type, ctx.point, ctx.object))
    if drops == 1 then
        local fire = opga.item.spawn_hazard("vanilla:fire_patch", ctx.x, ctx.y, ctx.z)
        local tonic = opga.item.spawn("item-add:tonic", ctx.x, ctx.y + 1.0, ctx.z)
        opga.log.info(string.format("spawn actions: fire patch %s tonic %s", fire and string.format("0x%X", fire) or "nil",
            tonic and string.format("0x%X", tonic) or "nil"))
    end
end)

opga.hook.filter("item.contents", function(ctx, contents)
    opga.log.info(string.format("contents: %s 0x%X flags %d -> 0x%X", ctx.id, ctx.container, ctx.flags, contents))
    return contents
end)

local asked = 0
opga.hook.veto("item.can_spawn", function(ctx)
    asked += 1
    if asked <= 4 then opga.log.info(string.format("can spawn: %s 0x%X list %s", ctx.id, ctx.type, ctx.list)) end
    return true
end)

-- The crate swung at P2 by the case's release breaks as in item-behaviour (twice the speed).
opga.hook.filter("item.release", {
    before = function(ctx)
        if ctx.id == "item-add:crate" then ctx.speed = 2 end
    end,
})
