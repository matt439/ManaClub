# ManaClub — Roadmap

## Milestone 0 — Scaffold (done)

- [x] Sibling-repo layout (`ManaClub` + private packs repo via `CMakeUserPresets.json`)
- [x] Labrador submodule pinned with `run_app.h`, `labrador_add_game`, `truetype_font`
- [x] Zero-dependency `ManaClubRules` and `ManaClubWorld` static libraries
- [x] Strict JSON `ManaClubPackLoader` with `reject_unknown_keys` and pack validation
- [x] Built-in original `demo` pack
- [x] Portrait `288x512` title / card-preview shell + `--smoke-test`
- [x] WebAssembly portrait shell (`game/web/shell.html`) and `labrador_bundle_web`

## Milestone 1 — Minimal Authentic MTG Rules (`rules/`)

- [ ] Cast spells & creatures (mana payment, stack push/resolve, priority pass)
- [ ] LIFO stack with instants and smart auto-pass queries
- [ ] Full turn phase advancement (Untap -> Draw -> Main 1 -> Combat -> Main 2 -> End)
- [ ] Combat: declare attackers, declare blockers, First Strike & regular damage, Deathtouch, Vigilance, Flying, Haste
- [ ] Resolve v1 spell effects (`deal_damage`, `destroy_creature`, `tap_creature`, `buff_until_eot`, `draw_cards`, `gain_life`)
- [ ] State-based actions: lethal damage, empty library draw, 0 life
- [ ] Baseline deterministic AI opponent + headless AI-vs-AI `ctest` soak test

## Milestone 2 — Portrait Duel Vertical Slice (`game/`)

- [ ] `288x512` vertical duel board (grouped basic lands, compact creature tiles, collapsible backline)
- [ ] Tap/hold Card Inspector overlay with pixel card frame + inline mana symbols
- [ ] Auto-tap mana preview with manual land-tap override
- [ ] One-thumb anchored `PASS` / `RESOLVE` button + `CTRL` (Full Control) toggle
- [ ] Stack chain popup showing exact LIFO resolution order
- [ ] Attack/block pixel arrows across the center phase bar

## Milestone 3 — Club Overworld & Progression

- [ ] `2x` zoomed pixel Club rooms on top half, dialogue / D-pad controls on bottom half
- [ ] Tap-to-walk pathing + virtual D-pad / keyboard / gamepad support
- [ ] NPC dialogue trees, duel rewards, badge tracking
- [ ] Booster pack opening screen with rarity reveals
- [ ] Deckbuilder with scissor-clipped scrolling + copyable retro letter picker
- [ ] Persistent saves via `JsonWriter` + `user_save_directory()` + `WEB_IDBFS_SAVES`

## Milestone 4 — MTG Expansion Ladder & Mobile Web Polish

- [ ] v1.1: Triggered abilities (ETB / Dies) + `+1/+1` counters
- [ ] v1.2: Artifacts & Equipment
- [ ] v1.3: Enchantments / Auras, Exile, Counterspells
- [ ] v1.4: Multi-color & non-basic lands, franchise-agnostic keyword/counter hooks
- [ ] 256-color sprite sheet art pipeline + optional HLSL LCD/foil post shader
- [ ] Real-phone browser testing (iOS Safari + Android Chrome over local Wi-Fi)
