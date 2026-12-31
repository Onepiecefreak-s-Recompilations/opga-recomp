-- script-menu-order (docs/mod-system-phase3.md step 7): menu.top as a list. Options moves above Treasure and Card
-- Collection is removed (hidden); the main menu shows grand_adventure, grand_battle, options, treasure.
opga.log.info(string.format("loaded: menu.top %s, menu.grand_battle %s, menu.top.mode %s",
    tostring(opga.api.has("menu.top")), tostring(opga.api.has("menu.grand_battle")), tostring(opga.api.has("menu.top.mode"))))

opga.hook.list("menu.top", function(ctx, list)
    local before = table.concat(list:ids(), ",")
    local moved = list:move("top.options", { before = "top.treasure" })
    local removed = list:remove("top.card_collection")
    opga.log.info(string.format("menu.top: %s -> %s (moved %s, removed %s)", before, table.concat(list:ids(), ","),
        tostring(moved), tostring(removed)))
end)
