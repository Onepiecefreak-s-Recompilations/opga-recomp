-- costume-add (docs/mod-system-phase6.md step 3): the costume points are bound, and costume.label of sun-vest is this
-- mod's provider (its answer is read by opga.costume.label and, from step 5, the picker).
opga.log.info(string.format("costume points: list %s, owned %s, label %s, api %s", tostring(opga.api.has("costume.list")),
    tostring(opga.api.has("costume.owned")), tostring(opga.api.has("costume.label")), tostring(opga.api.has("costume"))))

opga.hook.provide("costume.label", "costume-add:sun-vest", function(ctx, vanilla)
    return "Sun Vest (" .. tostring(ctx.index + 1) .. "P)"
end)

-- In a game (game case costume-store): once the record is there (Luffy owns his costume 0 on every save), the owned
-- state and labels of a few costumes; then robe (an extended index: the store) and red-two (slot 2 of costume-add:red:
-- SetCostumeOwned through the extended record) are unlocked, and the next frame logs them again.
local ASK = { "vanilla:luf/0", "vanilla:luf/1", "vanilla:luf/4", "vanilla:zor/1", "sun-vest", "robe", "red-zero", "red-one", "red-two" }
local step = 0

local function states()
    local out = {}
    for _, id in ipairs(ASK) do
        table.insert(out, id .. "=" .. tostring(opga.costume.owned(id)))
    end
    return table.concat(out, " ")
end

opga.hook.event("frame", function(ctx)
    if step >= 2 then return end
    if step == 0 then
        if not opga.costume.owned("vanilla:luf/0") then return end
        opga.log.info("costumes owned (frame " .. tostring(ctx.number) .. "): " .. states())
        opga.log.info("costume list vanilla:luf: " .. table.concat(opga.costume.list("vanilla:luf"), " "))
        opga.log.info("costume list costume-add:red: " .. table.concat(opga.costume.list("red"), " "))
        opga.log.info("costume labels: sun-vest=" .. opga.costume.label("sun-vest") .. " vanilla:luf/1=" ..
            opga.costume.label("vanilla:luf/1") .. " vanilla:luf/2=" .. opga.costume.label("vanilla:luf/2") .. " robe=" ..
            opga.costume.label("robe"))
        local red = opga.costume.get("red-two")
        opga.log.info(string.format("costume red-two: fighter 0x%X index %d model %d base %s", red.fighter, red.index, red.model, red.base))
        opga.costume.unlock("robe")
        opga.costume.unlock("red-two")
        step = 1
    else
        opga.log.info("costumes owned after the unlocks: " .. states())
        step = 2
    end
end)
