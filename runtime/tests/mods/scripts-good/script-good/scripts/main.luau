-- script-good (docs/mod-system-phase3.md step 4): loads with two modules and checks the sandbox it runs in.
local util = require("util")
local helper = require("./lib/helper")
assert(require("util") == util, "a module runs once and is cached")
assert(helper.double(21) == 42)

-- The libraries a mod has.
assert(type(string.format) == "function" and type(table.insert) == "function" and type(math.floor) == "function")
assert(type(bit32.band) == "function" and type(utf8.char) == "function" and type(coroutine.wrap) == "function")
assert(type(os.clock) == "function" and type(debug.traceback) == "function")
-- And the ones it has not.
assert(io == nil and os.execute == nil and os.getenv == nil and debug.getinfo == nil)
assert(loadstring == nil and getfenv == nil and setfenv == nil)

local co = coroutine.wrap(function(a)
    local b = coroutine.yield(a + 1)
    return b * 2
end)
assert(co(1) == 2 and co(5) == 10)

print("script-good loaded: " .. util.greet("Luffy") .. ", " .. helper.double(21))
