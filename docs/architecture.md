# ManaClub — Architecture

## 1. Layered design

```mermaid
flowchart TD
    engine["LabradorEngine + LabradorMath<br/>(external/labrador)"]
    rules["ManaClubRules<br/>(rules/ + rules/internal/ — zero engine deps)"]
    world["ManaClubWorld<br/>(world/ — zero engine deps)"]
    loader["ManaClubPackLoader<br/>(json_codec, pack_loader, save_io v8, resume_io v3)"]
    validator["ManaClubPackValidator CLI<br/>(tools/pack_validator.cpp)"]
    balance["ManaClubBalanceTool CLI<br/>(tools/balance_sim.cpp)"]
    core["ManaClubCore<br/>(SessionModel, desktop_prefs, audio, assets, theme, ui_input,<br/>card_renderer, overworld, vfx, transition, duel_layout/hud/modals/target_flow)"]
    app["ManaClub executable<br/>(game/ — 288x512..288x640 portrait UI + platform_transfer + post_fx)"]
    packs["Content packs<br/>(content/packs/demo + multi-root external dirs)"]

    world --> rules
    loader --> world
    loader --> engine
    validator --> loader
    validator --> world
    validator --> rules
    balance --> loader
    balance --> world
    balance --> rules
    core --> loader
    core --> world
    core --> rules
    core --> engine
    app --> core
    app --> loader
    app --> world
    app --> rules
    app --> engine
    packs -. runtime JSON/PNG/Ogg .-> loader
```

- **`ManaClubRules`** holds pure, deterministic, value-typed MTG rules state
  across focused units (`mana`, `card`, `catalog`, `match_setup`,
  `match_queries`, `match_mana`, `match_targeting`, `match_effects`,
  `match_stack`, `match_combat_sba`, `match_commands`, `ai_eval`, `ai_combat`,
  `ai_targeting`, `ai_decision`) with private headers under `rules/internal/`.
  Includes v3.5+ mechanics, `PhaseStopMask` / `AutoPassMode` (`smart_auto`,
  `hold_priority_once`, `pass_to_end`), hidden-info-safe pre-commit undo
  (`tap_land`, pure `mana_ability`, trigger-free `play_land`), typed
  `MatchCommand` stream (`apply_command()`, `replay_commands()`, `noexcept
  check_match_invariants()`), `CastBlockReason` / `diagnose_cast_block()`,
  exact bipartite-matching `compute_mana_shortfall()`,
  `compute_open_mana()` (`OpenManaProducer` / `OpenManaSummary` covering pool
  mana, untapped lands, and non-land pure mana producers),
  `effective_equip_cost()` / `effective_cycling_cost()`, bounded 1-ply
  instant/flash lookahead, extended `CombatOutcomePreview`, and resumable
  budgeted `AiThinkJob` / `step_ai_budgeted()` with reusable `sim_scratch` and
  cached `BoardPosture`. Zero engine dependencies.
- **`ManaClubWorld`** holds pack data structures, deck/sideboard rules (`12`
  custom deck slots, `15`-card sideboards), crafting shards & duplicate salvage,
  deterministic rotating shop deals, cosmetics & foil upgrades, Keeper/Cube
  Limited (`limited_cubes`), progressive puzzle hints & `par_actions`,
  recurring rival arcs, club-linked quests, closed-enum `PredicateMetric`
  (39 metrics), pack-authored achievements/bounties (claimable slots + 3/6/10
  streak milestones), starter deck metadata, room layout/BFS validation, `MC1:`
  and `MC2:` deck share codes, `lint_pack()`, and `validate_pack()`. Links only
  `ManaClubRules`.
- **`ManaClubPackLoader`** (`game/json_codec.h`, `pack_loader.*`, `save_io.*`,
  `resume_io.cpp`, `resume_io_match.cpp`, `resume_io_context.cpp`) — uses a
  declarative C++20 `Field<Struct, MemberPtr, MinVersion>` codec with bounded
  JSON (`<= 4 MiB` packs / `<= 1 MiB` saves and resumes, depth `<= 32`,
  `reject_unknown_keys`), ASCII slug validation, path containment + symlink
  rejection, multi-root `discover_staged_packs()` with UTF-8-safe non-ASCII
  path handling and quarantine, persisted `active_pack.json`, **Save schema v8**
  (`v1–v7 -> v8` migration, optional `purchased_shop_deals` rejected in v7, +
  `.bak` recovery), and **Resume schema v3** (`v2 -> v3` additive migration,
  breaking `v1` safely discarded, uncommitted `pending_attackers` /
  `pending_blocks`). Loads optional `boosters.json`, `puzzles.json`,
  `achievements.json`, `bounties.json`, `quests.json`, and `rivals.json` (plus
  `cosmetics[].target_card_id`).
