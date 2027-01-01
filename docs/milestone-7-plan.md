# ManaClub — Milestone 7 Plan

> **Archived / Historical (Milestone 7 complete):** This document preserves
> the completed Milestone 7 plan as a historical record and is **not** the
> active specification. Current contracts have moved forward (for example:
> Save schema `v9`; Resume schema `v4`; 192 cards and 32 verified puzzles in
> `demo`; 6 headless CTest entries including `ManaClubLayerIncludeWall` and
> `ManaClubAdversarialFuzzTests`; 12 deck slots; `MC2:` share codes; 3-tab
> Profile screen; `-1/-1` and stun counters added in Milestone 11A; refactored
> `rules/internal/` sources; and `tools/demo_assets/` replacing legacy shim
> scripts). See [architecture.md](architecture.md),
> [pack-schema.md](pack-schema.md), and [deployment.md](deployment.md) for
> current contracts.

## 1. Milestone 7 Goal & Definition of Done

**Theme:** Offline-first, franchise-neutral **MTG v3.0 Rules (Modal, Cycling,
Flashback, Sagas, X-cost, Additional Costs), Achievements & Rotating Club
Bounties, Custom Skirmish / Playtester, and Special Duel Modifiers** (7 waves,
matching Milestones 5 & 6 scale).

### Explicit Non-Goals (Deferred)

- Online / Cloudflare backend features (daily server leaderboards, shared
  deck/puzzle servers, live or async 2P room-code PvP via Durable Objects).
- **Planeswalkers** (loyalty counters / attackable non-player targets).
- **`-1/-1` counters** and **Stun counters** (deferred to keep portrait tile
  signifiers clean).
- Deterministic match replay files (`.json` step-by-step playback).
- Richer traveling Rival NPC encounters / pack-defined story scripts.

### Definition of Done (End-to-End)

1. All **MTG v3.0** mechanics work end-to-end in `rules/`, lookahead AI,
   portrait `288x512` Duel UI, `resume_io`, and soak tests:
   - **Modal ("Choose One")** spells (2–3 labeled modes).
   - **Cycling** (instant-speed discard + mana payment to draw 1).
   - **Flashback** (cast from graveyard for alternate cost, then exile on
     resolution or fizzle).
   - **Sagas** (chapter enchantments advancing `I -> II -> III` pre-draw/main 1,
     sacrificing after the final chapter resolves).
   - **X-cost** spells (`X` paid as chosen generic mana via `-` / `+` / `MAX`
     stepper, feeding effect amount/deltas).
   - **Additional Costs** (sacrifice a creature or discard a card before pushing
     onto the stack).
2. **Achievements (~18 pack-agnostic medals)** and **Club Bounties (3 active
   slots, deterministic completion-based rotation + 1 free reroll per duel)**
   unlock cleanly across Campaign, Cup, Limited, Puzzles, and Skirmish, awarding
   bonus currency and displaying cleanly in `ProfileState` (Achievements tab)
   and `BountyBoardState`.
3. **Custom Skirmish & Deck Playtester (`SkirmishState`)** lets players duel
   any unlocked NPC, mirror-match, or pit their active deck against any of their
   4 custom deck slots piloted by AI (selectable AI tier + optional Duel
   Modifier). Zero base currency (no farm exploit), zero Club badge/NPC
   progress, **does** advance active Bounties & eligible Achievements.
4. **Special Duel Modifiers** (`none`, `pauper`, `singleton`, `turbo_mana`,
   `fast_start`, `emblem_power`, `emblem_draw`) are
   selectable in Skirmish, available as an opt-in **Modifier Cup** toggle in
   `TournamentState`, and optionally declarable on pack clubs (`clubs.json`
   optional `modifier` field; existing clubs remain vanilla).
5. The built-in `demo` pack expands by **~18–20 original v3.0 cards** (with
   `<=256`-color pixel art), **2 new Hub station sprites** (`station_bounties`,
   `station_skirmish`), refreshed decks, and **6 new v3.0 Lethal Duel Puzzles**
   (**18 total**, 6 Easy / 6 Medium / 6 Hard — every puzzle proven solvable by
   an automated solution-replay test in `ctest`).
