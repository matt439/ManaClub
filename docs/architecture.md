# ManaClub — Architecture

## 1. Three-layer design

```mermaid
flowchart TD
    engine["LabradorEngine + LabradorMath<br/>(external/labrador)"]
    rules["ManaClubRules<br/>(rules/ — zero engine deps)"]
    world["ManaClubWorld<br/>(world/ — zero engine deps)"]
    loader["ManaClubPackLoader<br/>(game/pack_loader.*)"]
    app["ManaClub executable<br/>(game/ — 288x512 portrait UI)"]
    packs["Content packs<br/>(content/packs/demo + optional external dir)"]

    world --> rules
    loader --> world
    loader --> engine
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
  `JsonDocument` / `JsonValue`) into validated `world::PackData`.
- **`ManaClub`** is the thin Labrador application shell handling portrait
  presentation, touch/mouse/keyboard/gamepad input, audio, and saves.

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

### Clubs mode (`ClubOverworldState` + `ClubHallState` list)

- Main entry from `TitleState` (`CONTINUE`) and `StarterPickerState` is the
  walkable **`ClubOverworldState`** handheld split:
  - Top band (`256 px`): `2x` zoomed pixel room (`144x128` world px = `9x8` tiles)
    with tap-to-walk, D-pad, or keyboard navigation and door transitions.
  - Bottom band (`224 px`): flips between virtual D-pad + `A`/`B` controls and a
    9-slice dialogue box + portrait bust so thumbs never obscure the room.
  - Includes a `LIST` button that opens `ClubHallState` for quick roster browsing.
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
