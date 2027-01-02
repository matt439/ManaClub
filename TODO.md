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
- [x] Expanded `demo` pack: 100 original cards (all 10 dual lands, 4 tokens, every v2.0 mechanic), 6 clubs / 16 NPCs, 5 boosters, 22 legal 40-card decks, `<=256`-color PNG sheets, and `boss_bgm.ogg`
- [x] Custom cross-backend HLSL `handheld_lcd.hlsl` shader + `PostFxController` (`Off` / `Handheld LCD` / `Retro CRT`) with pointer un-warping, rare foil shimmer, `Reduce Motion` toggle, and 9 new procedural SFX
- [x] Interactive Central Hub overworld + `REMATCH ★` toggle on beaten Leaders/Champion
- [x] Duel VFX (`DuelVfxState`), extracted `duel_layout`, Scry picker modal, Forced Discard prompt, and human `ACT` activated-ability UI
- [x] `TournamentState`, `ProfileState`, DeckBuilder `STATS` modal & `AUTO-LANDS`, Settings Display & Motion panel
- [x] `ManaClubGameTests`, 22-demo-deck AI soak test, and `.github/workflows/ci.yml`

## Milestone 6 — MTG v2.5 Rules, Limited Gauntlet, Lethal Puzzles, Pack Tooling & Mobile-Web Resilience (done)

Detailed plan: [docs/milestone-6-plan.md](docs/milestone-6-plan.md).

- [x] M6.1: MTG v2.5 rules engine & AI (`when_deals_combat_damage`, `at_upkeep`, `at_end_step`, `when_cast_noncreature`, `when_gains_life`, `when_any_creature_dies`; `double_strike`, `ward_cost`, `prowess`, `cant_attack`/`cant_block`, `fight`, `opponent_sacrifices`, `drain_life`, `fetch_basic_land`, combat outcome preview, and `create_puzzle_match`)
- [x] M6.2: Additive v1 pack schema (`puzzles.json`, v2.5 card fields), `world/limited.*`, `world/deck_code.*` (`MC1:...`), Save schema v4, pack discovery, and `ManaClubBalanceTool` CLI
- [x] M6.3: Expanded `demo` pack (124 cards, refreshed decks, 12 verified Lethal Duel Puzzles)
- [x] M6.4: Isolated mid-duel & mid-run autosave/resume (`resume_<pack_id>.json`), Duel v2.5 UX, `AI Speed`, and chiptune jingles
- [x] M6.5: `LimitedState`, `PuzzleState`, 7-station Hub Overworld, In-App Pack Switcher, Title Resume banner, and updated `ProfileState`
- [x] M6.6: Save Backup & Deck Share Code transfer (`platform_transfer.*`) and PWA offline packaging
- [x] M6.7: Full verification matrix, docs & CI updates

## Milestone 7 — MTG v3.0 Rules, Achievements & Bounties, Custom Skirmish & Duel Modifiers (done)

Detailed plan: [docs/milestone-7-plan.md](docs/milestone-7-plan.md).

- [x] M7.1: MTG v3.0 rules engine & AI (Modal "Choose One", Cycling, Flashback, Sagas, X-cost spells, Additional Costs, `DuelModifier` hooks)
- [x] M7.2: Additive v1 pack schema, `world/achievements.*` (18 medals), `world/bounties.*`, `world/modifiers.*`, and Save schema v5
- [x] M7.3: Expanded `demo` pack (144 cards, `station_bounties` & `station_skirmish` sprites, 18 verified puzzles, 0-outlier check)
- [x] M7.4: Resume snapshot v2, Duel v3.0 UX, and telemetry hooks
- [x] M7.5: `BountyBoardState`, `SkirmishState`, `ProfileState` Achievements tab, `TournamentState` Modifier Cup toggle, and 9-station Hub Overworld
- [x] M7.6: Optional club `modifier` wiring, Save v5 backup/import check, `DeckBuilderState` modifier legality chips, and PWA repack
- [x] M7.7: Audits, verification matrix, docs & CI updates

## Milestone 8 — Game Feel, Audio Atmosphere, Accessibility, Input Parity & Platform Polish (done)

Detailed plan: [docs/milestone-8-plan.md](docs/milestone-8-plan.md).