6. **Hub Overworld** expands cleanly to **9 orthogonally reachable stations**
   around the central cross carpet (`BOUNTIES (1,6)`, `SKIRMISH (7,6)`).
7. **100% additive backward-compatible pack schema** (`schema_version: 1`) so
   external sibling packs load unchanged; **CampaignSave schema v5** migrates
   `v1/v2/v3/v4 -> v5` cleanly; zero changes inside `external/labrador`; zero
   third-party franchise data in tracked files; `ManaClubBalanceTool` passes
   with **0 outliers** (`25%–75%` win rate).

---

## 2. Agreed Design Decisions

| Area | Milestone 7 Decision |
|---|---|
| Scope & Pacing | Full M5/M6-scale 7-wave milestone, 100% offline-first (no online backend). |
| MTG v3.0 Core | **Modal ("Choose One")**, **Cycling**, **Flashback**, **Sagas**, **X-cost spells**, and **Additional Costs** (sacrifice a creature / discard a card). Planeswalkers, `-1/-1`, and Stun counters deferred. |
| Mobile UI Ergonomics | Centered modal option picker for "Choose One"; `CYCLE (<cost>)` button beside `CAST` for Cycling; **`FB`** pill on `G:N` graveyard button + cast from Graveyard modal for Flashback; `-` / `+` / `MAX` X-stepper modal with live auto-tap preview; Saga chapter pips (`I/III`) in `SUP:N` + brief trigger banner; pre-stack creature/hand picker with `CANCEL` refund for Additional Costs. |
| Achievements | ~18 pack-agnostic medals unlocked once per campaign with small one-time currency rewards, shown in an Achievements tab on `ProfileState` + unlock toast. |
| Club Bounties | 3 active bounty slots with **deterministic completion-based rotation + 1 free reroll after each duel** (zero wall-clock dependency; works identically offline across desktop & web). |
| Custom Skirmish / Playtester | Duel any unlocked NPC, mirror match, or active deck vs any custom deck slot piloted by AI, with selectable AI tier & Modifier. **Zero base currency** (no farm exploit), zero badge/NPC progress, **does** advance Bounties & eligible Achievements. |
| Special Duel Modifiers | Selectable in Skirmish, opt-in **Modifier Cup** toggle in `TournamentState`, and optional additive `modifier` field on clubs in `clubs.json` (vanilla by default). |
| Hub Layout | 9 symmetrically placed reachable stations (`TROPHIES`, `SHOP`, `DECK PC`, `LIMITED`, `PUZZLES`, `CUP DESK`, `CLUB MAP`, plus `BOUNTIES (1,6)` and `SKIRMISH (7,6)`). |
| Demo Pack v3.0 | ~18–20 original v3.0 cards + `<=256`-color art, 2 Hub station sprites, refreshed decks, **6 new puzzles (18 total, 6/tier)** verified in `ctest`, `ManaClubBalanceTool` verified at 0 outliers. |
| Compatibility | Additive pack schema v1 unchanged; CampaignSave schema v5 (`v1/v2/v3/v4 -> v5` migration); `resume_<pack_id>.json` extended cleanly (`resume_schema_version = 2` with safe discard on older snapshots). |

---

## 3. Architecture, Schema & Boundary Rules

### Dependency Walls (Unchanged)

- **`rules/` (`ManaClubRules`)** — zero `engine/` deps.
- **`world/` (`ManaClubWorld`)** — links only `ManaClubRules`, zero `engine/` deps.
- **`game/` (`ManaClubPackLoader`, `ManaClubCore`, `ManaClub`)** — links upward cleanly.
- **`tools/balance_sim.cpp` (`ManaClubBalanceTool`)** — headless CLI.
- **Zero edits inside `external/labrador`**, explicit CMake source lists (no
  `file(GLOB)`), `/W4 /WX` + `-Wall -Wextra -Wpedantic -Werror`, `draw()`
  `const`, and strict `reject_unknown_keys(...)` on every external JSON object.

