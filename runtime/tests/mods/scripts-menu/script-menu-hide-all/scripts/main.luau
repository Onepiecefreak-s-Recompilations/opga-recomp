-- script-menu-hide-all (docs/mod-system-phase3.md step 7): removes every entry of menu.grand_battle. A list needs one
-- entry to show, so after all subscribers the runtime keeps the game's list and the report gets a warning.
opga.hook.list("menu.grand_battle", function(ctx, list)
    local removed = 0
    for _, id in ipairs(list:ids()) do
        if list:remove(id) then removed += 1 end
    end
    opga.log.info(string.format("menu.grand_battle: removed %d entries, %d left", removed, #list:ids()))
end)