- [x] M8.1: Save schema v6, additive audio hooks (`cup_bgm`, `puzzle_bgm`, `victory_bgm`), unified `game/ui_input.*`, and `PointerTracker` drag arbitration
- [x] M8.2: 3 new original chiptune Ogg tracks in `demo` and 6 new procedural SFX
- [x] M8.3: Tactile duel drag gestures, `CardFlight`/`ClashRing` VFX, and `0.15s` retro fades
- [x] M8.4: Colorblind geometric mana pips, Keyboard/Gamepad parity across 17 screens, and `ScriptedGamepadSource` tests
- [x] M8.5: Windows `manaclub.ico`, `x64-release` install bundle, and `tools/web_e2e_smoke.mjs`
- [x] M8.6: Audits, full verification matrix, docs updates, and CI `master` branch fix

## Milestone 9 — P0 Hardening, Architecture Refactor & Tooling (done)

- [x] Wave 1 — Rules decomposition & P0 correctness (`rules/internal/`, combat preview parity, `BattlefieldSnapshot`, demand-aware `ManaPool::pay()`, multi-target Ward pricing)
- [x] Wave 2 — World security, economy, Save v7, Resume v2 & `ManaClubPackValidator` (`is_valid_slug()`, `lint_pack()`, `SinglesPricing`, pity timers, claimable bounties + 3/6/10 streaks, `.bak` recovery, `discover_staged_packs()` quarantine)
- [x] Wave 3 — Lifecycle, rendering & input parity (`PackAssets` cleanup, `reset_bgm_state()`, UTF-8 `truncate_text()`, right-click/wheel, dog-ear tapped tiles, stick hysteresis)
- [x] Wave 4 — `SessionModel` extraction & session hardening
- [x] Wave 5 — `DuelState` refactor, `DuelLayoutRects`, const `duel_hud.*`, unified `duel_target_flow.*`, hotkeys & `SURE?` safeguards
- [x] Wave 6 — Incremental staging (`.stage.stamp`), `stamp_sw.cmake`, atomic `sw.js`, Cloudflare `_headers`, strict `deploy_web.ps1` gates, Safari Audio/IDBFS resilience, and `--full-e2e`
- [x] Wave 7 — `docs/pack-schema.md` fixes, `docs/pack-quickstart.md`, CI cleanup, and `tools/audit_public_repo.py`
- [x] Wave 8 — Final audit polish (merged as `b311f23`)

## Milestone 10 — P1 Depth, Accessibility, Tooling & Web/Desktop Polish (done)

