-- sound-script (docs/mod-system-phase3.md step 10): plays its chime cue three seconds after the title appears
-- (opga.sound.play, queued to the frame point) and logs what the handle says once the action ran; returns its theme
-- cue as the stage music (stage.music takes a cue id).
local function describe(cue)
    if cue == nil then return "nil" end
    return string.format("%s %s %s", cue.id, cue.kind, cue.source)
end

opga.log.info(string.format("loaded: opga.sound %s, chime %s, theme %s, tours %s", tostring(opga.api.has("opga.sound")),
    describe(opga.sound.cue("chime")), describe(opga.sound.cue("sound-script:theme")),
    describe(opga.sound.cue("tours"))))

local TITLE = { type = 3, sub = 5, arg = 0 }  -- the title scene (vault entities/menu-framework)
local titleAt = nil
local frames = 0
local handle = nil
local reported = false

opga.hook.event("scene.change", function(ctx)
    local to = ctx.to
    if titleAt == nil and to.type == TITLE.type and to.sub == TITLE.sub and to.arg == TITLE.arg then
        titleAt = frames
    end
end)

opga.hook.event("frame", function(ctx)
    frames = ctx.number
    if titleAt ~= nil and handle == nil and frames >= titleAt + 180 then
        local cue = opga.sound.cue("chime")
        handle = opga.sound.play("chime")
        opga.log.info(string.format("play chime (stream 0x%X) at frame %d: %s", cue.stream or 0, frames, tostring(handle)))
    elseif handle ~= nil and not reported and handle.state ~= "queued" then
        reported = true
        opga.log.info(string.format("chime: %s%s", tostring(handle), handle.why and (" (" .. handle.why .. ")") or ""))
    end
end)

opga.hook.filter("stage.music", function(ctx, track)
    local theme = opga.sound.cue("theme")
    opga.log.info(string.format("stage.music: type %d stage %d track 0x%X -> theme (0x%X)", ctx.type, ctx.stage, track,
        theme.stream or 0))
    return "theme"
end)