### Additive Pack Schema (v1 Backward-Compatible)

All new fields are optional with safe defaults so existing external packs load
without edits (`schema_version: 1`):

1. **`cards.json` (optional additive fields)**
   - `has_x_cost`: `boolean` (default `false`). Allows paying chosen generic `X >= 0`
     before resolution; `effect.use_x` (or `amount` scale flag) consumes
     the chosen `X` at resolution time.
   - `cycling_cost`: `string` (mana cost, default `""`). Empty disables Cycling.
   - `flashback_cost`: `string` (mana cost, default `""`). Empty disables
     Flashback. Castable from graveyard; always exiled on resolution/fizzle.
   - `modal_options`: `object[]` (default `[]`, max 4, valid when `>= 2`). Each
     entry: `{ "label": string, "effect": SpellEffect, "effects": SpellEffect[] }`.
     Mutually exclusive with top-level spell `effect`/`effects`.
   - `additional_cost`: `object` (optional, default none):
     `{ "kind": "none" | "sacrifice_creature" | "discard_card", "count": int >= 1 }`.
   - `saga_chapters`: `object[]` (default `[]`, valid only when
     `type == "enchantment"` and `!is_aura`). Ordered list of chapter entries:
     `{ "chapter": int (1..N contiguous), "label": string, "effect": SpellEffect,
     "effects": SpellEffect[] }`. Permanent enters with 1 lore counter
     (triggers chapter 1 on ETB), gains 1 lore counter after draw step each turn
     (triggers next chapter), and sacrifices itself once the final chapter
     leaves the stack.
   - `effect.use_x`: `boolean` (default `false`). Uses the cast's `chosen_x` for
     numeric effect amount (`deal_damage`, `draw_cards`, `gain_life`,
     `add_plus_counters`, `create_tokens`, `drain_life`, `deal_damage_all`,
     `mill`, `scry`).

2. **`clubs.json` (optional additive field)**
   - Club `modifier`: optional string (`"none"` default, `"pauper"`,
     `"singleton"`, `"turbo_mana"`, `"fast_start"`, `"emblem_power"`,
     `"emblem_draw"`).

### Campaign Save Schema v5 (`world/campaign.h` + `game/save_io.cpp`)

- Bump `current_save_schema_version = 5`.
- New fields:
  - `unlocked_achievement_ids`: `string[]` (deduplicated, unknown IDs stripped).
  - `active_bounties`: array of 3 `ActiveBounty` objects
    (`{ "id", "kind", "target_value", "progress", "reward_currency", "completed" }`).
  - `bounty_rotation_seed`: `uint64` (deterministic seed driving rotation).
  - `bounty_reroll_available`: `bool` (reset to `true` after each duel).
  - `bounties_completed`: `int` (total lifetime bounties completed).
  - `skirmishes_played`: `int`.
  - `modifier_cups_won`: `int`.
- Strict `reject_unknown_keys(...)` maintained for schema versions `1`, `2`,
  `3`, `4`, and `5`, with transparent `v1/v2/v3/v4 -> v5` migration in
  `sanitize_save(...)` (initializes 3 deterministic active bounties when empty).

### Duel Modifiers (`rules/match.h` + `world/modifiers.h`)

- `enum class DuelModifier : std::uint8_t`:
  - `none` — standard rules.
  - `pauper` — deck legality check restricts non-land cards to `common`.
  - `singleton` — deck legality check caps non-basic cards at `1` copy.
  - `turbo_mana` — each player may play up to `2` lands per turn.
  - `fast_start` — both players start at `15` life.
  - `emblem_power` — all creatures get `+1/+1` (starting emblem aura).
  - `emblem_draw` — players draw `1` extra card during turn draw step (starting
    from turn 2 for player 0 / turn 1 for player 1).
- Applied cleanly inside `MatchState::modifier` so `rules/`, AI, and `resume_io`
  all honor identical rules.

