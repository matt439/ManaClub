# ManaClub — Architecture

## 1. Layered design

```mermaid
flowchart TD
    engine["LabradorEngine + LabradorMath<br/>(external/labrador)"]
    rules["ManaClubRules<br/>(rules/ + rules/internal/ — zero engine deps)"]
    world["ManaClubWorld<br/>(world/ — zero engine deps)"]
    loader["ManaClubPackLoader<br/>(pack_loader, save_io v7, resume_io v2)"]
    validator["ManaClubPackValidator CLI<br/>(tools/pack_validator.cpp)"]
    balance["ManaClubBalanceTool CLI<br/>(tools/balance_sim.cpp)"]
    core["ManaClubCore<br/>(SessionModel, audio, assets, theme, ui_input, card_renderer,<br/>overworld, vfx, transition, duel_layout, duel_hud, duel_target_flow)"]
    app["ManaClub executable<br/>(game/ — 288x512..288x640 portrait UI + platform_transfer + post_fx)"]
    packs["Content packs<br/>(content/packs/demo + optional external dir)"]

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
  split across focused compilation units (`mana`, `card`, `catalog`,
  `match_setup`, `match_queries`, `match_mana`, `match_targeting`,
  `match_effects`, `match_stack`, `match_combat_sba`, `ai_eval`, `ai_combat`,
  `ai_targeting`, `ai_decision`) with shared private headers under
  `rules/internal/` (`ai_internal.h`, `effect_helpers.h`, `match_internal.h`
  including `CombatPreviewScratch`). Zero graphics, audio, window, or JSON
  dependencies.
- **`ManaClubWorld`** holds pack data structures, deck definitions, club/NPC
  definitions, economy/pity/bulk-booster logic, claimable bounties (13
  `BountyKind`s + 3/6/10 streak milestones), `SinglesPricing`,
  `is_valid_slug()`, `max_total_deck_cards()`, `max_tokens_per_effect = 20`,
  non-throwing single-pass `lint_pack()`, and `validate_pack()`. Links only
  `ManaClubRules`.
- **`ManaClubPackLoader`** (`game/pack_loader.*`, `save_io.*`, `resume_io.*`) —
  translates bounded, strict-validated JSON (`<= 4 MiB` packs / `<= 1 MiB` saves
  and resumes, nesting depth `<= 32`, `reject_unknown_keys(...)`, ASCII slug
  validation, path containment + symlink rejection, and per-pack quarantine in
  `discover_staged_packs()`) into `world::PackData`, handles **Save schema v7**
  (`save_io.*`, `v1–v6 -> v7` migration + rolling `.bak` backup/recovery), and
  manages isolated mid-duel / mid-cup / mid-Limited checkpoints (`resume_io.*`,
  `resume_<pack_id>.json`, **schema v2** with deep structural invariants and
  rolling `.bak` recovery).
- **`ManaClubPackValidator`** (`tools/pack_validator.cpp`, native builds) is a
  standalone CLI (`--pack`, `--all-in`, `--strict`, `--json`) that runs
  `load_pack_from_directory()`, `world::lint_pack()`, `art/*.json` sprite-sheet
  scanning, `lodepng` inspect-first RGBA decoding to enforce `<= 256` unique
  colors, and `audio/*.ogg` presence checks.
- **`ManaClubBalanceTool`** (`tools/balance_sim.cpp`, native builds) is a
  headless CLI that runs deterministic AI-vs-AI round-robin matrices across any
  pack's decks and reports win rates, average turn counts, and outlier flags
  (`< 25%` or `> 75%`).
- **`ManaClubCore`** packages reusable simulation-facing game helpers so they
  can be unit-tested headlessly via `ManaClubGameTests`:
  - `session_model` (`SessionModel`) — headless, engine-light session state
    (staged pack discovery/fallback, active pack/save/resume loading, warning
    capture, `UiInput` polling, and RNG seeding). `GameSession` delegates state
    management to `SessionModel` while owning audio, VFX, and render resources.
  - `audio_manager`, `pack_assets`, `ui_theme`, `ui_input`, `card_renderer`,
    `tutorial_script`, `overworld_map`, `duel_vfx`, `screen_transition`,
    `duel_layout`
  - `duel_hud` (`DuelHud*Model`) — strictly `const` HUD drawing helpers and
    grouped land-badge computation.
  - `duel_target_flow` (`DuelTargetFlow`) — single unified state machine for
    casting from hand, Flashback, Equip, activated abilities, trigger targets,
    modal/X-cost/additional-cost prompts, Ward shortfall feedback, and
    mixed-token-stack picker disambiguation.
- **`ManaClub`** is the thin Labrador application shell handling portrait
  presentation, post-processing (`PostFxController` + `handheld_lcd.hlsl`),
  platform save/code transfer (`platform_transfer.*` + Web DOM/file/clipboard
  bridge with strict byte caps and non-standalone WebKit detection),
  touch/mouse/keyboard/gamepad input, audio, and saves.

## 2. Content staging & private packs

Both native and WebAssembly builds read the exact same staged directory
(`${CMAKE_BINARY_DIR}/staged_content`), produced by `cmake/stage_content.cmake`
using incremental content-checked copies (`file(COPY_FILE ... ONLY_IF_DIFFERENT)`),
stale-file pruning, and a `.stage.stamp` marker written only when staged file
lists or SHA-256 hashes change (wired into `CONTENT_DEPENDS` and Emscripten
`LINK_DEPENDS`):

```text
staged_content/
├── .stage.stamp              # Updated only when staged content hashes change
├── active_pack.json          # { "active_pack": "<pack_id>" }
├── manifest.json             # Labrador asset manifest
├── fonts/                    # TrueType fonts baked at load time
└── packs/
    ├── demo/                 # Always included unless BUNDLE_ONLY_ACTIVE=ON
    └── <external_pack>/      # Staged from MANACLUB_EXTRA_PACKS_DIR when set
```

- In public builds, `MANACLUB_EXTRA_PACKS_DIR` is empty and only `demo` is
  staged.
- For local development with private packs, set `MANACLUB_EXTRA_PACKS_DIR` and
  `MANACLUB_ACTIVE_PACK` in the gitignored `CMakeUserPresets.json` (never in
  the tracked `CMakePresets.json`).
- For single-pack web bundles, also set `MANACLUB_BUNDLE_ONLY_ACTIVE=ON`.

## 3. Portrait-first virtual canvas (`288x512`+)

The logical canvas is **`288x512`** at baseline (exact 9:16), integer-scaled
with `TextureFilter::point` and adaptive height up to **`288x640`** on taller
mobile screens so footers and action bars anchor cleanly to the bottom safe
area with zero fractional pixel resampling. Scale-matched HiDPI TrueType fonts
(`1x`/`2x`/`3x`/`4x`, with fractional scales > `1.0` selecting `ceil` clamped
to tier `4`) keep text crisp at native physical resolution. `truncate_text()`
steps back cleanly on UTF-8 codepoint boundaries.

- `288` is divisible by `16` (18 tiles across) and `512`–`640` gives
  comfortable vertical room for both gameplay modes.
- Desktop opens at `576x1024` (2x crisp integer preview) with minimum size `288x512`.

### Clubs mode (`ClubOverworldState` Hub + `ClubHallState` list + `TournamentState` + `LimitedState` + `PuzzleState` + `BountyBoardState` + `SkirmishState` + `ProfileState`)

- Main entry from `TitleState` (`CONTINUE`) and `StarterPickerState` is the
  walkable **`ClubOverworldState`** handheld split, starting in the central
  **Hub Lobby** (`build_hub_room`):
  - **9 symmetrically placed, BFS-reachable Hub stations:** `SHOP` (`(2,1)`),
    `TROPHIES` (`(4,1)` → `ProfileState`), `DECK PC` (`(6,1)`), `LIMITED`
    (`(1,3)` → `LimitedState`), `PUZZLES` (`(7,3)` → `PuzzleState`), `CUP DESK`
    (`(2,5)` → `TournamentState`), `CLUB MAP` (`(6,5)` → `ClubHallState`),
    `BOUNTIES` (`(1,6)` → `BountyBoardState`), and `SKIRMISH` (`(7,6)` →
    `SkirmishState`).
  - Top band (`256 px`): `2x` zoomed pixel room (`144x128` world px = `9x8` tiles)
    with `overworld.png` sprites (32 character walk frames + 9 `station_*`
    frames), tap-to-walk, D-pad, or keyboard navigation and door transitions.
  - Bottom band (`224 px`): flips between virtual D-pad + `A`/`B` controls and a
    9-slice dialogue box + portrait bust (with `REMATCH ★` toggle on beaten
    Leaders/Champion) so thumbs never obscure the room.
  - Includes a `LIST` button that opens `ClubHallState` for quick roster browsing,
    plus direct quick-access HUD pills. Clubs that declare an optional
    `modifier` pass it cleanly into `DuelState` and display a compact badge.
- **`BountyBoardState`** (`world/bounties.*`) displays **3 active rotating Club
  Bounties** drawn from **13 `BountyKind`s** (including `win_cup_round`,
  `play_limited_match`, and `win_rematch`) with progress bars, currency rewards,
  **claimable completed slots** (staying visible until claimed), a repeatable
  **3/6/10 bounty streak milestone meter** (`50/100/200` bonus currency),
  lifetime total, deterministic rotation, and **1 free reroll per duel** (zero
  wall-clock dependency).
- **`SkirmishState`** lets players duel any unlocked NPC, mirror-match, or pit
  their active deck against any of their 4 custom deck slots piloted by AI,
  with selectable AI tier (`ROOKIE` / `VETERAN` / `MASTER`) and optional
  `DuelModifier` (validating `pauper`/`singleton` legality before launch).
  Awards **zero base currency** and zero Club badge/NPC progress, skips
  `resume_io` checkpoints, and **does** advance active Bounties and eligible
  Achievements.
- **`LimitedState`** (`world/limited.*`) drives the phantom / free-entry
  **Limited Gauntlet** in both **Sealed Pool** (36 cards) and **4-Seat Booster
  Draft** (3×10-card packs vs 3 color-aware AI drafters) with unlimited basics,
  `AUTO-LANDS`, `STATS`, and a 3-round pod gauntlet awarding scaling currency +
  prize booster on 3-0.
- **`PuzzleState`** (`world/puzzle.*`) lists all **Lethal Duel Puzzles**
  grouped by Easy / Medium / Hard (all unlocked immediately, optional Hint,
  1-tap Reset, `master` AI, one-time currency reward).
- **`TournamentState`** drives the free-entry 4-round **Knockout Cup**
  (`world/tournament.*`) with an opt-in **Modifier Cup** toggle selecting a
  `DuelModifier` (enforcing `pauper`/`singleton` legality and incrementing
  `modifier_cups_won` on victory), persisted across mid-cup resume snapshots,
  awarding scaling currency and a prize booster on win while tracking
  `tournaments_won` and `best_tournament_round`.
- **`ProfileState`** includes **`STATS`** / **`ACHIEVEMENTS`** tabs covering
  campaign record, win rate, streaks, Cup trophies, Modifier Cups won, Limited
  runs/trophies/best wins, solved puzzle counts, bounties completed, skirmishes
  played, rematch wins, duel telemetry, collection completion bar, badge
  showcase, and all **18 pack-agnostic achievements** (`world/achievements.*`).
- **`DeckBuilderState`** includes a visual **Stats & Curve** modal (mana curve
  0–6+, color pip breakdown, type counts), one-tap **`AUTO-LANDS`**, modifier
  legality chips (`PAUPER` / `SINGLETON`), and checksummed **`MC1:...` Deck
  Share Code** export/import (`world/deck_code.*` + `platform_transfer.*`) with
  friendly clamp-to-owned import and summary toast.
- **`SettingsState`** exposes audio controls (including paused-audio indicator
  from `audio_device()->unlocked()`), `save_sync_status()` /
  `is_non_standalone_webkit()` storage warning in the `SAVE BACKUP` section,
  persisted `DISPLAY` filter (`OFF` / `HANDHELD LCD` / `RETRO CRT` via
  `PostFxController` + `game/shaders/handheld_lcd.hlsl`, synced strictly inside
  `update()` rather than `poll_audio(dt)`), `REDUCE MOTION` (defaulting to OS
  `labrador::prefers_reduced_motion()` on fresh saves), **`COLORBLIND`**
  (distinct geometric mana-pip shapes + high-contrast outlines), **`RUMBLE`**
  (bounded gamepad vibration suppressed when disabled or under `reduce_motion`),
  **`AI SPEED`** (`NORMAL` / `FAST`), **In-App Pack Switcher** (shown when 2+
  staged packs exist and outside mid-duel settings; resets BGM and releases prior
  pack textures/sheets/music cleanly), and Save JSON backup **`EXPORT SAVE` /
  `IMPORT SAVE`**.
- **`TitleState`** detects `resume_<pack_id>.json` (with `.bak` recovery) and
  offers `RESUME DUEL` / `RESUME RUN` + `DISCARD` (auto-discarding corrupt or
  mismatched-pack snapshots with a toast) plus the In-App Pack Switcher.
- **`ShopState`** supports **Booster Packs** (single or 5× bulk at `10%` off,
  with duplicate-biased pulls and uncommon/rare pity timers) and a
  color-filtered **Singles** tab honoring `singles_pricing`, `single_price`,
  and `purchasable_single`.
- **`TutorialScript`** (`game/tutorial_script.*`) powers the `TUTORIAL` practice
  duel button on `TitleState`, pre-arranging deterministic opening hands and
  showing a slim 1-line coaching banner without affecting campaign saves.

### Duel mode (full-height adaptive board)

- Built on **`DuelLayoutRects`** (`game/duel_layout.*`) with safe-area insets,
  touch-safe `>= 24 px` utility targets (`>= 4 px` gaps), and horizontal mirror
  support; drawn through strictly `const` **`duel_hud.*`** helpers.
- All targeting, modal, X-cost, additional-cost, Flashback, Equip, activated
  ability, trigger-target, forced-sacrifice, Ward-shortfall, and mixed-token
  disambiguation flows run through the single **`DuelTargetFlow`** state
  machine (`game/duel_target_flow.*`).
- Opponent bar + grouped dual/multi-color land badges + compact `G:N` / `E:N`
  graveyard & exile counters at the top.
- Fixed **4 creature slots per side** (`62x62 px` tiles, zero horizontal board
  scrolling; configurable via `pack.json` `max_creature_slots`), with **same-name
  token stacking**, unrotated dimmed/dog-eared tapped frames with `TAP` badge,
  `ACT` badge slot, attached Equipment/Aura pips (`EQ` / `AU`), and width-clamped
  keywords/mana pips with `+N` overflow chips.
- Center phase bar + LIFO stack indicator (opens stack popup, with direct spell
  targeting for `counter_spell`) + deduplicated attack/block arrows.
- Player creature row + grouped dual/multi-color land badges (demand-aware
  `ManaPool::pay()` and utility-land-preserving auto-tap) + `SUP:N` **Supports
  & Equipment modal**, `E:N` exile counter, and `G:N` graveyard (`FB` pill).
- Overlapping hand fan (zero scroll arrows; selected card pops to front;
  upper-body second-tap guard when hand size `>= 7`) + anchored lower-right
  `PASS`/`RESOLVE` & `CTRL` buttons (with 3-second two-tap **`SURE?`** danger
  guard on `NO ATK` with eligible attackers and main-phase `PASS` with castable
  spells/flashback/floating mana).
- **Keyboard, Mouse & Gamepad ergonomics:** `1`–`9` selection/focus across hand,
  mulligan, sacrifice, and selectable modals; `H`/`L`/`G` utility modal toggles;
  enhanced `I` inspection; `PointerSnapshot::right_pressed` zero-delay
  cancel/inspect; dashed drop-zone dividers with tint bands & contrasting pills
  during drag gestures; default-`CANCEL` confirm modal for Restart/Concede; and
  simultaneous post-duel award banners (Badge, Bonus Pack, Achievement, Bounty).
- Centered **Card Inspector** overlay with split rules vs flavor clip rects,
  hairline divider, and `v MORE v` overflow cue.

## 4. Minimal MTG v1 scope & expansion ladder

- **v1.0 (initial):** Basic Lands, Creatures, Sorceries, Instants; Library,
  Hand, Battlefield, Graveyard, Stack; 5 starter keywords (`flying`, `haste`,
  `first_strike`, `vigilance`, `deathtouch`); 6 composable effect primitives
  (`deal_damage`, `destroy_creature`, `tap_creature`, `buff_until_eot`,
  `draw_cards`, `gain_life`); SBAs (0 life, empty-library draw).
- **v1.1:** Triggered abilities (ETB / Dies) and `+1/+1` counters.
- **v1.2:** Artifacts & Equipment (`is_equipment`, `equip_cost`, `activated_ability`
  equip stack item, `SUP:N` modal + Equip targeting).
- **v1.3:** Enchantments / Auras (`is_aura`, `attached_to`), Exile (`exile_creature`,
  `E:N` badges), Counterspells (`counter_spell`, `TargetKind::stack_item`).
- **v1.4:** Multi-color / non-basic lands (`produces_colors`, `enters_tapped`),
  `when_attacks` triggers, and keywords `trample`, `lifelink`, `reach`.
- **v2.0:** Activated abilities (tap/mana/sac/once-per-turn/sorcery-speed; pure
  mana abilities skip stack), static anthems/tribal lords (`static_buffs`),
  multi-effect spells (`effects`), 10 new effect primitives (`deal_damage_all`,
  `destroy_all_creatures`, `bounce_creature`, `destroy_support`, `scry` with
  deferred post-scry effects, `mill`, `discard_opponent`, `reanimate_creature`,
  `return_from_graveyard`, `add_mana`), 5 new keywords (`menace`, `hexproof`,
  `indestructible`, `defender`, `flash`), and `AiDifficulty`
  (`rookie`/`veteran`/`master`) with 1-ply lookahead simulation.
- **v2.5:** Triggers (`when_deals_combat_damage`, `at_upkeep`, `at_end_step`,
  `when_cast_noncreature`, `when_gains_life`, `when_any_creature_dies`), keywords
  (`double_strike`, `prowess`, `cant_attack`, `cant_block`), integer `ward_cost`
  (opponent-only targeting surcharge priced across primary and distinct secondary
  targets in `max_affordable_x()`), effect primitives (`fight`,
  `opponent_sacrifices`, `drain_life`, `fetch_basic_land`), shared
  `preview_combat_outcomes_with_snapshot()` (with `CombatPreviewScratch` reuse
  and first-strike window parity), and `create_puzzle_match(...)`.
- **v3.0:** **Modal ("Choose One")** spells (`modal_options`, 2–4 labeled
  modes), **Cycling** (`cycling_cost`), **Flashback** (`flashback_cost`, always
  exiles on leaving the stack), **Sagas** (`saga_chapters`), **X-cost** spells
  (`has_x_cost` + `use_x`), **Additional Costs** (`sacrifice_creature` /
  `discard_card` paid atomically before stack push), and `DuelModifier`
  (`none`, `pauper`, `singleton`, `turbo_mana`, `fast_start`, `emblem_power`,
  `emblem_draw`).

## 5. Save schema v7, Resume schema v2, Input Parity, Packaging, Web E2E & VFX/Transitions

- **`world::CampaignSave` (`current_save_schema_version = 7`):** Extends v6
  with `bounty_streak`, `pity_uncommon`, and `pity_rare`. `save_io.*` enforces
  bounded JSON (`<= 1 MiB`, depth `<= 32`), validates `pack.id` on load, verifies
  rolling `<path>.bak` backup rotation before atomic overwrite (never replacing
  a valid `.bak` with corrupt primary data), recovers from `.bak` with an
  optional warning message, deletes `.bak` on `delete_campaign_save()`, and
  migrates `v1–v6 -> v7` cleanly.
- **`ResumeSnapshot` (`game/resume_io.*`, `resume_<pack_id>.json`,
  `current_resume_schema_version = 2`):** Isolated mid-duel, mid-Limited-run,
  and **mid-Knockout-Cup** checkpoint (persisting `tournament` and
  `cup_modifier` alongside `MatchState` v3.0 fields). Enforces bounded JSON
  (`<= 1 MiB`, depth `<= 32`), rolling `.bak` rotation/recovery, and deep
  structural invariants across `MatchState`, `LimitedRunState`, and
  `TournamentBracket`. Legacy v1 snapshots are safely discarded with an
  informational message. Skirmish duels skip resume checkpoints completely.
- **`UiInput` (`game/ui_input.*`):** Combines Keyboard (`Key::enter` confirm
  only, `Key::tab` back only, `Q`/`E`/`PageUp`/`PageDown`/`[`/`]` tab cycling)
  and all 4 `labrador::Gamepads` slots (dominant-axis gating with hysteresis,
  D-pad precedence, analog triggers `>= 0.5` mapped to `tab_prev`/`tab_next`,
  auto-hiding focus rings, bounded rumble), verified with
  `labrador::ScriptedGamepadSource` tests.
- **`platform_transfer` (`game/platform_transfer.*` + `game/web/shell.html`):**
  Cross-platform Save JSON export/import and clipboard/DOM paste modal with
  strict byte caps (`max_transfer_save_json_bytes = 1 MiB`,
  `max_transfer_deck_code_bytes = 64 KiB`, `#mc-modal-textarea`
  `maxlength="16384"`) and `is_non_standalone_webkit()` detection.
- **Desktop packaging & Web E2E:** Multi-size original pixel-art Windows icon
  (`game/icons/manaclub.ico`, wired via `ICON_FILE` in `game/CMakeLists.txt`)
  plus zero-dependency Node 22+ CDP testing (`tools/web_e2e_smoke.mjs` fast
  smoke test and `--full-e2e` campaign/IDBFS/offline-PWA/touch-drag/modal suite).
- **PWA offline bundle (`game/web/manifest.webmanifest`, `game/web/sw.js`,
  `game/web/_headers`, `cmake/stamp_sw.cmake`):** Content-hashed `CACHE_NAME`
  (covering `sw.js`, `ManaClub.html`, `ManaClub.js`, `ManaClub.wasm`,
  `ManaClub.data`, `manifest.webmanifest`, and all 3 icons), atomic precache
  rollback on failure, path-map query-string normalization, Cloudflare
  revalidation headers, and `BroadcastChannel`-coordinated update reloads.
- **`AudioManager` (`game/audio_manager.*`) & `PackAssets`
  (`game/pack_assets.*`):** 6 looping Ogg Vorbis BGM tracks (`club_bgm`,
  `duel_bgm`, `boss_bgm`, `cup_bgm`, `puzzle_bgm`, `victory_bgm`), 30 procedural
  retro SFX, slug validation on all asset stems, tracked resource release on
  pack switch (including partial-failure cleanup), and
  `AudioManager::reset_bgm_state()` sharing `stop_bgm_tracks()` with
  `bind_music()`.
- **`DuelVfxState` (`game/duel_vfx.*`) & `ScreenTransition`
  (`game/screen_transition.*`):** Floating numbers, particle bursts, attack
  lunges, spell projectiles, `CardFlight` arcs, `ClashRing` combat bursts, phase
  banners, damped screen shake, and `0.15s` retro palette fade transitions (all
  suppressed automatically when `reduce_motion` is true).
