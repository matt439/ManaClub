# ManaClub — Roadmap

## Milestone 0 — Scaffold (done)

- [x] Sibling-repo layout (`ManaClub` + private packs repo via `CMakeUserPresets.json`)
- [x] Labrador submodule pinned with `run_app.h`, `labrador_add_game`, `truetype_font`
- [x] Zero-dependency `ManaClubRules` and `ManaClubWorld` static libraries
- [x] Strict JSON `ManaClubPackLoader` with `reject_unknown_keys` and pack validation
- [x] Built-in original `demo` pack
- [x] Portrait `288x512` title / card-preview shell + `--smoke-test`
- [x] WebAssembly portrait shell (`game/web/shell.html`) and `labrador_bundle_web`

## Milestone 1 — Minimal Authentic MTG Rules (`rules/`) (done)

- [x] Cast spells & creatures (mana payment, stack push/resolve, priority pass)
- [x] LIFO stack with instants and smart auto-pass queries
- [x] Full turn phase advancement (Mulligan -> Untap -> Draw -> Main 1 -> Combat -> Main 2 -> End -> Cleanup)
- [x] Combat: declare attackers, declare blockers (multi-block + auto-lethal order), First Strike priority window & regular damage, Deathtouch, Vigilance, Flying, Haste
- [x] Resolve v1 spell effects (`deal_damage`, `destroy_creature`, `tap_creature`, `buff_until_eot`, `draw_cards`, `gain_life`)
- [x] State-based actions: lethal damage, deathtouch, 0 toughness, empty library draw, 0 life
- [x] Baseline deterministic AI opponent + headless AI-vs-AI `ctest` soak test

## Milestone 2 — Portrait Duel Vertical Slice (`game/`) (done)

- [x] `288x512` vertical duel board (grouped basic lands, compact creature tiles)
- [x] Tap/hold Card Inspector overlay with pixel card frame + inline mana symbols
- [x] Auto-tap mana preview with manual land-tap override & undo
- [x] One-thumb anchored `PASS` / `RESOLVE` button + `CTRL` (Full Control) toggle
- [x] Stack chain popup showing exact LIFO resolution order
- [x] Attack/block pixel arrows across the center phase bar
- [x] Menu-driven Club Hall challenge loop, Card Gallery, and per-pack JSON save persistence

## Milestone 3 — Club Overworld & Progression

- [ ] `2x` zoomed pixel Club rooms on top half, dialogue / D-pad controls on bottom half
- [ ] Tap-to-walk pathing + virtual D-pad / keyboard / gamepad support
- [ ] NPC dialogue trees, booster pack opening screen with rarity reveals
- [ ] Deckbuilder with scissor-clipped scrolling + copyable retro letter picker
- [x] Persistent saves via `JsonWriter` + `user_save_directory()` + `WEB_IDBFS_SAVES`

## Milestone 4 — MTG Expansion Ladder & Mobile Web Polish

- [ ] v1.1: Triggered abilities (ETB / Dies) + `+1/+1` counters
- [ ] v1.2: Artifacts & Equipment
- [ ] v1.3: Enchantments / Auras, Exile, Counterspells
- [ ] v1.4: Multi-color & non-basic lands, franchise-agnostic keyword/counter hooks
- [ ] 256-color sprite sheet art pipeline + optional HLSL LCD/foil post shader
- [ ] Real-phone browser testing (iOS Safari + Android Chrome over local Wi-Fi)
