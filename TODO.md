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

## Milestone 4 — Post-MVP: Walkable Pixel Overworld & MTG Expansion Ladder (done)

- [x] Walkable `2x` pixel Club rooms on top half, dialogue / virtual D-pad controls on bottom half, tap-to-walk pathing
- [x] Scripted tutorial duel rail & optional singles/crafting card shop
- [x] v1.2: Artifacts & Equipment (with collapsible non-creature backline)
- [x] v1.3: Enchantments / Auras, Exile, Counterspells
- [x] v1.4: Multi-color & non-basic lands, franchise-agnostic keyword/counter hooks
- [x] Optional HLSL LCD / foil post-processing shader
- [x] Live public web hosting / deployment setup (`https://manaclub.matt439.workers.dev`)

## Milestone 5 — MTG v2.0 Rules, Knockout Cup, Hub Overworld, Shaders & 100-Card Demo Expansion (done)

- [x] MTG v2.0 rules engine (`rules/`): activated abilities, static anthems/tribal lords, board wipes & bounce, graveyard (`reanimate_creature`, `return_from_graveyard`), `scry` (with deferred post-scry effects), `mill`, `discard_opponent`, `destroy_support`, `add_mana`, 5 new keywords (`menace`, `hexproof`, `indestructible`, `defender`, `flash`), multi-effect `effects`
- [x] `AiDifficulty` (`rookie`/`veteran`/`master`) with board evaluation and 1-ply lookahead simulation + 120-seed fuzz soak
- [x] Additive v2.0 pack schema (`rematch_deck_id`, `ai_tier`, `rematch_greeting`, `audio.boss_bgm`, `art_sheets.overworld`), save schema v3 with `v1 -> v3` & `v2 -> v3` migration
- [x] `world/tournament.*` 4-round Knockout Cup model, `compute_deck_stats`, and idempotent `auto_fill_lands`
- [x] Expanded `demo` pack: 100 original cards (all 10 dual lands, 4 tokens, every v2.0 mechanic), 6 clubs / 16 NPCs, 5 boosters, 22 legal 40-card decks, `<=256`-color PNG sheets (`card_art.png`, `portraits.png`, `badges.png`, `overworld.png`), and `boss_bgm.ogg`
- [x] Custom cross-backend HLSL `handheld_lcd.hlsl` shader + `PostFxController` (`Off` / `Handheld LCD` / `Retro CRT`) with pointer un-warping, rare foil shimmer, `Reduce Motion` toggle, and 9 new procedural SFX
- [x] Interactive Central Hub overworld (Shop, Deck PC, Cup Desk, Trophy Plinth, Club Map) + `REMATCH ★` toggle on beaten Leaders/Champion
- [x] Duel VFX (`DuelVfxState`), extracted `duel_layout`, Scry picker modal, Forced Discard prompt, and human `ACT` activated-ability UI
- [x] `TournamentState`, `ProfileState`, DeckBuilder `STATS` modal (Mana Curve + Color Pip breakdown) & `AUTO-LANDS`, Settings Display & Motion panel
- [x] `ManaClubGameTests`, 22-demo-deck AI soak test, and `.github/workflows/ci.yml`

## Milestone 6 — MTG v2.5 Rules, Limited Gauntlet, Lethal Puzzles, Pack Tooling & Mobile-Web Resilience (done)

Detailed plan: [docs/milestone-6-plan.md](docs/milestone-6-plan.md).

- [x] M6.1: MTG v2.5 rules engine & AI (`when_deals_combat_damage`, `at_upkeep`, `at_end_step`, `when_cast_noncreature`, `when_gains_life`, `when_any_creature_dies`; `double_strike`, `ward_cost`, `prowess`, `cant_attack`/`cant_block`, `fight`, `opponent_sacrifices`, `drain_life`, `fetch_basic_land`, combat outcome preview, and `create_puzzle_match`)
- [x] M6.2: Additive v1 pack schema (`puzzles.json`, v2.5 card fields), `world/limited.*` (Sealed + 4-seat Booster Draft Gauntlet), `world/deck_code.*` (`MC1:...` share codes), Save schema v4 (`v1/v2/v3 -> v4` migration), pack discovery, and `ManaClubBalanceTool` CLI
- [x] M6.3: Expanded `demo` pack (124 cards total with 24 new v2.5 cards + `<=256`-color art, refreshed decks, updated Hub station sprites, and 12 crafted Lethal Duel Puzzles with automated solution tests)
- [x] M6.4: Isolated mid-duel & mid-run autosave/resume (`resume_<pack_id>.json`), Duel v2.5 UX (Ward preview, 2-step Fight, Edict sacrifice picker, Fetch land picker, combat trade badges, Puzzle HUD, `AI Speed`), and multi-note chiptune jingles
- [x] M6.5: `LimitedState` (Sealed & Booster Draft Gauntlet), `PuzzleState` (Easy/Medium/Hard), 7-station Hub Overworld, In-App Pack Switcher, Title Resume banner, and updated `ProfileState`
- [x] M6.6: Save Backup & Deck Share Code transfer (`platform_transfer.*` + Web DOM/file/clipboard bridge in `shell.html` + Desktop clipboard/backups) and PWA offline packaging (`manifest.webmanifest`, pixel icons, content-hashed `sw.js`)
- [x] M6.7: Full verification matrix (`ManaClubGameTests`, 12-puzzle solution suite, resume round-trip tests, `ManaClubBalanceTool` audit, `wasm-release` PWA bundle check, docs & CI updates)

