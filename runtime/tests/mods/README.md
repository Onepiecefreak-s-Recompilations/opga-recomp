# Mod fixtures

Fixtures for `tools/mods-check.mjs` (mod system phase 1 step 2, `docs/mod-system-phase1.md`). Each folder here is one
case and holds the mods of that case as a mods folder holds them (`<id>/mod.toml`, `<id>.opgamod`). The check copies
one or more cases into a temporary mods root, writes a temporary `Config.toml` (`[paths] mods_root`,
`[mods] enabled`) and runs the runtime with `--mods-check`.

| Case | Mods | Expected with all of them enabled |
| --- | --- | --- |
| `good` | `good-mod` | on |
| `dependent-pair` | `base-lib` 1.2.0, `addon-mod` (needs `base-lib ^1.1`) | both on, `base-lib` first |
| `bad-manifest` | `broken-mod` (an unclosed string) | error |
| `wrong-api` | `future-mod` (`api = "2"`) | error |
| `missing-dependency` | `needy-mod` (needs `absent-mod`) | off |
| `cycle` | `cycle-a`, `cycle-b` (each needs the other) | both off |
| `conflict` | `conflict-a` (conflicts with `conflict-b`), `conflict-b` | both off |
| `id-mismatch` | the folder `folder-name` with `id = "other-id"` | error |
| `archive` | `packed-mod.opgamod` (not a real zip) | error: archives are not supported yet |
