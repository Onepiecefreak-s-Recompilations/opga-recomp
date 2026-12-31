-- A relative require from a sub-folder: ../util is scripts/util.luau.
local util = require("../util")
assert(util.greet("Zolo") == "Hello, Zolo")

return {
    double = function(n: number): number
        return n * 2
    end,
}