- [x] Wave 1 — Rules v3.5+ mechanics, per-phase stop masks & `AutoPassMode`, safe pre-commit undo, typed `MatchCommand` replay + `noexcept check_match_invariants()`, `CastBlockReason` / bipartite-matching `compute_mana_shortfall()`, extended `CombatOutcomePreview`, AI strategy upgrades & resumable budgeted `AiThinkJob` / `step_ai_budgeted()` (`ManaClubRulesTests` 65/65, 397,276 assertions)
- [x] Wave 2 — World v3.5+/v8 models, declarative C++20 `game/json_codec.h`, Save schema v8 (`v1–v7 -> v8`), split `resume_io*.cpp` schema v3 (additive `v2 -> v3`, pending combat selections), optional `achievements.json`/`bounties.json`/`quests.json`/`rivals.json`, multi-root pack discovery & persisted `active_pack.json`
- [x] Wave 3 — Audio fanfare ducking, split & focus mute, equal-power crossfades, `request_music()`, flat sorted `PackAssets` caches, `card_back`/`card_frames` sheets, 102-glyph `ui_mono.ttf` (KaTeX_Typewriter) font manifests across `content/fonts/*.json` (`[32,126]`, `160`, `168`, `176`, `184`, `305`, `‘’`) + `normalize_ui_punctuation()` ASCII fallback, `wrap_utf8_text()`, 17 colorblind keyword micro-glyphs & silhouettes, plain-English reminders & scrollable inspector, `high_contrast`/`large_text`/`ScalingMode`, `CardVisualHooks`, `DeferredUiText`, `DesktopPrefs` (`prefs.json`, `--packs-dir`), and desktop `F5` hot-reload / `F11`/`Alt+Enter` fullscreen
- [x] Wave 4 — Dedicated `PackSelectState` (18 screens total), `TitleState` resume context & `auto_resume_on_launch`, categorized scrollable `SettingsState` (AUDIO/DISPLAY/ACCESS/DATA, 9 toggles + preview strip), `StarterPickerState` decklist/curve/`CASUAL ASSIST`, and `ProfileState` 3rd `STYLE` loadout tab
- [x] Wave 5 — Shop Crafting Shards/salvage/deals/`COSMETICS` tab, `BoosterOpenState` card back/foil shimmer/shard refunds, 12-slot `DeckBuilderState` with 15-card sideboards/`MC2:`/`AUTO-BUILD`/`RESET STARTER`/upgrade reasons/UTF-8 rename, `LimitedState` `PHANTOM`/`KEEPER`/cubes/`MC2:` export, `PuzzleState` `PAR`/best actions, `ClubOverworldState` Fast-Travel Map/props/rivals/per-club room themes & BGM, and `BountyBoardState` `BOUNTIES | MISSIONS` tabs
- [x] Wave 6 — Consolidated `DuelModalHost` (`duel_modals.*`), `PagedListModal`, Board-Peek headers, focus-spread/two-tier hand fan, `DuelViewCache`, budgeted AI, 6-pip `PhaseStopMask`, `AUTO->HOLD->YIELD`, cast diagnostics/shortfall pill, lethal projection & live link arrows, manual GY/support targeting, interactive `OPP SUP:N` & `EXILE`/`GY` toggles, multi-blocker reorder, safe `UNDO`, progressive `CLUE k/N`, 24-step puzzle `UNDO`, `COACH HINT`, and paginated 4-tab `'?'` reference (`KWD`/`TURN`/`CTRL`/`MODE`)
- [x] Wave 7 — `ManaClubBalanceTool` card telemetry/multithreading/enriched JSON/baseline diff/HTML report/CI gates, modular `tools/demo_assets/` (paletted mode `'P'` PNGs + legacy shims), and expanded `demo` pack (**175 cards, 25 decks, 6 clubs / 16 NPCs, 7 boosters, 26 verified puzzles**)
- [x] Wave 8 — Externalized strict-CSP `shell.css`/`shell.js`, inline SVG portrait boot splash (`role="progressbar"`, "Offline Ready" badge), `#mc-rotate-overlay`, `visualViewport`/iOS guards, lazy non-hub BGM split warmed by `sw.js`, Release `-Oz`/`-sLZ4=1`, Linux `.desktop` & macOS `Info.plist` install rules, and shared Windows + POSIX `platform_transfer.cpp` (SDL3 clipboard + symlink-safe atomic backups)
- [x] Wave 9A-1 — Added `.github/workflows/release.yml` (tagged `v*.*.*` Windows/Linux/macOS + Web Release archives, `SHA256SUMS.txt`, GitHub Release publishing) and adversarial fuzz tests (`tests/adversarial_fuzz_tests.cpp`)
- [x] Wave 9A-2 — Sync all 7 core docs (`docs/pack-schema.md`, `docs/pack-quickstart.md`, `docs/architecture.md`, `docs/deployment.md` with real-device mobile QA checklist, `README.md`, `TODO.md`, `AGENTS.md`)
- [x] Follow-up (Wave 1–5): M10 follow-ups completed — rules/AI/invariant parity (landfall unification, `compute_open_mana()`, `effective_equip_cost()`/`effective_cycling_cost()`, Ward clamping, bounded 1-ply instant lookahead, extended `check_match_invariants()`), world economy & codecs (`purchased_shop_deals`, manual salvage, `CosmeticDef::target_card_id`, Keeper payouts `+80/+120/+200`, cube epoch dedup, `casual_assist` AI step-down & `15` consolation Coins, `DesktopPrefs` `json_codec` + `.bak`, non-ASCII pack quarantine, expanded fuzzing), UI polish (Shop deals/salvage, Skirmish Pre-Duel Sideboard Swap, foil/avatar/colorblind/batched rendering, `duel_modals` `rules_help` consolidation, 8-pip phase timeline & `compute_open_mana()` HUD, `SURE?` debounce, `DuelViewCacheStamp`), demo showcase expansion (**180 cards [176 collectible, 4 tokens], 25 decks, 6 clubs / 16 NPCs, 9 boosters, 29 puzzles [9 easy, 10 medium, 10 hard], 5 quests, 5 bounties, 5 achievements, 1 rival arc [3 stages], 11 cosmetics, 120-card `dusk_showcase_cube`**), and docs sync
- [x] Follow-up: resolved `NpcRole::rival` `-Wswitch` handling in `world/tournament.cpp:71` (re-verify full `wasm-release` link + `node tools/web_e2e_smoke.mjs --full-e2e` after Wave 5 integration)
- [x] Follow-up: include `shell.css` and `shell.js` in `cmake/stamp_sw.cmake` and `scripts/deploy_web.ps1` `sw.js` hash inputs

