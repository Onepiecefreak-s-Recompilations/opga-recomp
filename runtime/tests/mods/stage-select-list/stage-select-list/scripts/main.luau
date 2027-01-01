-- stage-select-list (docs/mod-system-phase5.md step 8): select.stages as a list. Fusha Village A is removed (its cell,
-- place 0, stays empty) and Arlong Park A (place 4) changes places with Rogue Town B (place 6); every other cell keeps
-- its stage. An add is refused (extended stages come on runtime pages).
opga.log.info(string.format("loaded: select.stages %s", tostring(opga.api.has("select.stages"))))

opga.hook.list("select.stages", function(ctx, list)
    local before = table.concat(list:ids(), ",")
    local removed = list:remove("vanilla:fsm_a")
    local moved1 = list:move("vanilla:lgt_b", { before = "vanilla:arp_a" })
    local moved2 = list:move("vanilla:arp_a", { after = "vanilla:arp_b" })
    local added = list:add("stage-select-list:new", 0x40)
    opga.log.info(string.format("select.stages: %s -> %s (removed %s, moved %s %s, added %s)", before,
        table.concat(list:ids(), ","), tostring(removed), tostring(moved1), tostring(moved2), tostring(added)))
end)