- **`ManaClubPackValidator`** (`tools/pack_validator.cpp`) — standalone CLI
  (`--pack`, `--all-in`, `--strict`, `--json`) enforcing schema, slugs,
  `lint_pack()`, `art/*.json`, `lodepng` `<=256`-color PNG decoding, and
  `audio/*.ogg` presence.
- **`ManaClubBalanceTool`** (`tools/balance_sim.cpp`) — deterministic,
  lock-free multithreaded (`--threads N`) AI-vs-AI round-robin simulator with
  card-level telemetry (WRWD/WRWP/IWD/play rate/mulligan/cycle/flashback),
  enriched JSON export (`--out`), strict baseline diffing (`--baseline`),
  self-contained HTML reports (`--html`), and CI gate flags returning exit code
  `2` on violation.
- **`ManaClubCore`** packages headless-testable game helpers:
  - `session_model` (`SessionModel`) — multi-root pack discovery/refresh/reload,
    optional persisted `active_pack.json`, active pack/save/resume loading,
    warning capture, `UiInput` polling, RNG seeding.
  - `desktop_prefs` (`DesktopPrefs`) — `json_codec.h` `DesktopPrefsSchema`
    `prefs.json` persistence with verified `.bak` backup/recovery
    (`client_width`, `client_height`, `fullscreen`, `vsync`, `scaling_mode`),
    window size presets, and `--smoke-test` / `--packs-dir` startup arg parsing.
  - `audio_manager` (`AudioManager`) — 6 global + per-club/NPC/rival BGM
    overrides, 30 procedural retro SFX, fanfare ducking envelope, split
    `sfx_muted`/`music_muted`, transient `set_focus_muted(bool)`, and
    equal-power sin/cos crossfades with fade-in from `BgmTrack::none`.
  - `pack_assets` (`PackAssets`) — sorted flat `CachedFrame` and `MusicHandle`
    caches, slug validation, optional `card_back` / `card_frames` sheets,
    per-club/NPC/rival BGM lookups, and tracked resource release.
  - `ui_theme` / `card_renderer` — extended Unicode BMP font ranges
    (`[32,126]`, `[160,255]`, `[256,383]`) across all 9 `content/fonts/*.json`
    manifests, UTF-8 helpers (`wrap_utf8_text()`, `trim_utf8()`,
    `pop_utf8_code_point()`, `upper_utf8_code_point()`), `draw_button()` auto-fit
    ladder, 17 colorblind-safe 9×9px keyword micro-glyphs, rarity silhouettes
    (`C`/`U`/`R`), `TileHighlight` corner/edge markers, `format_card_reminders()`,
    scrollable Card Inspector, `high_contrast`, `large_text`, `ScalingMode`
    (`integer_pixel` vs `aspect_fit`), `CardVisualHooks`, texture-grouped
    batched tile draw passes with foil shimmer/`FOIL` badge support,
    `colour_from_hex_or()`, `draw_avatar_badge()`, and `DeferredUiText` batching.
  - `duel_layout`, `duel_hud`, `duel_modals` (`DuelModalHost` variant stack,
    shared `PagedListModal`, consolidated `rules_help`, safe vertical centering,
    Board-Peek headers),
    `duel_target_flow` (manual GY/support targeting, modal/X-cost/additional
    cost, Ward, mixed-token disambiguation), `duel_vfx`, `screen_transition`,
    `overworld_map`, `tutorial_script`, `ui_input`.
- **`ManaClub`** is the thin Labrador application shell (18 portrait states,
  `PostFxController` + `handheld_lcd.hlsl` fed float `effective_scale`,
  cross-platform Windows + POSIX `platform_transfer.*` with SDL3 clipboard &
  symlink-safe atomic backups, desktop `F5` transactional pack reload,
  `F11`/`Alt+Enter` fullscreen toggle, and WebGL2 PWA shell).

## 2. Content staging & multi-root packs