## Milestone 11A — v4.0 Rules Depth, Modes, Living Hub, Polish & Accessibility (done)

- [x] Wave 1 — `MatchState` partition (`MatchRulesConfig`, `MatchStats`, mutually exclusive `std::optional<PendingChoice>` variant with typed accessors) & v4.0 rules (`rules/`): centralized replacement/damage/zone-transition pipelines, protection masks (`card_color_flags()`), `-1/-1`/shield/stun/charge/keyword counters, `when_cast_self`/`when_cast_creature`/`when_leaves_battlefield` (prowess via `enqueue_triggers`), combinable `ModifierFlags` + asymmetric `MatchRuleOverrides`/`EmblemDef`, `SandboxConfig`/`create_sandbox_match()` (incl. Goldfish Seat 1 AI), extended `PuzzleSpec`/`create_puzzle_match(spec, catalog)`, and AI/invariant updates
- [x] Wave 2 — `world/` v4.0 APIs + **Save schema v9** (`v1–v8 -> v9`, 10 new fields) + `game/json_codec.h` v4.0 helpers + `game/pack_loader.cpp` additive parsing + **Resume schema v4** (`v2/v3 -> v4` with `cup_modifiers`, `prevent_combat_damage`, v4.0 counters/`replacements`, `MatchRulesConfig`, `TournamentBracket` v4 fields)
- [x] Wave 3 — `DuelVfxState` v4.0 signatures, `CardFrameDescriptor`/`CardFrameStyle` card frame grammar & reactive two-band tilt-aware `draw_foil_shimmer()`, portrait v4.0 counter/protection badges, Web ARIA live narration bridge (`#mc-aria-polite`/`#mc-aria-assertive`, `ManaClubBridge.announce()`, `announce_aria()`, `GameSession::announce_accessibility()`) & `#mc-modal` focus trap, `overworld_map` Living Hub (`ClubProp`, secret challengers, Hub visitors), and `tutorial_script` 6-Lesson Interactive Academy presets
- [x] Wave 4 — `TournamentState` (8-entrant Knockout, 4-round Swiss League with OMW%, UTC-seeded Daily/Weekly Cups, 2x4 `ModifierFlags` grid, Opponent Scouting Modal), `SkirmishState` Playtest Lab (`SOLO`/`SPECTATE`, `SandboxConfig` drawer, Goldfish AI), `DeckBuilderState` tabbed `STATS | GOLDFISH` modal (100-hand Monte Carlo + T1–T3 curve sim + 2x2 `ModifierFlags` chips), `BoosterOpenState`/`CardGalleryState` tilt-reactive foil tracking, `TitleState` 6-Lesson Academy picker, `PuzzleState` `SURVIVE`/`LETHAL` badges & goal lines, and Master League / NG+ / rotating Title Defense / Secret Challengers / 8 `ClubPropKind` props / Hub visitors Scout Mina & Trader Vex across `VictoryState`, `ClubOverworldState`, and `ClubHallState`
- [x] Wave 5 — `DuelState` `seat_is_ai_[2]` Spectator API (`PLAY/PAUSE`, `STEP`, `1x/2x/4x`, `PEEK/HIDE HANDS`, no-farm guards, `RETRY SEED`/`NEW SEED`/`SKIRMISH`), `PuzzleGoal::survive` enforcement/banners, `N MODS`/`N EMB` badges + emblem pips + `'?' MODE` rows, exhaustive v4.0 counter/protection/foil/`DuelVfxState` integration, throttled ARIA announcements, and Demo Pack v4.0 showcase (**192 cards [188 collectible, 4 tokens], 37 decks, 6 clubs / 18 NPCs [16 regular + 2 secret], 13 `ClubProp` props, 1 Champion `EmblemDef`, 9 boosters, 32 puzzles [10 easy, 11 medium, 11 hard; 29 lethal, 3 survive], 2 new portraits**)
- [x] Wave 6 — Sync all 7 core docs (`docs/pack-schema.md`, `docs/pack-quickstart.md`, `docs/architecture.md`, `docs/deployment.md`, `README.md`, `TODO.md`, `AGENTS.md`)

