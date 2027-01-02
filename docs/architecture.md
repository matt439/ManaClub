# ManaClub — Architecture

## 1. Layered design

```mermaid
flowchart TD
    engine["LabradorEngine + LabradorMath<br/>(external/labrador)"]
    rules["ManaClubRules<br/>(rules/ + rules/internal/ — zero engine deps;<br/>MTG v5, ai_ismcts, coach)"]
    world["ManaClubWorld<br/>(world/ — zero engine deps;<br/>limited, narrative, spire, localization)"]
    loader["ManaClubPackLoader<br/>(json_codec, hardened_fs, split pack_loader_*,<br/>save_io v10, resume_io v5, replay_io v1, spire_io v1)"]
    validator["ManaClubPackValidator CLI<br/>(tools/pack_validator.cpp — --init/--watch/suggestions)"]
    balance["ManaClubBalanceTool CLI<br/>(tools/balance_sim.cpp)"]
    studio["ManaClubStudioCore.wasm<br/>(tools/studio_core.* — isolated /studio/ Web Worker)"]
    core["ManaClubCore<br/>(SessionModel, desktop_prefs, diagnostics_log, zip_import, audio,<br/>glyph_atlas, card_filter_sheet, assets, theme/UiThemeContext, ui_input,<br/>card_renderer, overworld, vfx, duel_*)"]
    states["ManaClubStates<br/>(20 CTest-linkable portrait UI states incl. ReplayState & SpireState)"]
    app["ManaClub executable<br/>(game/ — 288x512..288x640 shell + platform_transfer +<br/>post_fx [Palette-LUT mood] + golden_capture)"]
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
    studio --> loader
    studio --> world
    studio --> rules
    core --> loader
    core --> world
    core --> rules
    core --> engine
    states --> core
    states --> loader
    states --> world
    states --> rules
    states --> engine
    app --> states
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
  `ai_targeting`, `ai_decision`, `ai_ismcts`, `coach`) with private headers
  under `rules/internal/`.
  Includes v4.0 and **v5.0** mechanics (Delve, Escape, Convoke, Kicker,
  Loyalty Allies via `CardType::ally`, `default_max_ally_slots = 2`,
  `LoyaltyAbilityDef` with optional `EmblemDef` ultimates, `AttackerTarget`,
  single-ID Multi-Face cards via `MultiFaceKind::{none, adventure,
  transform_dfc, modal_dfc}` + `CardFaceDef` + `EffectKind::transform_permanent`
  + `PlayerState::adventure_exile`, and `CommandKind::{cast_escape,
  cast_adventure_exile, activate_loyalty_ability}`), fair
  `PlayerMatchView`-scoped determinized Top-K beam ISMCTS
  (`rules/ai_ismcts.*`: `sample_determinization()`, `record_beam_candidate()`,
  `step_ismcts_beam()`), and zero-LLM post-duel blunder analysis
  (`rules/coach.*`: `BlunderMoment`, `analyze_match_blunders()` with
  `"MISSED LETHAL"`, `"COMBAT BLUNDER"`, `"BETTER PLAY"`, `"MANA EFFICIENCY"`
  categories). Also includes v4.0 centralized replacement/damage/zone-transition
  pipelines, protection color masks (`card_color_flags()`), `-1/-1`, shield,
  stun, charge, and keyword counters, `when_cast_self` / `when_cast_creature` /
  `when_leaves_battlefield` triggers, combinable `ModifierFlags`, asymmetric
  `MatchRuleOverrides` / `EmblemDef`, `SandboxConfig` / `create_sandbox_match()`
  with passive Goldfish Seat 1 AI mode, and extended `PuzzleSpec` /
  `create_puzzle_match(spec, catalog)`. `MatchState` is partitioned into
  `MatchRulesConfig config`, `MatchStats stats`, and a mutually exclusive
  `std::optional<PendingChoice>` (`std::variant<PendingScry, PendingDiscard,
  PendingSacrifice, PendingLandFetch, PendingTriggerTarget>` with typed
  accessors). Also provides `PhaseStopMask` / `AutoPassMode` (`smart_auto`,
  `hold_priority_once`, `pass_to_end`), hidden-info-safe pre-commit undo
  (`tap_land`, pure `mana_ability`, trigger-free `play_land`), typed
  `MatchCommand` stream (`apply_command()`, `replay_commands()`, `noexcept
  check_match_invariants()`), `CastBlockReason` / `diagnose_cast_block()`,
  exact bipartite-matching `compute_mana_shortfall()`,
  `compute_open_mana()` (`OpenManaProducer` / `OpenManaSummary` covering pool
  mana, untapped lands, and non-land pure mana producers),
  `effective_equip_cost()` / `effective_cycling_cost()`, bounded 1-ply
  instant/flash lookahead, extended `CombatOutcomePreview`, contiguous indexed
  catalog storage with `CardDefId`, structured `rules::MatchEvent` stream,
  redacted `rules::PlayerMatchView`, `rules/compact_sort.h`, pack-authored
  numeric `AiProfile` + honest `AiTellKind` tells (`holding_mana`,
  `all_in_attack`, `mulligan_aggro`, `mulligan_keep`, `low_life_defend`,
  `big_spell`), and resumable budgeted `AiThinkJob` / `step_ai_budgeted()` with
  reusable `sim_scratch` and cached `BoardPosture`. Zero engine dependencies.
- **`ManaClubWorld`** holds pack data structures, combinable `ModifierFlags`
  (8 flags including `peasant` [`peasant_max_uncommons = 5`] and `tribal`
  [`tribal_min_nonlands = 12` or `>= 50%` creatures], auto-conflict resolution
  via `toggle_modifier_flag()`), **Master League / New Game+**
  (`can_advance_master_league()`, `effective_npc_reward()`) & rotating
  Title Defense, Secret Challengers (`NpcUnlockCondition`), inspectable
  `ClubProp` (8 `ClubPropKind`s), deterministic Hub visitors (`HubVisitorDef`,
  `HubTraderOffer`), **6-Lesson Interactive Academy** (`all_lessons()`,
  `build_lesson_puzzle_spec()`), 8-entrant `TournamentFormat` (`legacy_4`,
  `knockout_8`, `swiss_4`, `daily_cup`, `weekly_cup`) with UTC seeds &
  `EntrantScoutReport`, deck/sideboard rules (`12` custom deck slots, `15`-card
  sideboards, sideboard-aware `validate_deck_for_modifiers()`), crafting shards
  & duplicate salvage (`can_salvage_card()`), deterministic rotating shop
  deals, cosmetics & foil upgrades, Keeper/Cube Limited (`limited_cubes`),
  progressive puzzle hints & `par_actions`, recurring rival arcs, club-linked
  quests, closed-enum `PredicateMetric` (39 metrics), pack-authored
  achievements/bounties (claimable slots, `BountyRollContext` eligibility
  filtering + 3/6/10 streak milestones), starter
  deck metadata, room layout/BFS validation, `MC1:` and `MC2:` deck share codes,
  `effective_npc_ai_profile()`, `AiTellLine`, `quest_only` cosmetics (with
  duplicate quest-cosmetic Coin/shard refunds), Damerau-Levenshtein
  `closest_match()` / `PackDiagnostic::suggestion`, `lint_pack()`,
  `validate_pack()`, signal-reading / lane-cutting 4-seat Draft bots
  (`DraftSeatMemory` in `world/limited.*`), Clubhouse Beat Sheets & branching
  quests (`world/narrative.*`: `BeatSheetDef`, `BeatConditionDef`,
  `BeatStepDef`, `BeatChoiceDef`, `QuestChoiceDef`), **Relic Spire** roguelite
  model (`world/spire.*`: `SpireNodeKind`, `SpireRelicDef`, `SpireEncounterDef`,
  `SpireNodeDef`, `SpireRunState`), and pack localization tables
  (`world/localization.*`: `LocaleManifestEntry`, `LocaleTable`,
  `localize_*()`, `collect_locale_strings()`). Links only `ManaClubRules`.
- **`ManaClubPackLoader`** (`game/json_codec.h`, `game/hardened_fs.*`, split
  `pack_loader.cpp` + `pack_loader_{cards,world,campaign}.cpp`, `save_io.*`,
  `resume_io.cpp`, `resume_io_match.cpp`, `resume_io_context.cpp`,
  `resume_io_internal.h`, `replay_io.*`, `spire_io.*`) — uses a declarative
  C++20 `Field<Struct, MemberPtr, MinVersion>` codec with compile-time type
  checks and v4.0/v5.0 helpers, bounded JSON (`<= 4 MiB` packs / `<= 1 MiB`
  saves and resumes / `<= 512 KiB` replays / `<= 256 KiB` spire runs, depth
  `<= 32`, `reject_unknown_keys`), aggregated multi-error `world::PackDiagnostic`
  reporting, ASCII slug validation, `hardened_fs` path containment + symlink
  rejection, multi-root `discover_staged_packs()` with UTF-8-safe non-ASCII
  path handling and quarantine, persisted `active_pack.json`, **Save schema
  v10** (`v1–v9 -> v10` migration + `.bak` recovery, 88 fields), **Resume
  schema v5** (additive `v2/v3/v4 -> v5` migration persisting v5 `MatchState`
  fields + `LimitedRunState::seat_memories` [`DraftSeatMemory`]), sidecar
  **`ReplayEnvelope v1`** (`<save_dir>/replays/<pack_id>/<replay_id>.json`,
  rolling 10 cap, `<= 512 KiB`), and sidecar **`SpireRunState v1`**
  (`<save_dir>/spire_run_<pack_id>.json` + `.bak`, `<= 256 KiB`). Loads
  optional `boosters.json`, `puzzles.json`, `achievements.json`,
  `bounties.json`, `quests.json`, `rivals.json`, `tutorial.json`, `beats.json`,
  `spire.json`, and `locales/*.json` (plus `palette.moods`,
  `audio.spire_bgm`, `audio.adaptive_layers`, and `cosmetics[].target_card_id` /
  `quest_only`).
- **`ManaClubPackValidator`** (`tools/pack_validator.cpp`) — standalone CLI
  (`--pack`, `--all-in`, `--strict`, `--json`, `--init [--id] [--name]`,
  `--watch [--interval-ms]`) enforcing schema, slugs, `lint_pack()` with
  Damerau-Levenshtein "did you mean" suggestions, `art/*.json`, `lodepng`
  `<=256`-color PNG decoding, and `audio/*.ogg` presence.
- **`ManaClubBalanceTool`** (`tools/balance_sim.cpp`) — deterministic,
  lock-free multithreaded (`--threads N`) AI-vs-AI round-robin simulator across
  `--mode constructed|limited|puzzles`: constructed round-robin with card-level
  telemetry (WRWD/WRWP/IWD/play rate/mulligan/cycle/flashback), `--modifiers`
  matrix, `--mode limited` Draft/Sealed pod simulation (`--limited-format`,
  `--pods`), `--mode puzzles` automated solver (`--puzzle-max-nodes`), enriched
  JSON export (`--out`), strict baseline diffing (`--baseline`), self-contained
  HTML reports (`--html`), and CI gate flags returning exit code `2` on
  violation or unsolved puzzles.
- **`ManaClubStudioCore`** (`tools/studio_core.{h,cpp}`) — standalone headless
  WebAssembly module (`ManaClubStudioCore.wasm`, staged separately under
  `/studio/` by `ManaClub_stage_studio`, native unit tests via
  `ManaClubStudioCoreTests`) exporting C APIs (`studio_validate_pack_json`,
  `studio_solve_puzzles_json`, `studio_run_quick_balance_json`,
  `studio_scaffold_starter_pack_json`, `studio_free_string`) for the isolated
  zero-backend **Browser Pack Studio** (`game/web/studio/{index.html,studio.css,studio.js,studio_worker.js,studio_zip.js}`).
  Excluded from player PWA `ManaClub.data`, `sw.js` precache, and root
  `BUILD.json` Brotli budgets.
- **`ManaClubCore`** packages headless-testable game helpers:
  - `session_model` (`SessionModel`) — multi-root pack discovery/refresh/reload,
    optional persisted `active_pack.json`, active pack/save/resume loading,
    warning capture, `UiInput` polling, RNG seeding.
  - `desktop_prefs` (`DesktopPrefs`) — `json_codec.h` `DesktopPrefsSchema`
    `prefs.json` persistence with verified `.bak` backup/recovery
    (`client_width`, `client_height`, `fullscreen`, `vsync`, `scaling_mode`),
    window size presets, and `--smoke-test` / `--packs-dir` / `--golden-check` /
    `--golden-update` / `--golden-dir` / `--golden-report` startup arg parsing.
  - `diagnostics_log` (`game/diagnostics_log.*`) — immortal placement-new
    thread-safe logger initialized at startup in `main.cpp` (never dangling
    across browser callbacks outliving `main()`), maintaining a 256-entry ring
    buffer (`diagnostics_ring_capacity = 256`), rotating
    `<user_save_directory("ManaClub")>/logs/manaclub.log` to `manaclub.log.1`,
    wiring `labrador::set_diagnostic_callback(...)` and `labrador::run_app`'s
    `on_error` hook (`record_fatal_error()`), flushing on shutdown (and
    unregistering/closing on native builds only), and formatting
    `DiagnosticsSnapshot` reports for `SettingsState`'s `EXPORT DIAGNOSTICS`
    button (`export_diagnostics_text_file()`, `<= 2 MiB`).
  - `zip_import` (`game/zip_import.*`) — sandboxed `.zip` pack importer
    enforcing path-safety (`is_safe_pack_relative_path()`), extension allowlist
    (`.json`, `.png`, `.ogg` via `is_allowed_pack_extension()`), archive/entry
    limits (`24 MiB` zip / `1024` entries / `8 MiB` file / `32 MiB` total),
    `STORE`/`DEFLATE` + CRC-32 via `lodepng`, single `pack.json` wrapper
    stripping, `<= 256`-color PNG decode verification, `world::validate_pack()`
    / `lint_pack()`, `"demo"`/built-in collision rejection, and atomic
    dot-prefixed staging commits (`validate_and_commit_staged_pack()`,
    `import_pack_zip_bytes()`, `import_pack_zip_file()`).
  - `audio_manager` (`AudioManager`) — 7 global tracks (`BgmTrack::{none, club,
    duel, boss, cup, puzzle, victory, spire}`) + per-club/NPC/rival BGM
    overrides, **Adaptive Multi-Layer BGM** (`AdaptiveStemPair` tension/low-life
    stems bound via `bind_adaptive_stems()`, smoothed lockstep slew via
    `set_adaptive_intensity()`), 30 procedural retro SFX with PolyBLEP/PolyBLAMP
    bandlimited oscillators, tilted noise, combo pitch escalation
    (`reset_sfx_combo()`), `SfxId::counter_shatter`, fanfare ducking envelope,
    split `sfx_muted`/`music_muted`, transient `set_focus_muted(bool)`, and
    equal-power sin/cos crossfades with fade-in from `BgmTrack::none`.
  - `glyph_atlas` (`DynamicGlyphAtlas`) — runtime Unicode/CJK glyph atlas
    augmenting the 102-glyph base font (zero Labrador edits, up to
    `max_dynamic_glyphs = 2048` glyphs / `2048x2048` max atlas side), collecting
    pack/locale codepoints via `collect_pack_codepoints()`.
  - `pack_assets` (`PackAssets`) — sorted flat `CachedFrame` and `MusicHandle`
    caches, slug validation, optional `card_back` / `card_frames` sheets,
    per-club/NPC/rival BGM lookups, adaptive stem lookups, and tracked resource
    release.
  - `ui_theme` / `card_renderer` — 102 base Unicode glyphs baked from
    `ui_mono.ttf` (KaTeX_Typewriter: ASCII `[32,126]`, `[160]`, `[168]`,
    `[176]`, `[184]`, `[305]`, and curly quotes `‘’`) across all 9
    `content/fonts/*.json` manifests (augmented dynamically by
    `DynamicGlyphAtlas` for `locales/*.json`), `UiThemeContext` /
    `ScopedUiThemeContext` scoped theme and locale lookup context, paired with
    ASCII punctuation fallback
    via `normalize_ui_punctuation()` in `game/ui_theme.cpp`, UTF-8 helpers
    (`wrap_utf8_text()`, `trim_utf8()`,
    `pop_utf8_code_point()`, `upper_utf8_code_point()`), `draw_button()` auto-fit
    ladder, 17 colorblind-safe 9×9px keyword micro-glyphs, rarity silhouettes
    (`C`/`U`/`R`), pack-agnostic `CardFrameDescriptor` (`ui_theme.h`) &
    `CardFrameStyle` (`card_renderer.h`: `compact_tile`, `hand_tile`,
    `inspector`) rendering split multicolor/dual headers with high-contrast
    nameplates, artifact double-bezel corners, enchantment/aura dotted inner
    borders, Saga left-edge chapter-notch rails, uncommon rivets, and rare gold
    filigree; reactive two-band tilt-aware `draw_foil_shimmer()`; collision-free
    portrait v4.0 counter/protection badges (`-1/-1`, `SHD`, `STN`, `CHG`,
    keyword counter pips, `PRO` + color dots); `TileHighlight` corner/edge
    markers, `format_card_reminders()`, scrollable Card Inspector,
    `high_contrast`, `large_text`, `ScalingMode` (`integer_pixel` vs
    `aspect_fit`), `CardVisualHooks`, texture-grouped batched tile draw passes,
    `colour_from_hex_or()`, `draw_avatar_badge()`, and `DeferredUiText`
    batching.
  - `duel_layout`, `duel_hud`, `duel_modals` (`DuelModalHost` variant stack,
    shared `PagedListModal`, consolidated `rules_help`, safe vertical centering,
    Board-Peek headers),
    `duel_target_flow` (manual GY/support targeting, modal/X-cost/additional
    cost, Ward, mixed-token disambiguation), `duel_view_model`
    (`DuelViewModelBuilder`), `duel_feedback_observer` (`DuelFeedbackObserver`
    consuming typed `rules::MatchEvent` streams for hitstop, counter SFX, and
    haptic signals), `card_filter_sheet` (unified `CardSearchIndex` / filter
    sheet), `duel_vfx` (`DuelVfxState` with integer-snapped `hitstop`,
    `CardSlam`, `spawn_combat_lunge`, `spawn_projectile_stream`,
    `spawn_lifelink_stream`, `spawn_damage_stream`, `spawn_saga_flip` /
    `SagaFlipFx`, `spawn_exile_implosion` / `ExileImplosionFx`,
    `spawn_death_burst`, and `spawn_counter_shatter` / `CounterShatterFx`, all
    gated on `reduce_motion`), `screen_transition` (row-merged 4×4 Bayer
    ordered dither + quantized fade), `overworld_map` (`ClubProp` lore props,
    secret challenger placements with pulsing `!` alerts, Hub visitors Scout
    Mina & Trader Vex), `tutorial_script` (6-Lesson Interactive Academy presets
    via `build_all_academy_lessons()` / `create_academy_lesson_match()`, plus
    `tutorial_hint_for_pack()` reading declarative `pack.tutorial.hints` with
    built-in fallback), `ui_input`.
- **`ManaClubStates`** is the CTest-linkable static library containing all **20
  portrait UI states** (including `ReplayState` for sidecar match playback /
  zero-LLM Blunder Coach / "What-If?" Skirmish branching, `SpireState` for
  Relic Spire roguelite runs, and `DuelState` with `AiProfile` / rate-limited
  honest tell pill beside `opp_portrait_rect`, hitstop & `CardSlam`, exact
  `last_played_hand_anchor_` & `DuelLandBadge::rect` VFX anchors, and
  `SfxId::counter_shatter`).
- **`ManaClub`** is the thin Labrador application shell (`PostFxController` +
  single-pass `game/shaders/handheld_lcd.hlsl` combining Handheld LCD &
  256-color **Palette-LUT Mood grading** via `MoodParams`,
  `builtin_mood_presets()`, and `resolve_mood_params()`, fed float
  `effective_scale`, `golden_capture`
  (`game/golden_capture.*`, offscreen `Renderer::read_back_buffer()`
  regression/update state driving `ManaClubGoldenTests` against **15 checked-in
  frames** in `tests/golden/manifest.json`, including 2x-scale
  `duel_lcd_576x1024.png`), cross-platform Windows + POSIX
  `platform_transfer.*` with SDL3 clipboard, cooldown-gated Web haptics &
  gamepad rumble (`GameSession::trigger_rumble()`), symlink-safe atomic
  backups, diagnostics text export, and native/Web streaming `.zip` import
  hooks, desktop `F5` transactional pack reload, `F11`/`Alt+Enter` fullscreen
  toggle, and strict-CSP flat ES-module WebGL2 PWA shell).

### Build hygiene & layer include-wall enforcement

- **One-way include wall (`cmake/check_layer_includes.cmake`):** exposed as
  both the always-run `manaclub_check_layer_includes` custom target (depended on
  by `ManaClubRules` and `ManaClubWorld`) and the `ManaClubLayerIncludeWall`
  CTest entry. Fails loudly if `rules/` includes `engine/`, `game/`, or
  `world/`; if `world/` includes `engine/`, `game/`, or `rules/internal/`; or
  if `game/`, `tools/`, or `tests/` includes `rules/internal/`.
- **Layered PCH & compiler tooling:** `MANACLUB_ENABLE_PCH` (default `ON`,
  automatically disabled when `MANACLUB_ENABLE_CLANG_TIDY` is `ON`) configures
  scoped precompiled headers across `ManaClubRules`, `ManaClubWorld`,
  `ManaClubPackLoader`, `ManaClubCore`, and `ManaClub`. `MANACLUB_USE_CCACHE`
  auto-detects `sccache`/`ccache` (switching MSVC Debug/RelWithDebInfo to
  embedded `/Z7`). `MANACLUB_ENABLE_CLANG_TIDY` applies `.clang-tidy` via
  `manaclub_enable_clang_tidy(...)` across all ManaClub targets;
  `manaclub_format_check` runs `clang-format --dry-run --Werror` using
  `.clang-format` when installed.
- **Deterministic builds:** root `CMakeLists.txt` applies
  `-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.` (Clang/GCC/Emscripten) or
  `/d1trimfile:${CMAKE_SOURCE_DIR}/`, `/Brepro`, `/INCREMENTAL:NO` (MSVC
  Release); `stage_content.cmake` and `stamp_sw.cmake` validate non-negative
  integer `SOURCE_DATE_EPOCH` env vars.

## 2. Content staging & multi-root packs

Both native and WebAssembly builds read `${CMAKE_BINARY_DIR}/staged_content`,
generated incrementally by `cmake/stage_content.cmake` with `.stage.stamp`.
On Emscripten, `game/CMakeLists.txt` additionally slims non-hub mode BGMs &
adaptive stems (`duel_bgm.ogg`, `boss_bgm.ogg`, `cup_bgm.ogg`, `puzzle_bgm.ogg`,
`victory_bgm.ogg`, `spire_bgm.ogg`, `duel_tension_stem.ogg`,
`duel_low_life_stem.ogg`) out of `ManaClub.data` into
`${CMAKE_BINARY_DIR}/staged_web_preload` and emits them as flat `EXTRA_FILES`
warmed asynchronously by `sw.js`.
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

### Club / meta screens (20 states total)

- **`TitleState` & `PackSelectState`:** `TitleState` opens `PackSelectState`
  even with 1 pack, displays duel/cup/limited context on `resume_btn`, honors
  `save.auto_resume_on_launch` once per launch, renders `draw_status_banner()`,
  and opens the **6-Lesson Interactive Academy** picker (`TUTORIAL`) tracking
  `completed_lesson_ids` with `SURVIVE`/`LETHAL` badges and a `PRACTICE` button
  for the legacy freeform tutorial duel.
  `PackSelectState` shows palette swatches, pack metadata, completion stats,
  source badges, `IMPORT ZIP` (Web file picker/drag-and-drop & Desktop native
  picker / `imports/` fallback), rescan, and user-pack deletion with confirm
  guard.
- **`StarterPickerState`:** compact 0–6+ mana curve histogram, archetype &
  difficulty pills, strategy summary, paginated `FULL DECK` modal (12 rows/page,
  inspectable without closing), toggleable `CASUAL ASSIST` before start, and
  scrollable UTF-8 card inspector with reminders.
- **`ClubOverworldState`, `ClubHallState` & `VictoryState`:** 9-station central
  Hub Lobby, portrait node Fast-Travel Map overlay (`CLUB MAP` / bottom door /
  Back) with badge locks, `DuelModifier` tags, `RIVAL!` indicators, and NPC
  counters, `0.15s` `ScreenTransition` warps, bidirectional club sync, custom
  pixel-art rendering and inspection dialogues for all 8 `ClubPropKind` lore
  props (+ `sprite_key` overrides), hidden **Secret Challengers** filtered via
  `world::is_npc_visible()` with pulsing `!` alerts and boss BGM, deterministic
  depth-sorted Hub visitors (**Scout Mina** and **Trader Vex** duplicate swaps
  via `world::execute_hub_trader_swap()`), **Master League / New Game+** entry
  and rotating Title Defense plinth panel (`M<tier>` / `NG+` badges, 2-tap tier
  advance, `MASTER T<N>` / `1.5x` rewards), `floor_tile_key`/`table_tile_key`
  overrides, contextual `dialogue_variants` + `post_defeat_greeting` /
  `ambient_lines`, recurring `RivalStageDef` encounters, `casual_assist` AI
  tier step-down & `15` consolation Coins, player avatar chips, per-club room
  palettes/BGM, and mouse-wheel paging.
- **`ShopState`, `BoosterOpenState` & `CardGalleryState`:** `PACKS`, `SINGLES`,
  and `COSMETICS` tabs; Crafting Shards readout, manual per-card `SALVAGE`/`SLVG`,
  `CRAFT`, `MISSING` filter, deterministic rotating discounted deals (`SOLD`/
  `SOLD OUT` via `purchased_shop_deals`, Coin reroll + multi-page support),
  cosmetic buy/equip/unequip previews, and targeted `foil_upgrade` entries
  (`target_card_id`). `BoosterOpenState` and `CardGalleryState` track smoothed
  pointer/right-stick `foil_tilt_` (0.08 deadzone, zeroed under `reduce_motion`)
  driving tilt-reactive foil shimmer across cards, mini-strips, and inspector.
- **`DeckBuilderState` & `SkirmishState`:** 12 custom deck slots (paged),
  15-card sideboard editing (joint maindeck+sideboard ownership/copy caps),
  `MC2:` export and `MC1:`/`MC2:` import, constructed `AUTO-BUILD` and `RESET
  STARTER` with confirm guards, on-color `UPGRADE` suggestions/swap reasons, 4
  combinable format chips (`PA`, `1X`, `PE`, `TR`), tabbed `STATS | GOLDFISH`
  modal (deck health diagnostics, clickable curve bars, 2x2 `ModifierFlags`
  grid, and opening-hand **Goldfisher** with ON PLAY/ON DRAW, 100-hand Monte
  Carlo Keep/Screw/Flood/T3 odds, manual/auto London Mulligan, and T1–T3 curve
  simulation log), and UTF-8 codepoint-safe deck renaming. `SkirmishState`
  serves as the **Playtest Lab**: `SOLO`/`SPECTATE` mode, `SEED AUTO/LOCK`,
  independent Seat 0/1 deck/NPC/AI-tier pickers, Pre-Duel Sideboard Swap modal,
  2x4 combinable `ModifierFlags` chip grid (`PAUP`/`PEAS` conflict auto-swap),
  and `SandboxConfig` preset drawer (Life, Hand, S0/S1 starting lands, Skip
  Mulligan, Goldfish AI, Starting Player, `STD`/`GOLDFISH`/`MIDGAME`/`BLITZ`).
- **`TournamentState`:** 4-format tabs (`KNOCKOUT` 8-entrant QF/SF/F visual
  bracket with orthogonal connectors, `SWISS (4R)` standings with OMW% + round
  pairings, UTC-seeded `DAILY CUP` and `WEEKLY CUP` with locked modifiers &
  loaner/personal deck toggle), legacy `legacy_4` resume support, 2x4 combinable
  `ModifierFlags` grid, and **Opponent Scouting Modal** (`SCOUT` / `Y` key)
  showing portrait, record, AI tier, WUBRG pips, 7-bucket mana curve, up to 3
  signature cards, and `PREV`/`NEXT` cycling.
- **`LimitedState`:** `PHANTOM`/`KEEPER` toggle, `limited_cubes` selector,
  Keeper pool grants/fees, dynamic round payout copy (`+80/+120/+200` and 2
  prize boosters for Keeper vs `+50/+80/+130` and 1 prize booster for Phantom),
  mid-draft Keeper abandon warning, and `MC2:` / Constructed slot export from
  Deck Builder and Gauntlet views (including finished runs).
- **`PuzzleState`:** `DUEL PUZZLES` grouped by Easy/Medium/Hard, `SURVIVE`
  (blue + shield glyph + left accent bar) vs `LETHAL` (crimson + crosshair
  glyph) badges and dedicated `GOAL:` lines, `PAR` & best-action badges, and
  header PAR progress counter (progressive `CLUE k/N` hints and 24-step puzzle
  `UNDO` run inside `DuelState`).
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
  live preview strip, pack refresh/reload/select controls, save backup
  export/import, and `EXPORT DIAGNOSTICS`.
- **`ReplayState` (M13):** lists saved sidecar replays
  (`replays/<pack_id>/`, rolling 10 cap) with Load/Delete confirmation; viewer
  mode scrubs deterministically over cached checkpoints (`checkpoint_interval =
  16`), toggles playback, lazily runs `rules::analyze_match_blunders()` in the
  zero-LLM Blunder Coach drawer, and launches a **"What-If?"** Skirmish branch
  from any command index via `WhatIfLaunchCallback`.
- **`SpireState` (M13):** repeatable multi-floor **Relic Spire** roguelite
  (`spire.json`: `battle`, `elite`, `rest_camp`, `relic_shrine`, `card_draft`,
  `merchant`, `boss` nodes) composing `EmblemDef` relics + `MatchRuleOverrides`,
  persisting active runs to `spire_run_<pack_id>.json` (+ `.bak`).
- Plus `DuelState` (below).

### Duel mode (`DuelState`)

- **Overlays & caching:** consolidated into `DuelModalHost` (`duel_modals.*`,
  including `rules_help`) with `PagedListModal`, safe vertical centering,
  Board-Peek headers, dirty-flagged `DuelViewCache` (O(1) stamp bailout), and
  frame-budgeted `AiThinkJob` / `step_ai_budgeted()` thinking.
- **Priority & speed:** interactive 8-pip `PhaseStopMask` timeline (`UP`/`M1`/
  `AT`/`BK`/`FS`/`DM`/`M2`/`EN`), `AUTO -> HOLD -> YIELD` (`AutoPassMode`) on
  `ctrl_btn` / `Key::c`, tightened `AiSpeed::fast` delays (`0.06s` step), and
  combat resume checkpointing (`pending_attackers` / `pending_blocks`).
- **Spectator, Survival & v4.0 integration:** `seat_is_ai_[2]` enables full
  AI-vs-AI Spectator duels (`PLAY/PAUSE`, `STEP`, `1x/2x/4x`, `PEEK/HIDE HANDS`,
  `LEAVE` menu action, progression/farming disabled) and Skirmish result
  `RETRY SEED`/`NEW SEED`/`SKIRMISH` buttons preserving `SandboxConfig`.
  `enforce_puzzle_turn_limit()` supports `PuzzleGoal::survive` with `SURVIVE N`
  banners and 2-arg `create_puzzle_match(spec, catalog_)`. Active
  `ModifierFlags` & `EmblemDef`s render as tappable `N MODS`/`N EMB` badges,
  per-side emblem pips, and `'?' MODE` rows. All `DuelVfxState` v4.0 signatures,
  reactive `foil_tilt_`, v4.0 counters/protection/`prevent_combat_damage` lethal
  guards, and deduplicated `GameSession::announce_accessibility(...)` narration
  are wired throughout.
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
- **v4.0:** `prevent_combat_damage`, v4.0 counters (`-1/-1`, `shield`, `stun`,
  `charge` + `charge_cost`, keyword counters), `protection_colors` /
  `grants_protection_colors`, `replacements` (`enters_with_plus_counters`,
  `exile_instead_of_graveyard`, `prevent_next_damage`, `double_tokens`),
  3 triggers (`when_cast_self`, `when_cast_creature`,
  `when_leaves_battlefield`), combinable `ModifierFlags` (8 flags incl. `peasant`
  and `tribal`), asymmetric `MatchRuleOverrides` / `EmblemDef` (8 watcher
  events: `at_upkeep`, `at_end_step`, `when_cast_noncreature`,
  `when_cast_creature`, `when_gains_life`, `when_any_creature_dies`,
  `when_land_enters`, `when_other_creature_enters`), `SandboxConfig`
  (incl. Goldfish AI), and Survival puzzles (`PuzzleGoal::survive` +
  `starting_stack` + `starting_active_player`).
- **v5.0 (M13):** Delve (`has_delve`), Escape (`escape_cost`,
  `escape_exile_count`, `CommandKind::cast_escape`), Convoke (`has_convoke`),
  Kicker (`kicker_cost`, `kicked_effects`, `kicked_plus_counters`), Loyalty
  Allies (`CardType::ally`, `starting_loyalty`, `loyalty_abilities` with
  optional `creates_emblem`, `default_max_ally_slots = 2`,
  `CombatState::attacker_ally_targets`, `CommandKind::activate_loyalty_ability`),
  and single-ID Multi-Face cards (`MultiFaceKind::{adventure, transform_dfc,
  modal_dfc}`, `CardFaceDef`, `EffectKind::transform_permanent`,
  `PlayerState::adventure_exile`, `CommandKind::cast_adventure_exile`).

## 5. Persistence, transfer, packaging & web shell

- **Save schema v10 (`world::CampaignSave`, `game/save_io.*`):** migrates
  `v1–v9 -> v10` cleanly with `.bak` recovery (88 fields). Retains all v9
  fields (`master_league_tier`, `title_defenses`, `ng_plus_badge_club_ids`,
  `completed_lesson_ids`, Daily/Weekly Cup & Swiss stats, secret NPCs,
  `trader_last_swap_seed`, optional paid-round masks) and adds 9 optional v10
  fields: `story_flags`, `seen_beat_ids`, `quest_branch_choices`,
  `spire_runs_completed`, `spire_highest_floor`, `spire_clears`,
  `active_locale`, `active_mood_id`, and `adaptive_bgm_enabled`.
- **Resume schema v5 (`game/resume_io*.cpp`, `resume_<pack_id>.json`):**
  additive `v2/v3/v4 -> v5` migration (breaking `v1` discarded safely)
  persisting all v4 context/match fields plus v5 `MatchState` state
  (`StackItem::{was_kicked, from_escape, cast_back_face, is_loyalty_ability,
  source_transformed}`, pending-choice `deferred_spell_cast_back_face`,
  `CombatState::attacker_ally_targets`, `Permanent::{loyalty_counters,
  loyalty_activated_this_turn, transformed}`, `CastOptions::cast_back_face`,
  `MatchCommand::attacker_ally_targets`, `PlayerState::adventure_exile`) and
  `LimitedRunState::seat_memories` (`DraftSeatMemory`: `signal_weights`,
  `picked_weights`, `primary_color`, `secondary_color`, `picks_made`).
- **Sidecar Replay Envelope v1 (`game/replay_io.*`,
  `replays/<pack_id>/<replay_id>.json`):** isolated from `save_` and
  `resume_`; `<= 512 KiB`, nesting depth `<= 32`, rolling cap of
  `max_saved_replays_per_pack = 10` per pack (sorted newest-first).
- **Sidecar Relic Spire run (`game/spire_io.*`,
  `spire_run_<pack_id>.json` + `.bak`):** isolated atomic roguelite run save
  (`current_spire_run_schema_version = 1`, `<= 256 KiB`, depth `<= 32`).
- **Desktop preferences (`game/desktop_prefs.*`, `prefs.json`):** `json_codec.h`
  `DesktopPrefsSchema` with verified `.bak` backup/recovery storing
  `client_width`, `client_height`, `fullscreen`, `vsync`, and `scaling_mode` in
  `<user_save_directory("ManaClub")>/prefs.json`.
- **Cross-platform transfer & ARIA bridge (`game/platform_transfer.*`):** shared
  Windows + POSIX `std::filesystem` atomic backup export/import (symlink-safe,
  `1 MiB` save / `64 KiB` clipboard caps, reserved-name and DEL checks), SDL3
  clipboard guarded for headless safety, Web DOM/file/modal bridge
  (`maxlength="8192"`), `.zip` pack import DOM controls (`#mc-zip-input`,
  `#mc-drop-overlay`, `requestImportPackZip()`, `pollPackZipImport()` with
  queue cap `8` and IDBFS staging under `/save/ManaClub/packs/.incoming_<nonce>`),
  diagnostics report download (`text/plain;charset=utf-8`), and
  `announce_aria(text, assertive)` (1024-byte UTF-8 cap via `EM_JS`, no-op on
  desktop; coalesced in `GameSession::announce_accessibility()` at 180 ms polite
  / 120 ms assertive and flushed in `poll_audio()`).
- **Strict-CSP PWA shell (`game/web/shell.{html,css,js}`, flat ES modules
  `shell_{app,audio,bridge,dom,idbfs,overlays,sw,zip}.js`, `sw.js`, `_headers`):**
  zero inline scripts/styles/handlers, streaming `.zip` import validation
  aligned with `game/zip_import.cpp`, WebGL context-loss recovery overlay,
  visually hidden `.sr-only` live regions (`#mc-aria-polite`,
  `#mc-aria-assertive`) fed by `window.ManaClubBridge.announce()` (512-char
  surrogate-safe cap, 250 ms repeat suppression, `textContent`-only,
  clear-then-reannounce), capture-phase `Tab`/`Shift+Tab`/`Escape` + `focusin`
  modal focus trap on `#mc-modal` (`tabindex="-1"` fallback,
  `<main aria-hidden="true">` while open, `aria-describedby="mc-modal-hint"`),
  inline SVG portrait boot splash with `role="progressbar"` and "Offline Ready"
  badge, session-dismissible mobile landscape `#mc-rotate-overlay` (toggled via
  `.mc-rotate-active`), `#mc-transfer-toast` reparented above
  `#mc-modal-backdrop`, `#mc-storage-banner.error` with assertive ARIA
  announcement on `FS.syncfs(false)` failure, `visualViewport` modal height
  clamping, iOS edge-swipe/gesture guards, `visibilitychange`/`pagehide`/`freeze`
  audio pause and IDBFS flush, atomic precaching, and asynchronous lazy-BGM
  warming.
- **Demo asset pipeline (`tools/demo_assets/`):** modular Python package
  (`palette`, `canvas`, `sheets`, `audio`, `card_art_v1`, `card_art_v2`,
  `card_art_v25`, `card_art_v3`, `card_art_v4`, `card_art_v45`, `validate`)
  exporting 8-bit paletted mode `'P'` PNGs with `tRNS` transparency (obsolete
  legacy shim scripts pruned).