### Resume Snapshot Schema v2 (`game/resume_io.*`)

- Bump `current_resume_schema_version = 2` to persist `MatchState::modifier`,
  `StackItem` v3.0 fields (`chosen_x`, `chosen_mode`, `from_flashback`), and
  `Permanent::saga_lore_counters`.
- On encountering an older `schema_version = 1` resume snapshot, safely discard
  it with a friendly toast instead of failing load (never affects
  `save_<pack_id>.json`).

### Hub 9×8 Grid Layout (`game/overworld_map.cpp`)

All **9 stations** sit symmetrically around the central cross carpet
(`(4,2..6)` and `(1..7,4)`), leaving every door and corridor clear:

- `TROPHIES` at `(4, 1)` — Profile, Badges & Achievements
- `SHOP` at `(2, 1)` — Boosters & Singles
- `DECK PC` at `(6, 1)` — Edit Decks & Stats
- `LIMITED` at `(1, 3)` — Sealed & Booster Draft
- `PUZZLES` at `(7, 3)` — Lethal Duel Puzzles
- `CUP DESK` at `(2, 5)` — 4-Round Knockout & Modifier Cup
- `CLUB MAP` at `(6, 5)` — Browse All Clubs
- `BOUNTIES` at `(1, 6)` — Rotating Club Bounties
- `SKIRMISH` at `(7, 6)` — Custom Skirmish & Playtester

Every station is orthogonally adjacent to a walkable floor/carpet tile and
BFS-verified from spawn `(4, 6)` in `ManaClubGameTests`.

---

## 4. Phased 7-Wave Execution Plan

### Wave 1 — MTG v3.0 Rules Engine, Duel Modifiers & AI (`rules/`)

- `rules/card.h`, `rules/card.cpp`:
  - `has_x_cost`, `cycling_cost`, `flashback_cost`, `ModalOption`,
    `modal_options`, `AdditionalCostKind`, `AdditionalCostDef`,
    `additional_cost`, `SagaChapterDef`, `saga_chapters`, `SpellEffect::use_x`.
  - `to_string` / `parse_*` helpers.
- `rules/match.h`, `rules/match.cpp`:
  - `DuelModifier` + `MatchState::modifier` (`turbo_mana` land limit 2,
    `fast_start` life 15, `emblem_power` +1/+1 continuous, `emblem_draw` extra
    draw).
  - `Permanent::saga_lore_counters` + chapter triggering on ETB (chapter 1) and
    after draw step before Main 1 (chapters 2..N), auto-sacrifice after final
    chapter resolves (or leaves stack).
  - `StackItem::chosen_x`, `chosen_mode`, `from_flashback`.
  - `can_cycle_card` / `cycle_card` (instant-speed priority action, pays
    `cycling_cost`, discards, draws 1, fires `when_gains_life`/`when_any` N/A).
  - `can_cast_flashback` / `cast_flashback` (casts from graveyard paying
    `flashback_cost`, exiles spell upon resolution/counter/fizzle instead of
    putting back in graveyard).
  - `max_affordable_x` + `cast_spell` / `plan_auto_tap` supporting `chosen_x`,
    `chosen_mode`, and `additional_cost` (creature sacrifice permanent ID or
    hand discard index paid before stack push).
  - Update `create_puzzle_match` & `preview_combat_outcomes` for
    `emblem_power` and `saga_lore_counters`.
- `rules/ai.h`, `rules/ai.cpp`:
  - `AiActionKind::cycle_card`, `AiActionKind::cast_flashback`.
  - Mode selection scoring for Modal spells, smart `chosen_x` sizing,
    additional-cost sacrifice/discard selection (pick weakest creature / spare
    land), Cycling when flooded or hunting answers, Flashback casting, and
    Saga/Modifier evaluation inside `evaluate_board` + lookahead.
