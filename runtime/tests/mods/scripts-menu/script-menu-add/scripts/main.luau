-- script-menu-add (docs/mod-system-phase3.md step 7): adding to menu.top is refused (F14). The call returns false and
-- the runtime logs the refusal; the script is not stopped, so its later handlers still run.
opga.hook.list("menu.top", function(ctx, list)
    local added = list:add("script-menu-add:gallery", "gallery", { after = "top.treasure" })
    opga.log.info(string.format("menu.top: add returned %s, the list is %s", tostring(added), table.concat(list:ids(), ",")))
end)

opga.hook.event("menu.top.mode", function(ctx)
    opga.log.info(string.format("menu.top.mode: the top menu opens in mode %d", ctx.mode))
end)

opga.hook.list("menu.grand_battle", function(ctx, list)
    opga.log.info(string.format("still running: menu.grand_battle is %s", table.concat(list:ids(), ",")))
end)