## Milestone 11B — P2 Tracks D+E: Tooling, Onboarding, ZIP Import, Build Hygiene & Golden Tests (done)

All 6 ManaClub-native P2 Tracks D+E items and upstream Labrador P2 item `(4,0)`
are complete (19/19 P2 items across Milestones 11A+11B):

- [x] Wave 1 — `ManaClubBalanceTool` `--mode limited` (Draft/Sealed pods), `--modifiers` matrix, and `--mode puzzles` automated solver CI gate (exit code `2` on unsolved puzzles)
- [x] Wave 1 — Optional declarative `tutorial.json` schema (`seed`, `tutor_npc`, `player`, `opponent`, closed `hints` predicates `<= 46` chars, validation & soft-lint rules, `content/packs/demo/tutorial.json` with 12 hints)
- [x] Wave 1 — `game/diagnostics_log.*` (immortal placement-new ring buffer, `manaclub.log`/`.1` rotation, `labrador::set_diagnostic_callback` & `on_error` hook, `SettingsState` `EXPORT DIAGNOSTICS`)
- [x] Wave 2 — Sandboxed Web (IDBFS drag-and-drop `#mc-drop-overlay` / `#mc-zip-input` via `ManaClubBridge`) and Desktop (`PackSelectState` `IMPORT ZIP` + `imports/` fallback) `.zip` pack import (`game/zip_import.*`)
- [x] Wave 3 — Build hygiene & layer include-wall enforcement (`cmake/check_layer_includes.cmake` / `manaclub_check_layer_includes` / `ManaClubLayerIncludeWall`, layered `MANACLUB_ENABLE_PCH`, `MANACLUB_USE_CCACHE`, `MANACLUB_ENABLE_CLANG_TIDY`, `.clang-format` / `.clang-tidy`, deterministic `SOURCE_DATE_EPOCH` & prefix maps / `/Brepro`)
- [x] Wave 3 — D3D11/WebGL2 golden regression harness (`game/golden_capture.*`, `--golden-check`/`--golden-update`/`--golden-dir`/`--golden-report`, `ManaClubGoldenTests`, 7 frames in `tests/golden/manifest.json`, and `web_e2e_smoke.mjs --golden`)
- [x] Wave 4 — Sync all 7 core docs (`docs/pack-schema.md`, `docs/pack-quickstart.md`, `docs/architecture.md`, `docs/deployment.md`, `README.md`, `TODO.md`, `AGENTS.md`)
- [x] Upstream Labrador P2 item `(4,0)` — bumped `external/labrador` submodule to `8ec05a67` (crash-durable OS-flushed `write_json_file()` with `FlushFileBuffers`/`F_FULLFSYNC`/`fsync` and write-through rename, plus `-Wshadow` / `-Wshadow=local` parity in `labrador_strict_warnings`) and removed ManaClub's redundant `-Wshadow` workaround in `CMakeLists.txt`

## Project Review Baseline (Post-M11B)

60-agent review across ~248k LOC (19/19 P2 items complete; 46 subsystems audited,
mean maturity **7.13/10**: 9× `8/10`, 34× `7/10`, 3× `6/10`, zero `< 6`):

- **WASM Release cliff:** `ManaClub.wasm` is `958.4 KiB` (`981,431 B`) Brotli-11
  against the hard `1,024 KiB` gate in `scripts/deploy_web.ps1` (**`65.6 KiB` /
  `6.4%` headroom left**).
- **Physical mobile QA gap:** `0/8` real-device iOS Safari + Android Chrome
  checks completed in [docs/deployment.md](docs/deployment.md).
