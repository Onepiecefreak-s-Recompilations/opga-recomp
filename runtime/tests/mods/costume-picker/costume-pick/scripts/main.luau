-- costume-pick (docs/mod-system-phase6.md step 5): every costume of Luffy is owned, so the character select offers his
-- eight (costume-add:straw-coat, vanilla:luf/0-4, costume-add:sun-vest, costume-pick:green) and the picker scrolls.
opga.hook.filter("costume.owned", function(ctx, owned)
    if ctx.fighter == 0 then return true end
    return owned
end)
