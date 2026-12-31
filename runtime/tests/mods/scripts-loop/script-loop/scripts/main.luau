-- script-loop: the entry chunk never returns; the load limit (2 s) stops it. pcall cannot keep it going.
local n = 0
while true do
    pcall(function()
        while true do
            n += 1
        end
    end)
end