## Milestone 7 — MTG v3.0 Rules, Achievements & Bounties, Custom Skirmish & Duel Modifiers (done)

Detailed plan: [docs/milestone-7-plan.md](docs/milestone-7-plan.md).

- [x] M7.1: MTG v3.0 rules engine & AI (Modal "Choose One", Cycling, Flashback, Sagas, X-cost spells, Additional Costs sacrifice/discard, `DuelModifier` engine hooks, and expanded soak tests)
- [x] M7.2: Additive v1 pack schema (v3.0 card fields, optional club `modifier`), `world/achievements.*` (18 medals), `world/bounties.*` (3-slot deterministic rotation + reroll), `world/modifiers.*`, and Save schema v5 (`v1/v2/v3/v4 -> v5` migration)
- [x] M7.3: Expanded `demo` pack (144 cards total with 20 new v3.0 cards + `<=256`-color art, `station_bounties` & `station_skirmish` sprites, refreshed decks, 6 new puzzles = 18 verified total, BalanceTool 0-outlier check)
- [x] M7.4: Resume snapshot v2 (v3.0 fields + safe v1 discard), Duel v3.0 UX (Modal picker, `CYCLE` button, `FB` graveyard pill, `-`/`+`/`MAX` X-stepper, Saga chapter pips, pre-stack Additional Cost picker, Modifier badge, telemetry hooks)
- [x] M7.5: `BountyBoardState`, `SkirmishState` (Playtester, zero base currency, advances Bounties/Achievements), `ProfileState` Achievements tab, `TournamentState` Modifier Cup toggle, and 9-station Hub Overworld
- [x] M7.6: Optional club `modifier` wiring, Save v5 backup/import check, `DeckBuilderState` modifier legality chips, and clean `wasm-release` PWA bundle repack
- [x] M7.7: Parallel quality audits, full verification matrix (`x64-debug-null`, `x64-debug`, `x64-debug-null-packs`, `ManaClubBalanceTool` 0 outliers, `wasm-release` PWA check), and docs/CI updates

## Milestone 8 — Game Feel, Audio Atmosphere, Accessibility, Input Parity & Platform Polish (done)

Detailed plan: [docs/milestone-8-plan.md](docs/milestone-8-plan.md).

- [x] M8.1: Save schema v6 (`colorblind_mode`, `rumble_enabled`, OS `prefers_reduced_motion()` default, `v1–v5 -> v6` migration), additive `pack.json` audio hooks (`cup_bgm`, `puzzle_bgm`, `victory_bgm`), unified `game/ui_input.*` (Keyboard + 4-slot Gamepads + rumble), and `PointerTracker` drag arbitration
- [x] M8.2: Audio atmosphere expansion (3 original chiptune Ogg tracks in `demo` — `cup_bgm.ogg`, `puzzle_bgm.ogg`, `victory_bgm.ogg` — clean BGM fallbacks, and 6 new procedural SFX wired across modes)
- [x] M8.3: Duel feel & tactile gestures (drag-to-cast/target from hand, drag-to-attack/block with live arrow & trade preview, `DuelVfxState` card-flight trails & combat clash impacts, and `0.15s` retro screen/door fades — all honoring `Reduce Motion`)
- [x] M8.4: Colorblind geometric mana pips & high-contrast outlines, Settings accessibility toggles, full Keyboard/Gamepad navigation + auto-hiding focus ring across all 17 screens (including Duel cursoring), and `ScriptedGamepadSource` tests
- [x] M8.5: Native multi-size pixel `game/icons/manaclub.ico` (`ICON_FILE`), verified `x64-release` desktop install bundle, and zero-dependency Node 22+ CDP Web E2E smoke test (`tools/web_e2e_smoke.mjs`)
- [x] M8.6: Parallel quality audits, full verification matrix (`x64-debug-null`, `x64-debug`, `x64-debug-null-packs`, `x64-release` install, `wasm-release` + `web_e2e_smoke.mjs`), docs updates, and CI `master` branch fix

