-- item-vanilla (docs/mod-system-phase9.md step 12): the identity fixture. Every provider returns vanilla(), every filter
-- and veto passes; the calls are counted and logged at battle.end.
local count = {}
local function seen(name) count[name] = (count[name] or 0) + 1 end

for _, key in ipairs({ "vanilla:meat", "vanilla:sword" }) do
    opga.hook.provide("item.touch", key, function(ctx, vanilla) seen("touch"); vanilla() end)
end
for _, key in ipairs({ "vanilla:barrel", "vanilla:meat", "vanilla:sword" }) do
    opga.hook.provide("item.event", key, function(ctx, vanilla) seen("event"); vanilla() end)
    for _, callback in ipairs({ "init", "exit", "update", "draw" }) do
        opga.hook.provide("item.callback." .. callback, key, function(ctx, vanilla) seen(callback); return vanilla() end)
    end
end
opga.hook.provide("item.use", "vanilla:barrel", function(ctx, vanilla) seen("use"); return vanilla() end)
opga.hook.veto("item.pickup", function(ctx) seen("pickup"); return true end)
opga.hook.event("item.picked_up", function(ctx) seen("picked_up") end)
opga.hook.filter("item.release", { before = function(ctx) seen("release") end, after = function(ctx, result) return result end })
opga.hook.filter("item.damage", { before = function(ctx) seen("damage") end, after = function(ctx, damage) return damage end })
opga.hook.filter("item.break", { before = function(ctx) seen("break") end })
opga.hook.filter("item.ai", function(ctx, kind) seen("ai"); return kind end)

opga.hook.event("battle.end", function(ctx)
    local names = {}
    for name, n in pairs(count) do table.insert(names, name .. " " .. n) end
    table.sort(names)
    opga.log.info("calls: " .. table.concat(names, ", "))
end)