Both native and WebAssembly builds read `${CMAKE_BINARY_DIR}/staged_content`,
generated incrementally by `cmake/stage_content.cmake` with `.stage.stamp`.
On Emscripten, `game/CMakeLists.txt` additionally slims non-hub mode BGMs
(`duel_bgm.ogg`, `boss_bgm.ogg`, `cup_bgm.ogg`, `puzzle_bgm.ogg`,
`victory_bgm.ogg`) out of `ManaClub.data` into `${CMAKE_BINARY_DIR}/staged_web_preload`
and emits them as flat `EXTRA_FILES` warmed asynchronously by `sw.js`.
`MANACLUB_BUNDLE_ONLY_ACTIVE` defaults to `ON` on Emscripten and is enforced
`ON` for Emscripten Release builds.

At runtime, `discover_staged_packs()` merges:
1. `<content_root>/packs/*` (`bundled`)
2. `<executable_directory>/packs/*` (`executable`)
3. `<user_save_directory("ManaClub")>/packs/*` (`user`)
4. `MANACLUB_PACKS_DIR` env var (`env`)
5. `--packs-dir` CLI flag / `MANACLUB_EXTRA_PACKS_DIR` (`extra`)

Use gitignored `CMakeUserPresets.json` (never tracked `CMakePresets.json`) for
local private packs.

## 3. Portrait-first virtual canvas (`288x512`–`288x640`)

Logical canvas is **`288x512`** baseline (exact 9:16), expanding adaptively up
to **`288x640`** on tall mobile screens with `TextureFilter::point`,
`ScalingMode::integer_pixel` (default) or `ScalingMode::aspect_fit`, and
scale-matched HiDPI TrueType fonts (`1x`–`4x`). Desktop opens at `576x1024`
(min `288x512`, `1x`/`2x`/`3x` presets).

### Club / meta screens (18 states total)

- **`TitleState` & `PackSelectState`:** `TitleState` opens `PackSelectState`
  even with 1 pack, displays duel/cup/limited context on `resume_btn`, honors
  `save.auto_resume_on_launch` once per launch, and renders `draw_status_banner()`.
  `PackSelectState` shows palette swatches, pack metadata, completion stats,
  source badges, rescan, and user-pack deletion with confirm guard.
- **`StarterPickerState`:** compact 0–6+ mana curve histogram, archetype &
  difficulty pills, strategy summary, paginated `FULL DECK` modal (12 rows/page,
  inspectable without closing), toggleable `CASUAL ASSIST` before start, and
  scrollable UTF-8 card inspector with reminders.
- **`ClubOverworldState` & `ClubHallState`:** 9-station central Hub Lobby,
  portrait node Fast-Travel Map overlay (`CLUB MAP` / bottom door / Back) with
  badge locks, `DuelModifier` tags, `RIVAL!` indicators, and NPC counters,
  `0.15s` `ScreenTransition` warps, bidirectional club sync, room props &
  `floor_tile_key`/`table_tile_key` overrides, live Hub station status pips,
  contextual `dialogue_variants` greetings, recurring `RivalStageDef` encounters,
  `casual_assist` AI tier step-down (`world::effective_npc_ai_tier()`) and
  campaign defeat consolation Coins (`15`), player avatar chips, per-club room
  palettes/BGM, and mouse-wheel paging.
- **`ShopState` & `BoosterOpenState`:** `PACKS`, `SINGLES`, and `COSMETICS`
  tabs; Crafting Shards readout, manual per-card `SALVAGE`/`SLVG`, `CRAFT`,
  `MISSING` filter, deterministic rotating discounted deals (`SOLD`/`SOLD OUT`
  via `purchased_shop_deals`, Coin reroll + multi-page support), cosmetic
  buy/equip/unequip previews, and targeted `foil_upgrade` entries
  (`target_card_id`). `BoosterOpenState` renders equipped card backs, foil
  shimmer/`FOIL` badges, and shard refund readouts.
- **`DeckBuilderState` & `SkirmishState`:** 12 custom deck slots (paged),
  15-card sideboard editing (joint maindeck+sideboard ownership/copy caps),
  `MC2:` export and `MC1:`/`MC2:` import, constructed `AUTO-BUILD` and `RESET
  STARTER` with confirm guards, on-color `UPGRADE` suggestions/swap reasons,
  deck health diagnostics + `PAUPER`/`SINGLETON` legends in `STATS`, and UTF-8
  codepoint-safe deck renaming. `SkirmishState` includes a portrait **Pre-Duel
  Sideboard Swap** modal (`SIDE` / `alt_x`) for custom decks with a non-empty
  sideboard, allowing temporary 1-for-1 swaps (`SWAP 1-1`, `RESET`, `DONE`) with
  live legality re-validation without mutating `save.custom_decks`.
