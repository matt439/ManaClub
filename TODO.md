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

## Milestone 3 — MVP: Playable Club RPG Loop, v1.1 Rules, Art/Audio & Mobile Web (done)

Detailed plan: [docs/mvp-plan.md](docs/mvp-plan.md).

- [x] Persistent saves via `JsonWriter` + `user_save_directory()` + `WEB_IDBFS_SAVES` (v1 baseline)
- [x] M3.1: MTG v1.1 rules & AI (`when_enters` / `when_dies` triggers, `+1/+1` counters, APNAP stack ordering, soak tests)
- [x] M3.2: Booster economy, collection & 4-slot deckbuilder model, badge/Leader/Champion gating, additive pack schema, and v1 → v2 save migration
- [x] M3.3: Dynamic `AssetManifest` pack loader (PNG art + optional Ogg BGM, device-loss safe) and procedural retro SFX memory bank with Web Audio first-tap unlock
- [x] M3.4: Core RPG screens (`Title`, `StarterPicker`, upgraded `ClubHall`, `Shop`, `BoosterOpen`, `DeckBuilder` with retro letter picker, `Settings`, `Victory`, upgraded `CardGallery`)
- [x] M3.5: Duel v1.1 support & UX polish (counter badges, card art, portraits, trigger stack/targeting, Graveyard viewer, Action/Trigger log, `?` rules sheet, lightweight animations, audio)
- [x] M3.6: Expanded `demo` pack (~40 cards C/U/R, 3 starters, 3 boosters, 3 clubs + Champion Club, 10 NPCs) + reproducible 256-color PNG & chiptune Ogg asset pipeline
- [x] M3.7: Mobile web polish (`shell.html`, `stage_content.cmake`, `wasm-release` bundle, full preset test matrix) and real-phone LAN Wi-Fi QA (iOS Safari + Android Chrome)
- [x] M3.8: Portrait 4-slot battlefield cap (`max_creature_slots`), same-name token stacking (`create_tokens` + dedicated demo token pixel art), and overlapping hand fan (zero scroll arrows)

## Milestone 4 — Post-MVP: Walkable Pixel Overworld & MTG Expansion Ladder

- [x] Walkable `2x` pixel Club rooms on top half, dialogue / virtual D-pad controls on bottom half, tap-to-walk pathing
- [x] Scripted tutorial duel rail & optional singles/crafting card shop
- [x] v1.2: Artifacts & Equipment (with collapsible non-creature backline)
- [x] v1.3: Enchantments / Auras, Exile, Counterspells
- [x] v1.4: Multi-color & non-basic lands, franchise-agnostic keyword/counter hooks
- [ ] Optional HLSL LCD / foil post-processing shader
- [x] Live public web hosting / deployment setup (`https://manaclub.matt439.workers.dev`)
