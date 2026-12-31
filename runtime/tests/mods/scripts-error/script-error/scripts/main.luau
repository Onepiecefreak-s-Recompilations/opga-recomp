-- script-error: the entry chunk raises an error while it loads (line 3, called from line 5).
local function explode(t)
    return t.field.missing
end
explode({})