- **Three `6/10` hotspots:** `game/states/duel_state.cpp` (`15,503 LOC`,
  executable-only / 0 direct CTest tests), `game/states/deck_builder_state.cpp`
  (`6,102 LOC`, executable-only), and `content/packs/demo/{cards,decks}.json`
  (color-pie/cost bugs, 7 unused cards, missing archetypes, quest-cosmetic overlap).

## Milestone 12 — Stabilization, Real-Device QA, Refactoring & Demo Pack 2.0 (in progress — only physical mobile QA remains)

### M12.1 — Gate #0 Physical Mobile QA, WASM Budget & Web Shell Hardening

- [ ] Execute the 8-point real-device iOS Safari + Android Chrome QA checklist in [docs/deployment.md](docs/deployment.md)
- [x] Audit `ManaClub.wasm` symbol sizes (`bloaty`/`twiggy`) and reclaim `>= 150 KiB` Brotli-11 headroom (reclaimed to `~871 KiB` Brotli-11, `~153 KiB` under `1,024 KiB`)
- [x] Fix `game/web/shell.js` IDBFS durability (`installIdbfsSyncFailureObserver` post-populate ordering, `flushIdbfsDefensively` early resolve when `FS.syncFSRequests > 0`, post-ZIP `.incoming_` flush)
- [x] Align JS ZIP validation in `game/web/shell_zip.js` with `game/zip_import.cpp` (strict lowercase extensions, `200:1` compression-ratio cap) and stream/lazy-load import to avoid the 24+32 MiB WebKit heap peak
- [x] Add `webglcontextlost`/`webglcontextrestored` recovery UI and SW update-failure toast in `game/web/shell_overlays.js` / `shell_sw.js`
- [x] Stamp `OPTIONAL_AUDIO_URLS` in `game/web/sw.js` from `MANACLUB_LAZY_BGM_FILES` via `cmake/stamp_sw.cmake`, and add icon caching + `Referrer-Policy` + `Permissions-Policy` to `game/web/_headers`
- [x] Split `game/web/shell.js` into focused `script-src 'self'` flat ES modules (`shell_app.js`, `shell_audio.js`, `shell_bridge.js`, `shell_dom.js`, `shell_idbfs.js`, `shell_overlays.js`, `shell_sw.js`, `shell_zip.js`)

### M12.2 — Demo Pack 2.0 & High-Impact Player UX / Economy Fixes

- [x] Fix silent quest-cosmetic duplication in `world/campaign.cpp` (refund Coins/shards when a quest awards an already-owned cosmetic) and separate Shop vs `quest_only` cosmetics in `content/packs/demo/{pack,quests}.json` (`back_briar_weave`, `mat_aether_chart`)
- [x] Repair `content/packs/demo/{cards,decks}.json` balance & coverage (192 cards [188 collectible, 4 tokens], 46 decks covering mono-color & guild archetypes, maindecked `demo_warded_mantle`, zero unused collectible cards)
- [x] Upgrade `content/packs/demo/{clubs,rivals}.json` to showcase existing engine features: unique signature decks for rival Talia's 3 stages, bespoke club room grids, per-club/NPC BGM overrides, `master_deck_id` overrides, `18/18` NPC `dialogue_variants`, and `ai_profile`/`ai_tells` (8 NPCs + 3 rival stages)
- [x] Add a 30-second "Play First Duel" launch option from `StarterPickerState`, replace cramped Hub mode pills in `ClubOverworldState` with a thumb-friendly Modes drawer, and add `NEXT PUZZLE` / `NEXT LESSON` chaining on `DuelState` completion modals
- [x] Unify `TitleState::resume_saved_session()` post-duel routing with `ClubOverworldState`/`TournamentState` (retiring `legacy_4` special-casing)
- [x] Sync doc drift (`12` hints in `content/packs/demo/tutorial.json` across `README.md`, `AGENTS.md`, and `docs/deployment.md`)

### M12.3 — Rules, Codec, Mega-State Decomposition & CI Hardening

