-- costume-random (docs/mod-system-phase6.md step 5): select.characters keeps only Luffy on the page (the random pick's
-- seed skip then always lands on him), and costume.owned leaves him costume 0 and costume-add:straw-coat (index 5):
-- sun-vest (6) and his vanilla costumes 1-4 are locked. Every Y draw must name costume 0 or 5.
opga.hook.list("select.characters", function(ctx, list)
    for _, id in ipairs(list:ids()) do
        if id ~= "vanilla:luf" then list:remove(id) end
    end
end)

opga.hook.filter("costume.owned", function(ctx, owned)
    if ctx.fighter == 0 then return ctx.index == 0 or ctx.index == 5 end
    return owned
end)
