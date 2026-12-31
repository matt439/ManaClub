# ManaClub — Architecture

## 1. Three-layer design

```mermaid
flowchart TD
    engine["LabradorEngine + LabradorMath<br/>(external/labrador)"]
    rules["ManaClubRules<br/>(rules/ — zero engine deps)"]
    world["ManaClubWorld<br/>(world/ — zero engine deps)"]
    loader["ManaClubPackLoader<br/>(game/pack_loader.* + save_io.* + resume_io.*)"]
    balance["ManaClubBalanceTool CLI<br/>(tools/balance_sim.cpp)"]
    core["ManaClubCore<br/>(audio, assets, theme, card_renderer, overworld, vfx, transition, ui_input, layout)"]
    app["ManaClub executable<br/>(game/ — 288x512 portrait UI + platform_transfer + post_fx)"]
    packs["Content packs<br/>(content/packs/demo + optional external dir)"]

    world --> rules
    loader --> world
    loader --> engine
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
  (mana costs, mana pools, card definitions, match state, turns, SBAs, and later
  stack/combat/AI). Zero graphics, audio, window, or JSON dependencies.
- **`ManaClubWorld`** holds pack data structures, deck definitions, club/NPC
  definitions, and pack validation invariants. Links only `ManaClubRules`.
- **`ManaClubPackLoader`** (`game/pack_loader.*` + `save_io.*` + `resume_io.*`) —
  translates checked JSON files (via Labrador's `JsonDocument` / `JsonValue`)
  into validated `world::PackData`, handles versioned save persistence
  (`save_io.*`, schema v6 with `v1/v2/v3/v4/v5 -> v6` migration), and manages
  isolated mid-duel / mid-run checkpoints (`resume_io.*`, `resume_<pack_id>.json`,
  schema v2).
- **`ManaClubBalanceTool`** (`tools/balance_sim.cpp`) is a headless CLI that
  runs AI-vs-AI round-robin matrices across any pack's decks and reports win
  rates, average turn counts, color stats, and outlier flags.
- **`ManaClubCore`** packages reusable simulation-facing game helpers
  (`audio_manager`, `pack_assets`, `ui_theme`, `ui_input`, `card_renderer`,
  `tutorial_script`, `overworld_map`, `duel_vfx`, `screen_transition`,
  `duel_layout`) so they can be unit-tested headlessly via `ManaClubGameTests`.
- **`ManaClub`** is the thin Labrador application shell handling portrait
  presentation, post-processing (`PostFxController` + `handheld_lcd.hlsl`),
  platform save/code transfer (`platform_transfer.*` + Web DOM/file/clipboard
  bridge), touch/mouse/keyboard/gamepad input, audio, and saves.

## 2. Content staging & private packs

Both native and WebAssembly builds read the exact same staged directory
(`${CMAKE_BINARY_DIR}/staged_content`), produced by `cmake/stage_content.cmake`:

```text
staged_content/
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
  `MANACLUB_ACTIVE_PACK` in the gitignored `CMakeUserPresets.json`.
- For single-pack web bundles, also set `MANACLUB_BUNDLE_ONLY_ACTIVE=ON`.

## 3. Portrait-first virtual canvas (`288x512`+)

The logical canvas is **`288x512`** at baseline (exact 9:16), integer-scaled
with `TextureFilter::point` and adaptive height up to **`288x640`** on taller
mobile screens so footers and action bars anchor cleanly to the bottom safe
area with zero fractional pixel resampling. Scale-matched HiDPI TrueType fonts
(`1x`/`2x`/`3x`/`4x`) keep text crisp at native physical resolution.

- `288` is divisible by `16` (18 tiles across) and `512` gives comfortable
  vertical room for both gameplay modes.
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
    with `overworld.png` sprites, tap-to-walk, D-pad, or keyboard navigation and
    door transitions.
  - Bottom band (`224 px`): flips between virtual D-pad + `A`/`B` controls and a
    9-slice dialogue box + portrait bust (with `REMATCH ★` toggle on beaten
    Leaders/Champion) so thumbs never obscure the room.
  - Includes a `LIST` button that opens `ClubHallState` for quick roster browsing,
    plus direct quick-access HUD pills. Clubs that declare an optional
    `modifier` pass it cleanly into `DuelState` and display a compact badge.