- [x] `rules/` foundation: collapse dual `effect`/`effects` and `produces`/`produces_colors` fields and remove dangling `ResolvedEffectList::multi_view` in `rules/card.h`; replace `std::map<std::string, CardDef>` in `rules/catalog.h` with contiguous indexed storage + `CardDefId`; convert linear `parse_*` chains in `rules/card.cpp` to `constexpr` tables
- [x] Split UI/undo state out of `PlayerState` (`rules/match.h`), unify 3-way combat damage math (`match_combat_sba.cpp` vs `ai_combat.cpp`) and mana shortfall/open-mana solvers
- [x] Introduce redacted `rules::PlayerMatchView` and structured `rules::MatchEvent` stream; fix AI hidden-state fingerprinting & `max_sims_per_tick` bypasses (`rules/ai_decision.cpp`) and `world/tournament.cpp` hardcoded `rookie` sim tier
- [x] `game/` codec & persistence: extract `game/hardened_fs.*` out of `game/pack_loader.cpp`; move internal `resume_io` decls out of `game/json_codec.h` into `game/resume_io_internal.h`; add compile-time `static_assert` type checks in `codec::Field`
- [x] Split `game/pack_loader.cpp` into `pack_loader_{cards,world,campaign}.cpp` and emit aggregated multi-error `world::PackDiagnostic` records instead of intra-file fail-fast throws
- [x] Unify Save migration (`game/save_io.cpp` vs `world/campaign.cpp::sanitize_save()`) and add `schema_version` to `DesktopPrefs`
- [x] `DuelState` decomposition: reuse `game/duel_hud.cpp` mana collection, move modal sidecars into `DuelModalHost`, replace English `action_log` scraping with `DuelFeedbackObserver` over `rules::MatchEvent`, and collapse modal/nav dispatch into a descriptor table
- [x] Extract `DuelViewModelBuilder`, unified `CardSearchIndex`/`FilterSheet` (`game/card_filter_sheet.*`), `rules/compact_sort.h`, and testable `ManaClubStates` static library out of the executable target into CTest-linkable libraries
- [x] CI, QA & pruning: shard single-TU test suites (`tests/*.cpp`), split 6 seeded libFuzzer targets (`fuzz_{deck_code,match_replay,pack_loader,resume_io,save_io,zip_import}.cpp`), expand goldens to 15 native / 3 WebGL2 frames, enforce `manaclub_format_check` & `.clang-tidy` CI checks, calibrate balance gates, harden `tools/audit_public_repo.py`, and remove obsolete Python asset shim scripts

### M12.4 — Immediate High-Delight Wins

- [x] Add pack-authored numeric `AiProfile` (competence × personality × archetype mulligans × honest `AiTellKind` tells), wired into `ClubHallState`, `ClubOverworldState`, `DuelState`, and `resume_io` with rate-limited (`>= 6s`) tell pill beside `opp_portrait_rect` and polite ARIA narration
- [x] Wire `MatchEvent`-driven duel kinesthetics: integer-snapped hitstop (`<= 0.065s`), `CardSlam`, anchor-aware VFX (`last_played_hand_anchor_` & `DuelLandBadge::rect`), Bayer ordered-dither `ScreenTransition`, PolyBLEP/PolyBLAMP pitch-escalating `AudioManager` SFX (`SfxId::counter_shatter`), and cooldown-gated Web haptics / gamepad rumble
- [x] Upgrade `ManaClubPackValidator` with `--init` starter scaffold, `--watch` live check, and Damerau-Levenshtein `PackDiagnostic::suggestion` ("did you mean ...?")

## Milestone 13 — Signature Gameplay, Replay & Creator Breakthroughs (done)

All 6 Milestone 13 items are complete (Demo Pack 3.0 `"3.0.0"`, Save v10,
Resume v5, sidecar `ReplayEnvelope v1` & `SpireRunState v1`, 20 portrait
screens). Only the 8-point physical iOS Safari + Android Chrome QA checklist
from M12.1 remains open.