- **Verification:** `tests/rules_tests.cpp` unit tests covering Modal, Cycling,
  Flashback (resolve + exile + counter/fizzle exile), Sagas (I/II/III + sac),
  X-cost (`X=0`, `X=max`, scaling effects), Additional Costs (sac/discard),
  every `DuelModifier`, and expanded AI soak stability.

### Wave 2 — Additive v3.0 Schema, Achievements, Bounties, Modifiers & Save v5 (`world/`, `game/`)

- `world/achievements.h`, `world/achievements.cpp`:
  - Catalog of **18 pack-agnostic achievements** (campaign, combat/telemetry,
    Cup, Modifier Cup, Limited, Puzzles, Collection, Bounties, v3.0 triggers)
    + `AchievementContext` + `evaluate_achievements(...)` returning newly
    unlocked IDs & total bonus currency.
- `world/bounties.h`, `world/bounties.cpp`:
  - `BountyKind` (mono-color win, high-life win >=15, spells cast >=5,
    creatures summoned >=5, damage dealt >=25, win with modifier, win a puzzle,
    win a skirmish, win with cycling/flashback/saga, etc.), `ActiveBounty`,
    deterministic `roll_bounty_pool` / `fill_active_bounties` /
    `evaluate_bounties_after_duel` / `reroll_bounty`.
- `world/modifiers.h`, `world/modifiers.cpp`:
  - User-facing modifier metadata (`id`, `label`, `description`, `badge_tag`)
    and `validate_deck_for_modifier(...)` enforcing `pauper` (commons only on
    non-lands) and `singleton` (max 1 copy on non-basics).
- `world/campaign.h`, `world/campaign.cpp`, `world/pack.h`, `world/pack.cpp`:
  - Save v5 fields, `v1/v2/v3/v4 -> v5` migration in `sanitize_save`.
  - Validate v3.0 card fields (`modal_options`, `cycling_cost`,
    `flashback_cost`, `additional_cost`, `saga_chapters`, `has_x_cost`, `use_x`)
    and optional `clubs.json` `modifier` in `validate_pack`.
- `game/pack_loader.cpp`: parse all new v3.0 card fields and optional club
  `modifier` with strict `reject_unknown_keys(...)`.
- `game/save_io.cpp`: v5 serialization & strict parsing for v1 / v2 / v3 / v4 /
  v5.
- **Verification:** `tests/world_tests.cpp` and `tests/pack_loader_tests.cpp`
  covering all 18 achievements, bounty rotation & reroll determinism, modifier
  deck validation (`pauper`/`singleton`), Save `v1/v2/v3/v4 -> v5` migration,
  and strict v3.0 JSON parsing / unknown-key rejection.

### Wave 3 — Demo Pack v3.0 Expansion, Pixel Art & 6 New Puzzles (`content/packs/demo/`, `tools/`)

- Expand `content/packs/demo/cards.json` with **~18–20 original v3.0 cards**
  across all 5 colors showcasing every new mechanic:
  - Modal ("Choose One") spells (at least 3–4 across colors).
  - Cycling cards (at least 4).
  - Flashback spells (at least 4).
  - Sagas (at least 3).
  - X-cost spells (at least 3).
  - Additional-cost spells (sacrifice a creature & discard a card).
- Create `tools/demo_v3_assets.py` (imported by `tools/generate_demo_assets.py`)
  to draw `<=256`-color pixel art for all new cards (`art/card_art.png` + `.json`)
  and the 2 new Hub station sprites (`station_bounties`, `station_skirmish` in
  `art/overworld.png` + `.json`). Run `python tools/generate_demo_assets.py` and
  verify `<=256` colors per PNG.
- Refresh selected Leader/Rematch decks in `content/packs/demo/decks.json` to
  showcase v3.0 cards cleanly while maintaining **0 outliers** in
  `ManaClubBalanceTool`.
- Add **6 new v3.0 Lethal Duel Puzzles** to `content/packs/demo/puzzles.json`
  (2 Easy, 2 Medium, 2 Hard — **18 total**, 6 per tier) highlighting Modal,
  Cycling, Flashback, Saga, X-cost, and Sacrifice-cost lethal lines.
