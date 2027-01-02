-- script-item (docs/mod-system-phase9.md step 12): the item points and the opga.item namespace at load.
opga.log.info(string.format("loaded: item.touch %s, item.event %s, item.callback.update %s, item.use %s, item.pickup %s, " ..
    "item.picked_up %s, item.release %s, item.damage %s, item.break %s, item.ai %s, opga.item %s, release %s, get %s, held %s",
    tostring(opga.api.has("item.touch")), tostring(opga.api.has("item.event")), tostring(opga.api.has("item.callback.update")),
    tostring(opga.api.has("item.use")), tostring(opga.api.has("item.pickup")), tostring(opga.api.has("item.picked_up")),
    tostring(opga.api.has("item.release")), tostring(opga.api.has("item.damage")), tostring(opga.api.has("item.break")),
    tostring(opga.api.has("item.ai")), tostring(opga.api.has("opga.item")), tostring(opga.api.has("opga.item.release")),
    type(opga.item.get), type(opga.item.held)))

opga.hook.provide("item.touch", "vanilla:meat", function(ctx, vanilla) vanilla() end)
opga.hook.provide("item.callback.update", "vanilla:bat", function(ctx, vanilla) return vanilla() end)
opga.hook.veto("item.pickup", function(ctx) return true end)
opga.hook.filter("item.release", { before = function(ctx) end })
opga.hook.filter("item.ai", function(ctx, kind) return kind end)