## Milestone 9 — P0 Hardening, Architecture Refactor & Tooling (in progress)

- [x] Wave 1 — Rules decomposition & P0 correctness: split `rules/` into focused units with `rules/internal/` (`ai_internal.h`, `effect_helpers.h`, `match_internal.h`), fixed combat preview parity across first-strike/regular damage, added `CombatPreviewScratch` reuse & identical-blocker deduplication, replaced per-permanent loops with `BattlefieldSnapshot`, implemented demand-aware `ManaPool::pay()`, `compute_future_demand()`, utility land ordering, and multi-target Ward pricing in `max_affordable_x()`
- [x] Wave 2 — World security, economy, Save v7, Resume v2 & `ManaClubPackValidator`: added `world::is_valid_slug()`, `max_total_deck_cards`, `max_tokens_per_effect = 20`, `SinglesPricing` / `single_price` / `purchasable_single`, booster `allow_colorless` / `allow_dual_lands`, non-throwing `world::lint_pack()`, duplicate-biased booster pulls with uncommon/rare pity timers and `open_boosters_bulk()`, claimable bounties with 3/6/10 streak milestones and 3 new `BountyKind`s (13 total), demo `boosters.json` arbitrage rebalance (`8/20/40` duplicate refunds), Save schema v7 (`v1–v6 -> v7`) with bounded JSON & rolling `.bak` backup/recovery, ResumeIO v2 (`tournament` & `cup_modifier`) with deep validation & `.bak` recovery, `discover_staged_packs()` quarantine, and `ManaClubPackValidator` CLI
- [x] Wave 3 — Lifecycle, rendering & input parity: added `station_bounties` / `station_skirmish`, tracked resource release, and slug validation to `PackAssets`; added `AudioManager::reset_bgm_state()`; added scale-aware font selection, UTF-8 safe `truncate_text()`, `PointerSnapshot::right_pressed` / `wheel_delta`, dog-ear tapped tiles + `ACT` badge + clamped keywords/pips + split rules/flavor Card Inspector; uncollided `Key::enter`/`Key::tab` and added left-stick dominant-axis hysteresis + trigger tab switching
- [x] Wave 4 — `SessionModel` extraction & session hardening: extracted headless `game/session_model.*` into `ManaClubCore`, added `reset_bgm_state()` before pack-switch loading, `.bak`-aware `reset_save()` / `campaign_save_exists()`, and moved `sync_post_fx()` out of `poll_audio(dt)`
- [x] Wave 5 — `DuelState` refactor, HUD & targeting flow: added adaptive safe-area `DuelLayoutRects`, extracted const `game/duel_hud.*` helpers and unified `game/duel_target_flow.*` state machine, added Duel hotkeys (`1–9`, `H`/`L`/`G`, enhanced `I`, right-click cancel/inspect), two-tap `SURE?` safeguards, drag drop-zone pills, default-CANCEL menu confirm modal, simultaneous post-duel award banners, and preserved `tournament`/`cup_modifier` across resume
- [x] Wave 6 — Incremental staging, Web/PWA hardening & deep E2E: switched `cmake/stage_content.cmake` to content-checked copies + `.stage.stamp` (`CONTENT_DEPENDS` / `LINK_DEPENDS`), added `ManaClub.html` to `cmake/stamp_sw.cmake`, added atomic precache rollback & path-map fetch handling to `game/web/sw.js`, added Cloudflare `game/web/_headers` and strict `scripts/deploy_web.ps1` Release/clean/Brotli gates, hardened `game/web/shell.html` (`#mc-top-notices`, WebAudio recovery, non-standalone WebKit storage warning, `pagehide` IDBFS flush, `BroadcastChannel` SW reload, byte caps in `platform_transfer.*`), and added `tools/web_e2e_smoke.mjs --full-e2e`
- [x] Wave 7A-2 — Documentation & pack quickstart alignment: fixed `docs/pack-schema.md` mismatches (`activated_abilities[].label` required, `art_sheets.overworld` 41 frame keys, `starting_phase` enum, `static_buffs` scopes, additive v7/economy/slug fields), added `docs/pack-quickstart.md`, and synced `README.md`, `TODO.md`, `AGENTS.md`, `docs/architecture.md`, and `docs/deployment.md`
- [ ] Wave 7A-1 — Harden `.github/workflows/ci.yml` (remove stale `milestone-8` push trigger) and add reusable public-IP / `.gitmodules` / `<=256`-color PNG audit script (`tools/audit_public_repo.py`)