- Extend the automated puzzle solution-replay test in
  `tests/pack_loader_tests.cpp` to verify **all 18/18** demo puzzles against
  `master` AI.
- **Verification:** `x64-debug-null` 5/5 + `ManaClubBalanceTool --pack content/packs/demo --games 4 --tier veteran` with **0 outliers**.

### Wave 4 — Resume v2, Duel v3.0 UI & Post-Duel Telemetry Hooks (`game/`)

- `game/resume_io.h`, `game/resume_io.cpp`:
  - Bump `current_resume_schema_version = 2`.
  - Losslessly round-trip `MatchState::modifier`, `StackItem` (`chosen_x`,
    `chosen_mode`, `from_flashback`), and `Permanent::saga_lore_counters`.
  - Cleanly discard legacy v1 resume snapshots with a friendly toast.
- `game/card_renderer.h`, `game/card_renderer.cpp`:
  - Render concise badges/hints for `MODAL`, `CYCLE <cost>`, `FLASHBACK <cost>`,
    `SAGA I-III`, `X`, and `ADD. COST: SAC/DISC`.
- `game/states/duel_state.h`, `game/states/duel_state.cpp`:
  - Support `DuelModifier` parameter & compact active-modifier HUD badge.
  - Modal ("Choose One") centered picker overlay -> targeting flow.
  - `CYCLE (<cost>)` action button beside `CAST` for cycling cards in hand.
  - `FB` pill on `G:N` graveyard button + Flashback cast button inside the
    Graveyard modal.
  - X-cost `-` / `+` / `MAX` stepper modal with live auto-tap preview.
  - Saga chapter pip (`I/III`) in `SUP:N` + brief chapter-trigger banner.
  - Pre-stack Additional Cost picker (creature sacrifice / hand discard) with
    `CANCEL` refund.
  - Extend `DuelTelemetry` passed back from Duel to report mono-color, spells
    cast, creatures summoned, cycling/flashback/saga triggers, and final life
    so Bounties & Achievements evaluate accurately.
  - Trigger Achievement unlock & Bounty completion checks cleanly on duel end
    (with toast + chiptune chime!).
- **Verification:** `resume_io` round-trip tests (v3.0 fields + v1 legacy
  discard) and `x64-debug-null` passing.

### Wave 5 — Bounty Board, Custom Skirmish, Achievements Tab, Modifier Cup & 9-Station Hub (`game/`)

- `game/states/bounty_board_state.h`, `game/states/bounty_board_state.cpp`:
  - Shows the 3 active Bounties with progress bars, currency rewards, completed
    checkmarks, lifetime total, and 1-tap `REROLL` button (when available).
- `game/states/skirmish_state.h`, `game/states/skirmish_state.cpp`:
  - Opponent picker (any unlocked NPC, Mirror Match, or any of the player's 4
    custom deck slots piloted by AI), AI tier selector (`ROOKIE` / `VETERAN` /
    `MASTER`), Duel Modifier picker (validating `pauper`/`singleton` legality
    with helpful inline status), and `START SKIRMISH` launching `DuelState`
    (zero base currency, advances Bounties & Achievements).
- `game/states/profile_state.h`, `game/states/profile_state.cpp`:
  - Add clean **`STATS`** / **`ACHIEVEMENTS`** tab bar showcasing all ~18
    achievements with locked/unlocked badges, progress hints, and rewards.
- `game/states/tournament_state.h`, `game/states/tournament_state.cpp`:
  - Add opt-in **`MODIFIER CUP`** toggle selecting a random/chosen
    `DuelModifier` for a 4-round Cup (validating player deck legality when
    `pauper`/`singleton` is active; increments `modifier_cups_won` on win).
- `game/overworld_map.h`, `game/overworld_map.cpp`,
  `game/states/club_overworld_state.cpp`:
  - Add `RoomStationKind::bounties` (`(1,6)`) and `RoomStationKind::skirmish`
    (`(7,6)`), render `station_bounties` / `station_skirmish` sprites (with
    procedural fallback), wire station interactions + quick HUD pills.