- **`LimitedState`:** `PHANTOM`/`KEEPER` toggle, `limited_cubes` selector,
  Keeper pool grants/fees, dynamic round payout copy (`+80/+120/+200` and 2
  prize boosters for Keeper vs `+50/+80/+130` and 1 prize booster for Phantom),
  mid-draft Keeper abandon warning, and `MC2:` / Constructed slot export from
  Deck Builder and Gauntlet views (including finished runs).
- **`PuzzleState`:** Easy/Medium/Hard groups, `PAR` & best-action badges, header
  PAR progress counter, progressive `CLUE k/N` hints, and 24-step puzzle `UNDO`.
- **`BountyBoardState`:** `BOUNTIES | MISSIONS` tabs (3 active rotating bounty
  slots with claimable rewards + 3/6/10 streak meter, plus pack-authored
  `QuestDef` side-missions with live progress and reward previews).
- **`ProfileState`:** 3 tabs — `STATS`, `MEDALS` (built-in 18 + pack
  achievements), and `STYLE` (`MATS`, `BACKS`, `AVATAR`, `FOILS` loadout with
  live preview panel and foil shimmer inspection).
- **`SettingsState`:** categorized, clipped, scrollable UI (`AUDIO`, `DISPLAY`,
  `ACCESS`, `DATA`) with draggable SFX/Music sliders, split mute toggles (legacy
  combined-mute safe), desktop display/window controls, all 9 accessibility and
  gameplay toggles (`COLORBLIND`, `HIGH CONTRAST`, `LARGE TEXT`, `TAP-ONLY`,
  `LEFT-HANDED`, `REDUCE MOTION`, `RUMBLE`, `CASUAL ASSIST`, `AUTO-RESUME`) with
  live preview strip, pack refresh/reload/select controls, and save backup
  export/import.
- Plus `CardGalleryState`, `TournamentState` (Modifier Cup + resume),
  `VictoryState`, and `DuelState`.

### Duel mode (`DuelState`)

- **Overlays & caching:** consolidated into `DuelModalHost` (`duel_modals.*`,
  including `rules_help`) with `PagedListModal`, safe vertical centering,
  Board-Peek headers, dirty-flagged `DuelViewCache` (O(1) stamp bailout), and
  frame-budgeted `AiThinkJob` / `step_ai_budgeted()` thinking.
- **Priority & speed:** interactive 8-pip `PhaseStopMask` timeline (`UP`/`M1`/
  `AT`/`BK`/`FS`/`DM`/`M2`/`EN`), `AUTO -> HOLD -> YIELD` (`AutoPassMode`) on
  `ctrl_btn` / `Key::c`, tightened `AiSpeed::fast` delays (`0.06s` step), and
  combat resume checkpointing (`pending_attackers` / `pending_blocks`).
- **Clarity & targeting:** `diagnose_cast_block()` / `compute_mana_shortfall()`
  diagnostics and shortfall pill, `compute_open_mana()` non-land mana producer
  totals/badges & non-double-counted `u/t` total chip, manual land tap
  (`CursorZone::lands` + Land Picker), stacked identical non-creature artifact
  tokens, colorblind shapes for >3 mana pills, priority, Ward, and `2X`,
  lethal-on-board life delta projection (`FACE N`), live stack/attachment arrows,
  manual GY/support targeting, interactive `OPP SUP:N` and `EXILE`/`GY` toggles,
  attacker multi-blocker reorder taps (`#1`, `#2`, `ORDER`), safe pre-commit
  `UNDO` (`can_undo_safely()` / `undo_last_action()`), `0.18s` `SURE?` confirm
  debounce, `COACH HINT` (`casual_assist`), 24-step puzzle `UNDO`, progressive
  `CLUE k/N`, focus-spread (6–10) & two-tier (11+) hand fan, equipped
  `playmat`/`card_back`/`avatar` visuals, and paginated 4-tab `'?'` reference
  (`KWD`/`TURN`/`CTRL`/`MODE`).

## 4. MTG expansion ladder

- **v1.0–v1.4:** Basic & multi-color lands, creatures, instants, sorceries,
  artifacts/Equipment, enchantments/Auras, Exile, Counterspells, ETB/Dies/attack
  triggers, `+1/+1` counters, `flying`, `haste`, `first_strike`, `vigilance`,
  `deathtouch`, `trample`, `lifelink`, `reach`.
- **v2.0:** Activated abilities, `static_buffs` anthems/lords, multi-effect
  spells, 10 effect primitives (`scry`, `mill`, `reanimate_creature`,
  `bounce_creature`, `destroy_support`, wipes, `add_mana`, etc.), `menace`,
  `hexproof`, `indestructible`, `defender`, `flash`, `AiDifficulty`.