- **`BountyBoardState`** (`world/bounties.*`) displays **3 active rotating Club
  Bounties** drawn from 10 `BountyKind`s with progress bars, currency rewards,
  completed checkmarks, lifetime total, deterministic completion-based rotation,
  and **1 free reroll per duel** (zero wall-clock dependency).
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
  `modifier_cups_won` on victory), awarding scaling currency and a prize booster
  on win while tracking `tournaments_won` and `best_tournament_round`.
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
- **`SettingsState`** exposes audio controls plus persisted `DISPLAY` filter
  (`OFF` / `HANDHELD LCD` / `RETRO CRT` via `PostFxController` +
  `game/shaders/handheld_lcd.hlsl`, synced strictly inside `update()`),
  `REDUCE MOTION` (defaulting to OS `labrador::prefers_reduced_motion()` on
  fresh saves), **`COLORBLIND`** (distinct geometric mana-pip shapes +
  high-contrast outlines rendered centrally through `draw_mana_pip` and
  `card_renderer`), **`RUMBLE`** (bounded gamepad vibration suppressed when
  disabled or under `reduce_motion`), **`AI SPEED`** (`NORMAL` / `FAST`),
  **In-App Pack Switcher** (shown when 2+ staged packs exist and outside
  mid-duel settings), and Save JSON backup **`EXPORT SAVE` / `IMPORT SAVE`**.
- **`TitleState`** detects `resume_<pack_id>.json` and offers `RESUME DUEL` /
  `RESUME RUN` + `DISCARD` (auto-discarding corrupt or mismatched-pack snapshots
  with a toast) plus the In-App Pack Switcher.
- **`ShopState`** supports both **Booster Packs** and a color-filtered **Singles**
  tab for buying individual owned-pool cards directly.
- **`TutorialScript`** (`game/tutorial_script.*`) powers the `TUTORIAL` practice
  duel button on `TitleState`, pre-arranging deterministic opening hands and
  showing a slim 1-line coaching banner without affecting campaign saves.

### Duel mode (full-height board)

- Opponent bar + grouped dual/multi-color land badges + compact `G:N` / `E:N`
  graveyard & exile counters at the top
- Fixed **4 creature slots per side** (`62x62 px` tiles, zero horizontal board
  scrolling; configurable via `pack.json` `max_creature_slots`), with **same-name
  token stacking** (multiple identical tokens occupy 1 slot while remaining
  distinct `Permanent`s for combat, counters, targeting, and triggers) and
  attached Equipment/Aura pips (`EQ` / `AU`) using 3-arg state-aware effective stats
- Center phase bar + LIFO stack indicator (opens stack popup, with direct spell
  targeting for `counter_spell`) + deduplicated attack/block arrows
- Player creature row + grouped dual/multi-color land badges (prefers single-color
  tapping before dual lands) + `SUP:N` **Supports & Equipment modal** (tap an
  Equipment to enter Equip targeting mode), `E:N` exile counter, and `G:N` graveyard
- Overlapping hand fan (zero scroll arrows; selected card pops to front) + anchored
  lower-right `PASS`/`RESOLVE` & `CTRL` buttons (plus `-1 TKN` / `ALL N` stepper
  buttons when declaring token stack attackers)
- **v3.0 duel ergonomics & tactile gestures:** centered Modal ("Choose One")
  option picker, `CYCLE (<cost>)` button beside `CAST`, **`FB`** pill on
  `G:N` + Flashback cast button in the Graveyard modal, `-` / `+` / `MAX`
  X-cost stepper with live auto-tap preview, Saga chapter pips (`I/III`) in
  `SUP:N` + chapter banner, pre-stack Additional Cost picker (creature sacrifice
  / hand discard) with atomic `CANCEL` refund, and compact active `DuelModifier`
  HUD badge. `PointerTracker` drag arbitration (`>= 12 px` threshold before
  long-press fires) enables drag-to-cast/target from hand (live hover ring +
  auto-tap preview + drop-on-hand cancel) and drag-to-attack/block (live arrow
  + combat trade preview badge) alongside intact tap and long-press controls.
  Full **Keyboard/Gamepad Duel cursoring** navigates Hand / Player Board /
  Opponent Board / Controls and modals via `UiInput`.
- Tap/hold any card to open a centered Card Inspector overlay showing equip costs,
  granted stats/keywords, and attached names; mixed-state token stacks pop a
  compact picker only when targeting/equipping needs disambiguation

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

- **v2.5:** Adds triggers (`when_deals_combat_damage`, `at_upkeep`,
  `at_end_step`, `when_cast_noncreature`, `when_gains_life`,
  `when_any_creature_dies`), keywords (`double_strike`, `prowess`,
  `cant_attack`, `cant_block`), integer `ward_cost` (opponent-only targeting
  surcharge previewed by auto-tap and `+W<N>` badges), effect primitives
  (`fight` with 2-step spell targeting, `opponent_sacrifices` with
  `PendingSacrifice`, `drain_life`, `fetch_basic_land` with `PendingLandFetch`),
  shared `preview_combat_outcomes(...)` driving `KILL` / `TRADE` / `DIES` /
  `TRMP` badges, and `create_puzzle_match(...)`.