- **Verification:** `tests/game_tests.cpp` verifying **9-station Hub BFS
  reachability** from spawn `(4, 6)` + `x64-debug-null` green.

### Wave 6 — Club Modifier Opt-In, Save/Resume Polish & PWA Version Bump (`game/`, `game/web/`)

- Wire optional `clubs.json` `modifier` through `ClubHallState` /
  `ClubOverworldState` into `DuelState` (displaying a crisp badge when a club
  defines a special rule).
- Verify `SettingsState` save export/import handles Save v5 cleanly (and
  migrates v1–v4 backups transparently).
- Verify `DeckBuilderState` displays modifier-legality chips (`PAUPER OK`,
  `SINGLETON OK`) and `MC1:...` deck codes continue working cleanly with v3.0
  cards.
- Rebuild `wasm-release` (`ManaClub_web_dist`) verifying clean repack of
  `ManaClub.data` (force-relink if only JSON/assets changed!) and freshly
  stamped `sw.js` `CACHE_NAME`.

### Wave 7 — Parallel Quality Audits, Full Verification Matrix & Docs

- **Parallel read-only audits:**
  1. **IP Boundary & JSON Strictness:** zero franchise leaks, `external/labrador`
     untouched, `reject_unknown_keys` on every new parser, gitignored local files.
  2. **Architecture & Const-Correctness:** zero `engine/` includes in `rules/`
     or `world/`, explicit CMake source lists, `draw()` `const`, `resume_io`
     strictly isolated from `save_io`, no Skirmish currency farm exploit.
  3. **Mobile-Web, Assets & PWA:** all PNGs `<=256` colors, all 11 PWA artifacts
     present, `ManaClub.js` preloads ONLY `/packs/demo/`, zero canvas
     soft-keyboard reliance across new screens.
- **Remediation + Full Verification Matrix:**
  1. `x64-debug-null` build + `ctest --output-on-failure`
  2. `x64-debug` build + `ctest --output-on-failure` (D3D11 + smoke test)
  3. `x64-debug-null-packs` build + `ctest --output-on-failure` (if configured;
     never print private pack names)
  4. `ManaClubBalanceTool --pack content/packs/demo --games 4 --tier veteran`
     (**0 outliers**)
  5. `wasm-release` `--target ManaClub_web_dist` + preload & `sw.js` hash check
- Update [architecture.md](architecture.md), [pack-schema.md](pack-schema.md),
  [deployment.md](deployment.md), [../TODO.md](../TODO.md), and
  `.github/workflows/ci.yml`; commit locally on `milestone-7`.

---

## 5. Verification & Key Pitfalls to Watch

- **Flashback exile invariant:** a Flashback spell must **always** move to
  `exile` when it leaves the stack (resolved, countered, or fizzled) — never
  back to `graveyard` (no infinite recursion!).
- **Saga chapter timing & SBA:** chapter 1 fires when the Saga enters;
  subsequent chapters fire after draw step before Main 1. Do not sacrifice the
  Saga until its final chapter ability leaves the stack, so the chapter still
  resolves with a valid source permanent.
- **Additional cost cancellation:** canceling out of the creature-sacrifice or
  card-discard picker *must* leave mana pool, tapped lands, hand, and
  battlefield completely untouched (auto-undo any manual/auto taps).
- **Modifier deck legality vs. Skirmish:** when switching to `pauper` or
  `singleton`, clearly warn and block match launch if the selected deck fails
  legality rather than silently stripping cards.
- **Emscripten `.data` repack gotcha:** on asset/JSON-only edits, remove stale
  `out/build/wasm-release/game/ManaClub.data` and `ManaClub.html` before
  rebuilding `ManaClub_web_dist` so `em++` repacks the updated content and
  `ManaClub_stamp_sw` produces a fresh `CACHE_NAME`.
- **Public-repo IP boundary:** never mention external pack IDs or third-party
  franchises in tracked docs, `demo`, tests, or tools.