- [x] Portrait-native MTG v5 mechanics (strictly declarative JSON): graveyard & alt-cost primitives (Delve, Escape, Convoke, Kicker), Loyalty Allies (`CardType::ally`, `default_max_ally_slots = 2`, `AttackerTarget`) reusing `EmblemDef` ultimates, and single-ID Multi-Face cards (`MultiFaceKind::{adventure, transform_dfc, modal_dfc}`, `CardFaceDef`, `EffectKind::transform_permanent`, `PlayerState::adventure_exile`)
- [x] Fair Determinized AI & Zero-LLM Coach: `PlayerMatchView`-scoped frame-budgeted Top-K Beam + Shallow Determinized ISMCTS (`rules/ai_ismcts.*`), signal-reading/lane-cutting 4-seat Limited Draft bots (`DraftSeatMemory` in `world/limited.*` & Resume v5), and anchored **Match Replay Scrubber + Post-Duel Blunder Coach + "What-If?" Skirmish branch** (`rules/coach.*`, `game/replay_io.*`, `ReplayState`) over sidecar `ReplayEnvelope v1` files (`<save_dir>/replays/<pack_id>/`, rolling 10 cap, `<= 512 KiB`)
- [x] Living Hub & Emblem-powered Roguelite (**Relic Spire**): declarative Clubhouse Beat Sheets (`beats.json`, `world/narrative.*`), branching quests (`prerequisite_quest_id`, `exclusive_group_id`, `requires_story_flag`, `choices`), and repeatable multi-floor roguelite runs (`spire.json`, `world/spire.*`, `SpireState`) composing 12 `EmblemDef` relics + 9 encounters with standalone atomic run saves (`spire_run_<pack_id>.json` + `.bak`, `<= 256 KiB`)
- [x] Zero-backend **Browser Pack Studio** on an isolated `/studio/` route powered by `ManaClubStudioCore.wasm` (`tools/studio_core.{h,cpp}`, `game/web/studio/*`, strict CSP, Web Worker, `ManaClubStudioCoreTests`, excluded from player PWA Brotli budgets)
- [x] **Dynamic Unicode/CJK Glyph Atlas** (`game/glyph_atlas.*`, zero Labrador edits, up to 2048 glyphs) + pack localization tables (`locales/*.json`, `world/localization.*`: `en`, `es` in demo; optional CJK `font_file` fallback supported) + `UiThemeContext`/`ScopedUiThemeContext`
- [x] Manifest-driven **Adaptive Multi-Layer BGM** (`BgmTrack::spire`, `AdaptiveStemPair`, phase-locked `duel_tension_stem.ogg` & `duel_low_life_stem.ogg`) and single-pass 256-color palette-LUT mood themes (`game/shaders/handheld_lcd.hlsl`, `MoodParams`, `palette.moods`: `dusk_warm`, `crimson_tension`, `astral_spire`, `pocket_green`)

## Milestone 14+ — Async Social, Competitive Ceiling & Multi-Store Scale (planned)

- [ ] Cloudflare Workers + D1 + SQLite Durable Objects social ladder powered by headless **`ManaClubVerifier.wasm`** (`connect-src 'self'`): portable Replay URLs & Puzzle Optimal-Par leaderboards -> WASM-verified Global Daily/Weekly Cup leaderboards, Async Ghost-Deck Dojo, and Shared 4-Seat Draft Pods -> server-authoritative **Live 1v1 PvP** via Hibernatable WebSockets (`MatchRoomDO`)
- [ ] Competitive ceiling: 1v1 Portrait Singleton Command-Zone League (60-card singleton, Partner, TLV `MC3:` share codes), triggered Ward, full LKI, Bo3 sideboarding, and Ascended Master League circuit
- [ ] Zero-knowledge client-encrypted cross-device save sync (opaque encrypted blobs over pluggable transports, offline-first)
- [ ] Multi-store & community distribution: itch.io mirror, Android TWA, iOS Capacitor packaging, **Steam / Steam Deck** (gamepad-first focus graph, Steam Cloud, quarantined Workshop packs behind `MANACLUB_ENABLE_STEAM=OFF`), decentralized signed BYO-index Pack Registry, and additive tablet/landscape companion panes framing the `288x512..288x640` portrait core

## Architectural Guardrails & Explicit Deferrals

- Freeze net-new mechanics, modes, and PvP netcode until physical mobile QA (M12.1), WASM Brotli headroom recovery, and M12.3 refactors land.
- Keep JSON 100% declarative (no scripting VM, no English rules-text parser, no browser LLM).
- Keep `rules/` and `world/` engine-free; never patch `external/labrador` locally; never commit private packs or franchise IP to tracked files.
- Keep replay and roguelite run histories in bounded sidecar files (never inside `save_<pack_id>.json` or `resume_<pack_id>.json`).
- Defer 4-player FFA indefinitely on the `288x512` portrait canvas.