- **v3.0:** Adds **Modal ("Choose One")** spells (`modal_options`, 2–4 labeled
  modes), **Cycling** (`cycling_cost`, instant-speed discard + mana to draw 1),
  **Flashback** (`flashback_cost`, instant/sorcery cast from graveyard that
  always exiles on resolution/counter/fizzle), **Sagas** (`saga_chapters`,
  chapter 1 on ETB, chapters 2..N after draw step before Main 1, SBA sacrifice
  after final chapter leaves the stack), **X-cost** spells (`has_x_cost` +
  `SpellEffect::use_x`), **Additional Costs** (`additional_cost`:
  `sacrifice_creature` / `discard_card` paid atomically before stack push), and
  `DuelModifier` (`none`, `pauper`, `singleton`, `turbo_mana`, `fast_start`,
  `emblem_power`, `emblem_draw`).

## 5. Save schema v6, Resume schema v2, Input Parity, Packaging, Web E2E & VFX/Transitions

- **`world::CampaignSave` (`current_save_schema_version = 6`):** Extends v5
  with `colorblind_mode` (default `false`) and `rumble_enabled` (default
  `true`). Fresh saves seed `reduce_motion` from OS
  `labrador::prefers_reduced_motion()` (explicit player toggles always win on
  reload). `sanitize_save` migrates `v1`, `v2`, `v3`, `v4`, and `v5` saves
  cleanly to v6 and seeds 3 deterministic bounties when empty.
- **`UiInput` (`game/ui_input.*`):** Combines Keyboard and all 4
  `labrador::Gamepads` slots using combined held-level edge detection, single
  `labrador::apply_deadzone(...)`, directional auto-repeat, auto-hiding focus
  rings (`InputVisualMode::pointer` vs `nav`) across **all 17 screens including
  full Duel cursoring**, and bounded gamepad rumble (`GameSession::trigger_rumble`
  / `stop_rumble`), verified with `labrador::ScriptedGamepadSource` tests.
- **`ResumeSnapshot` (`game/resume_io.*`, `resume_<pack_id>.json`,
  `current_resume_schema_version = 2`):** Isolated mid-duel and mid-Limited-run
  checkpoint (never mutates `save_<pack_id>.json`), strictly validated against
  the active pack and card/player/library invariants. Persists
  `MatchState::modifier`, `StackItem` v3.0 fields (`chosen_x`, `chosen_mode`,
  `from_flashback`), and `Permanent::saga_lore_counters`. Legacy v1 snapshots
  are safely discarded with an informational message instead of failing load.
  Cleared automatically on campaign duel completion/forfeit, on `reset_save()`,
  or on Limited run completion (and updated atomically after non-final Limited
  rounds before returning from the duel result screen). Skirmish duels skip
  resume checkpoints completely.
- **`platform_transfer` (`game/platform_transfer.*` + `game/web/shell.html`):**
  Cross-platform Save JSON export/import and clipboard/DOM paste modal for
  `MC1:...` Deck Share Codes (zero canvas soft-keyboard dependency on mobile).
- **Desktop packaging & Web E2E:** Multi-size original pixel-art Windows icon
  (`game/icons/manaclub.ico`, wired via `ICON_FILE` in `game/CMakeLists.txt`)
  plus a zero-dependency Node 22+ CDP Web E2E smoke test
  (`tools/web_e2e_smoke.mjs`) exercising the `wasm-release` PWA bundle in
  headless Chrome/Edge WebGL2 at `390x844` portrait resolution.
- **PWA offline bundle (`game/web/manifest.webmanifest`, `game/web/sw.js`,
  `cmake/stamp_sw.cmake`):** Content-hashed `CACHE_NAME`, atomic precaching,
  query-safe offline navigation fallback, and user-initiated update reload.
- **`AudioManager` (`game/audio_manager.*`):** 6 looping Ogg Vorbis BGM tracks
  (`club_bgm`, `duel_bgm`, `boss_bgm`, `cup_bgm`, `puzzle_bgm`, `victory_bgm`,
  with clean fallbacks when optional stems are omitted) plus **30 procedural
  retro SFX** synthesized into an in-memory `SoundBank` (including
  `saga_chime`, `cycling_swoosh`, `flashback_echo`, `modal_select`,
  `bounty_complete`, and `achievement_fanfare`).
- **`DuelVfxState` (`game/duel_vfx.*`) & `ScreenTransition`
  (`game/screen_transition.*`):** Manages floating numbers, pixel particle
  bursts, attack lunges, spell projectiles, **`CardFlight` arcs** (draw → hand,
  cast → stack/board, leave → `G:N`/`E:N`), **`ClashRing` combat impact
  bursts**, phase banners, damped screen shake, and **`0.15s` retro palette
  fade transitions** between overworld doors and duels (all suppressed
  automatically when `reduce_motion` is true).
- **`duel_layout` (`game/duel_layout.*`):** Pure geometry helper for portrait
  duel rectangles, creature slots, and overlapping hand fans across adaptive
  heights (`288x512`–`288x640`).
