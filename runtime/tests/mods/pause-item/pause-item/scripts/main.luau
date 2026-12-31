-- pause-item (docs/mod-system-phase3.md step 9): adds "Mod item" (lang/en.toml mod_item, drawn by the text service from
-- the game's own menu font) under the battle pause menu's items and Cheats. Selecting it logs a line and turns a slow
-- battle clock on or off: while it is on, the battle.clock before half gives back half of the game's step (10/9 a tick),
-- so the time limit runs at half speed. The game does not count down while the round is paused (UpdateTimer still runs),
-- so the after half, which sees the clock the game's step left, takes back a half step the game did not use.
local label = opga.text.label("mod_item")
opga.log.info(string.format("loaded: %s, text %s, menu.pause %s, battle.clock %s", tostring(label),
    tostring(opga.text.get("mod_item")), tostring(opga.api.has("menu.pause")), tostring(opga.api.has("battle.clock"))))

local slow = false
local selected = 0
local function on_select()
    selected += 1
    slow = not slow
    opga.log.info(string.format("Mod item selected (%d): slow clock %s", selected, slow and "on" or "off"))
end

opga.hook.list("menu.pause", function(ctx, list)
    local added = list:add("pause-item.mod_item", { label = label, on_select = on_select })
    opga.log.info(string.format("pause menu (mode %s): %s; added %s", tostring(ctx.mode), table.concat(list:ids(), ", "),
        tostring(added)))
end)

local HALF_STEP = 5 / 9
local owed, start, given = 0, 0, false
local ticks = 0
opga.hook.filter("battle.clock", {
    before = function(ctx)
        local clock = ctx.clock - owed
        owed = 0
        given = slow and clock >= 0
        if given then clock += HALF_STEP end
        if clock ~= ctx.clock then ctx.clock = clock end
        start = clock
    end,
    after = function(ctx)
        if not given then return end
        if ctx.clock < start - 0.001 then
            ticks += 1
            if ticks == 1 or ticks % 300 == 0 then
                opga.log.info(string.format("slow clock: tick %d, clock %.2f", ticks, ctx.clock))
            end
        else
            owed = HALF_STEP  -- the game did not count this frame (paused): take the half step back next time
        end
    end,
})
