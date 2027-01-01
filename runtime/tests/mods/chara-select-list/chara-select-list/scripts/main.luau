-- chara-select-list (docs/mod-system-phase6.md step 6): select.characters as a list. Shanks is removed (his cell, the
-- top of the second column, stays empty) and Luffy (third cell of the first column) changes places with Zolo (third
-- cell of the second column); every other cell keeps its fighter and the DATA row stays. An add is refused (extended
-- fighters come on runtime pages).
opga.log.info(string.format("loaded: select.characters %s", tostring(opga.api.has("select.characters"))))

opga.hook.list("select.characters", function(ctx, list)
    local before = table.concat(list:ids(), ",")
    local removed = list:remove("vanilla:syn")
    local moved1 = list:move("vanilla:zor", { before = "vanilla:luf" })
    local moved2 = list:move("vanilla:luf", { after = "vanilla:bib" })
    local added = list:add("chara-select-list:new", 0x20)
    opga.log.info(string.format("select.characters: %s -> %s (removed %s, moved %s %s, added %s)", before,
        table.concat(list:ids(), ","), tostring(removed), tostring(moved1), tostring(moved2), tostring(added)))
end)
