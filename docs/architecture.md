# ManaClub — Architecture

## 1. Three-layer design

```mermaid
flowchart TD
    engine["LabradorEngine + LabradorMath<br/>(external/labrador)"]
    rules["ManaClubRules<br/>(rules/ — zero engine deps)"]
    world["ManaClubWorld<br/>(world/ — zero engine deps)"]
    loader["ManaClubPackLoader<br/>(game/pack_loader.* + save_io.* + resume_io.*)"]
    balance["ManaClubBalanceTool CLI<br/>(tools/balance_sim.cpp)"]
    core["ManaClubCore<br/>(audio, assets, theme, card_renderer, overworld, vfx, layout)"]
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
- **`ManaClubPackLoader`** translates checked JSON files (via Labrador's
  `JsonDocument` / `JsonValue`) into validated `world::PackData`, handles
  versioned save persistence (`save_io.*`, schema v4 with `v1/v2/v3 -> v4`
  migration), and manages isolated mid-duel / mid-run checkpoints
  (`resume_io.*`, `resume_<pack_id>.json`).
- **`ManaClubBalanceTool`** (`tools/balance_sim.cpp`) is a headless CLI that
  runs AI-vs-AI round-robin matrices across any pack's decks and reports win
  rates, average turn counts, color stats, and outlier flags.
- **`ManaClubCore`** packages reusable simulation-facing game helpers
  (`audio_manager`, `pack_assets`, `ui_theme`, `card_renderer`,
  `tutorial_script`, `overworld_map`, `duel_vfx`, `duel_layout`) so they can be
  unit-tested headlessly via `ManaClubGameTests`.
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

### Clubs mode (`ClubOverworldState` Hub + `ClubHallState` list + `TournamentState` + `LimitedState` + `PuzzleState` + `ProfileState`)

- Main entry from `TitleState` (`CONTINUE`) and `StarterPickerState` is the
  walkable **`ClubOverworldState`** handheld split, starting in the central
  **Hub Lobby** (`build_hub_room`):
  - **7 symmetrically placed, BFS-reachable Hub stations:** `SHOP` (`(2,1)`),
    `TROPHIES` (`(4,1)` → `ProfileState`), `DECK PC` (`(6,1)`), `LIMITED`
    (`(1,3)` → `LimitedState`), `PUZZLES` (`(7,3)` → `PuzzleState`), `CUP DESK`
    (`(2,5)` → `TournamentState`), and `CLUB MAP` (`(6,5)` → `ClubHallState`).
  - Top band (`256 px`): `2x` zoomed pixel room (`144x128` world px = `9x8` tiles)
    with `overworld.png` sprites, tap-to-walk, D-pad, or keyboard navigation and
    door transitions.
  - Bottom band (`224 px`): flips between virtual D-pad + `A`/`B` controls and a
    9-slice dialogue box + portrait bust (with `REMATCH ★` toggle on beaten
    Leaders/Champion) so thumbs never obscure the room.
  - Includes a `LIST` button that opens `ClubHallState` for quick roster browsing,
    plus direct quick-access HUD pills.
- **`LimitedState`** (`world/limited.*`) drives the phantom / free-entry
  **Limited Gauntlet** in both **Sealed Pool** (36 cards) and **4-Seat Booster
  Draft** (3×10-card packs vs 3 color-aware AI drafters) with unlimited basics,
  `AUTO-LANDS`, `STATS`, and a 3-round pod gauntlet awarding scaling currency +
  prize booster on 3-0.
- **`PuzzleState`** (`world/puzzle.*`) lists all **Lethal Duel Puzzles**
  grouped by Easy / Medium / Hard (all unlocked immediately, optional Hint,
  1-tap Reset, `master` AI, one-time currency reward).
- **`TournamentState`** drives the free-entry 4-round **Knockout Cup**
  (`world/tournament.*`), awarding scaling currency and a prize booster on win
  while tracking `tournaments_won` and `best_tournament_round`.
- **`ProfileState`** displays campaign record, win rate, streaks, Cup trophies,
  Limited runs/trophies/best wins, solved puzzle counts, rematch wins, duel
  telemetry, collection completion bar, and badge showcase.
- **`DeckBuilderState`** includes a visual **Stats & Curve** modal (mana curve
  0–6+, color pip breakdown, type counts), one-tap **`AUTO-LANDS`**, and
  checksummed **`MC1:...` Deck Share Code** export/import (`world/deck_code.*` +
  `platform_transfer.*`) with friendly clamp-to-owned import and summary toast.
- **`SettingsState`** exposes audio controls plus persisted `DISPLAY` filter
  (`OFF` / `HANDHELD LCD` / `RETRO CRT` via `PostFxController` +
  `game/shaders/handheld_lcd.hlsl`, synced strictly inside `update()`),
  `REDUCE MOTION`, **`AI SPEED`** (`NORMAL` / `FAST`), **In-App Pack Switcher**
  (shown when 2+ staged packs exist and outside mid-duel settings), and Save
  JSON backup **`EXPORT SAVE` / `IMPORT SAVE`**.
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

## 5. Save schema v4, Resume I/O, Transfer, PWA & Duel VFX/Layout

- **`world::CampaignSave` (`current_save_schema_version = 4`):** Extends v3
  with `ai_speed` (`normal`/`fast`), `solved_puzzle_ids`,
  `limited_runs_completed`, `limited_trophies`, and `best_limited_wins`.
  `sanitize_save` migrates `v1`, `v2`, and `v3` saves cleanly to v4.
- **`ResumeSnapshot` (`game/resume_io.*`, `resume_<pack_id>.json`):** Isolated
  mid-duel and mid-Limited-run checkpoint (never mutates `save_<pack_id>.json`),
  strictly validated against the active pack and card/player/library invariants.
  Cleared automatically on campaign duel completion/forfeit, on `reset_save()`,
  or on Limited run completion (and updated atomically after non-final Limited
  rounds before returning from the duel result screen).
- **`platform_transfer` (`game/platform_transfer.*` + `game/web/shell.html`):**
  Cross-platform Save JSON export/import and clipboard/DOM paste modal for
  `MC1:...` Deck Share Codes (zero canvas soft-keyboard dependency on mobile).
- **PWA offline bundle (`game/web/manifest.webmanifest`, `game/web/sw.js`,
  `cmake/stamp_sw.cmake`):** Content-hashed `CACHE_NAME`, atomic precaching,
  query-safe offline navigation fallback, and user-initiated update reload.
- **`AudioManager` (`game/audio_manager.*`):** Procedural retro SFX memory bank
  plus multi-note chiptune jingles for victory, defeat, badge earned, puzzle
  solved, and Limited trophy.
- **`DuelVfxState` (`game/duel_vfx.*`):** Manages floating numbers, pixel
  particle bursts, attack lunges, spell projectiles, phase banners, and damped
  screen shake (suppressed automatically when `reduce_motion` is true).
- **`duel_layout` (`game/duel_layout.*`):** Pure geometry helper for portrait
  duel rectangles, creature slots, and overlapping hand fans across adaptive
  heights (`288x512`–`288x640`).