- **v2.5:** 6 triggers (`when_deals_combat_damage`, `at_upkeep`, `at_end_step`,
  `when_cast_noncreature`, `when_gains_life`, `when_any_creature_dies`),
  `double_strike`, `prowess`, `cant_attack`, `cant_block`, `ward_cost`, `fight`,
  `opponent_sacrifices`, `drain_life`, `fetch_basic_land`, combat previews,
  `create_puzzle_match()`.
- **v3.0:** Modal "Choose One", Cycling, Flashback, Sagas, X-cost spells,
  Additional Costs (`sacrifice_creature`/`discard_card`), `DuelModifier`.
- **v3.5+:** 4 triggers (`when_land_enters`, `when_other_creature_enters`,
  `when_blocks`, `when_becomes_blocked`), `triggers[].effects`,
  `attacking_creature`/`blocking_creature` targets, `create_token_copy` +
  `enters_tapped`/`haste`/`sacrifice_at_end_step`, `buff_until_eot`
  `grants_keywords`, non-creature tokens (`artifact`/non-aura `enchantment`),
  `grants_ward_cost` & `static_buffs[].ward_delta`, `cost_modifiers` (flat or
  scaling), and `static_rules` (`enters_tapped_scope`,
  `prevent_opponent_lifegain`).

## 5. Persistence, transfer, packaging & web shell

- **Save schema v8 (`world::CampaignSave`, `game/save_io.*`):** migrates
  `v1–v7 -> v8` cleanly with `.bak` recovery. Adds `crafting_shards`,
  `shop_rotation_seed`, `duels_since_shop_refresh`, optional
  `purchased_shop_deals` (`"<kind>:<item_id>"` keys, omitted cleanly in legacy
  v8 saves and rejected in v7, cleared on rotation/reroll),
  `completed_quest_ids`, `quest_progress`, `unlocked_cosmetic_ids`,
  `foil_card_ids`, `equipped_playmat_id`, `equipped_card_back_id`,
  `equipped_avatar_id`, `rival_stage_progress`, `puzzle_best_actions`,
  `sfx_muted`, `music_muted`, `high_contrast`, `large_text`, `tap_only_mode`,
  `left_handed_hud`, `casual_assist` (steps down campaign NPC AI tier one rank
  and grants `15` consolation Coins on campaign NPC/rival defeats, plus Coach
  Hint in duels), and `auto_resume_on_launch` (plus 12-slot `CustomDeck` with
  15-card `sideboard`).
- **Resume schema v3 (`game/resume_io*.cpp`, `resume_<pack_id>.json`):**
  additive `v2 -> v3` migration (breaking `v1` discarded safely) persisting
  uncommitted `pending_attackers` / `pending_blocks` plus Wave 1A/1B/2A match,
  limited, and tournament fields.
- **Desktop preferences (`game/desktop_prefs.*`, `prefs.json`):** `json_codec.h`
  `DesktopPrefsSchema` with verified `.bak` backup/recovery storing
  `client_width`, `client_height`, `fullscreen`, `vsync`, and `scaling_mode` in
  `<user_save_directory("ManaClub")>/prefs.json`.
- **Cross-platform transfer (`game/platform_transfer.*`):** shared Windows +
  POSIX `std::filesystem` atomic backup export/import (symlink-safe, `1 MiB`
  save / `64 KiB` clipboard caps, reserved-name and DEL checks) + SDL3 clipboard
  guarded for headless safety + Web DOM/file/modal bridge (`maxlength="8192"`).
- **Strict-CSP PWA shell (`game/web/shell.{html,css,js}`, `sw.js`, `_headers`):**
  zero inline scripts/styles/handlers, inline SVG portrait boot splash with
  `role="progressbar"` and "Offline Ready" badge, session-dismissible mobile
  landscape `#mc-rotate-overlay`, `visualViewport` modal height clamping, iOS
  edge-swipe/gesture guards, `visibilitychange`/`pagehide`/`freeze` audio pause
  and IDBFS flush, atomic precaching, and asynchronous lazy-BGM warming.
- **Demo asset pipeline (`tools/demo_assets/`):** modular Python package
  (`palette`, `canvas`, `sheets`, `audio`, `card_art_v1..v4`, `validate`)
  exporting 8-bit paletted mode `'P'` PNGs with `tRNS` transparency; legacy
  scripts in `tools/` delegate as thin compatibility shims.
