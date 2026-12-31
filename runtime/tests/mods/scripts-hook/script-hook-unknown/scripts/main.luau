-- script-hook-unknown (docs/mod-system-phase3.md step 5): battle.damage is a C++ point (cheats-menu) but not bound for
-- scripts in step 5, so the subscription is the script's error.
opga.hook.filter("battle.damage", function(ctx, value) return value end)
