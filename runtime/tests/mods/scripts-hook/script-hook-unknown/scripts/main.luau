-- script-hook-unknown (docs/mod-system-phase3.md step 5): battle.hit_result is a C++ point (cheats-menu) but not bound for
-- scripts (battle.damage is bound since step 8; battle.hit_result is not), so the subscription is the script's error.
opga.hook.filter("battle.hit_result", function(ctx, value) return value end)
