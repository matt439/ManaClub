# ManaClub — Milestone 6 Plan

> **Archived / Historical (Milestone 6 complete):** This document preserves
> the completed Milestone 6 plan as a historical record and is **not** the
> active specification. Current contracts have moved forward (for example:
> `demo` pack now ships 192 cards, 37 decks, and 32 puzzles; Save schema `v9`;
> Resume schema `v4` split across `resume_io.cpp`, `resume_io_match.cpp`, and
> `resume_io_context.cpp`; `MC2:` share codes; 9 Hub stations; refactored
> `rules/internal/` sources; cross-platform clipboard support in
> `platform_transfer.cpp`; and strict-CSP externalization of `shell.js` and
> `shell.css` in `game/web/shell.html` with lazy BGM `.ogg` staging). See
> [architecture.md](architecture.md), [pack-schema.md](pack-schema.md), and
> [deployment.md](deployment.md) for current contracts.

## 1. Milestone 6 Goal & Definition of Done

**Theme:** Offline-first, franchise-neutral **MTG v2.5 Rules, Limited Gauntlet &
Lethal Puzzles, Pack Tooling, and Mobile-Web Resilience** (7 waves, matching
Milestone 5 scale).

### Explicit Non-Goals (Deferred)

- Online / Cloudflare backend social features (daily server leaderboards,
  ghost-deck servers, live or async PvP).
- Major new permanent types (**Planeswalkers**, **Sagas**).
- Modal choices ("Choose One"), **Cycling**, and **Flashback**.
- Paid Keeper Limited economy (Milestone 6 Limited Gauntlet is phantom / free
  entry).

### Definition of Done (End-to-End)

1. All **MTG v2.5** mechanics (`when_deals_combat_damage`, `at_upkeep`,
   `at_end_step`, `when_cast_noncreature`, `when_gains_life`,
   `when_any_creature_dies`; `double_strike`, `ward_cost`, `prowess`,
   `cant_attack`, `cant_block`, `fight`, `opponent_sacrifices`, `drain_life`,
   `fetch_basic_land`) work end-to-end in `rules/`, AI lookahead, portrait Duel
   UI, and soak tests.
2. The built-in `demo` pack expands by ~20–25 original cards (with `<=256`-color
   pixel art), refreshed Leader/Rematch decks, and **12 crafted Lethal Duel
   Puzzles** in `content/packs/demo/puzzles.json` (each proven solvable by an
   automated solution-replay test in `ctest`).
3. **Limited Gauntlet** (both **Sealed Pool** and **4-Seat Booster Draft** vs 3
   color-aware AI drafters; phantom / free entry; `min_deck_size` deckbuilding
   with unlimited basics + `AUTO-LANDS`; 3-round pod gauntlet for currency &
   prize boosters) and **Lethal Duel Puzzles** (Easy / Medium / Hard, all
   unlocked, optional Hint, 1-tap Reset, one-time currency reward) are playable
   from an expanded **7-station Hub Overworld** and tracked on `ProfileState`.
4. **In-App Pack Switcher** (shown when 2+ packs are staged, per-pack saves
   isolated) and **Headless Balance & Meta Simulator CLI**
   (`ManaClubBalanceTool`) work across `demo` and any external pack.
5. **Mobile-Web Resilience & Polish:** isolated mid-duel & mid-Limited-run
   autosave/resume (`resume_<pack_id>.json` with Title `RESUME` / `DISCARD`
   prompt), Save JSON Backup & checksummed `MC1:...` Deck Share Codes (Web
   DOM/file/clipboard bridge in `shell.html` + Desktop clipboard/backups,
   friendly clamp-to-owned import), **PWA Offline Support**
   (`manifest.webmanifest`, pixel app icons, versioned `sw.js` via
   `labrador_bundle_web(... EXTRA_FILES ...)`), combat lethality/trade preview
   badges, `AI Speed` (`Normal` / `Fast`) setting, and multi-note procedural
   chiptune jingles.
6. **100% additive backward-compatible pack schema** (`schema_version: 1`) so
   external sibling packs load unchanged; **CampaignSave schema v4** migrates
   `v1/v2/v3 -> v4` cleanly; zero changes inside `external/labrador`; zero
   third-party franchise data in tracked files.

---

## 2. Agreed Design Decisions

| Area | Milestone 6 Decision |
|---|---|
| Scope & Pacing | Full M5-scale 7-wave milestone, 100% offline-first (no online backend). |
| MTG v2.5 Triggers | `when_deals_combat_damage`, `at_upkeep`, `at_end_step`, `when_cast_noncreature`, `when_gains_life`, `when_any_creature_dies`. |
| MTG v2.5 Combat / Aura / Color-Pie | `double_strike`, `prowess`, `cant_attack`, `cant_block`, integer `ward_cost` (enforced as additional generic targeting cost for opponents, previewed by auto-tap), `fight` (1-target on creature trigger/ability; 2-step friendly → enemy targeting on spells), `opponent_sacrifices` (Edict with `PendingSacrifice` when opponent has 2+ creatures), `drain_life`, `fetch_basic_land` (tapped onto battlefield via compact `PendingLandFetch` color-pip picker). |
| Limited Gauntlet | Both **Sealed** (36-card pool) and **4-seat Booster Draft** (3×10-card packs vs 3 color-aware AI drafters), **Phantom / Free Entry**, `min_deck_size` deck with unlimited basics + `AUTO-LANDS`, 3-round Gauntlet vs AI-built limited decks for scaling currency + prize booster on 3-0. |
| Lethal Duel Puzzles | Optional additive `puzzles.json`; all puzzles unlocked immediately and grouped by Easy / Medium / Hard; ~12 crafted `demo` puzzles showcasing v2.5 mechanics; on-demand Hint button; 1-tap Reset; `master` AI; one-time currency reward; Profile count; deterministic solution tests in `ctest`. |
| Pack Tooling & Demo Pack | ~20–25 new original `demo` cards + pixel art + refreshed Leader/Rematch decks; In-App Pack Switcher when `>= 2` staged packs exist; Headless Balance & Meta Simulator CLI (`ManaClubBalanceTool`) for AI-vs-AI round-robin matrices. |
| Mid-Duel & Mid-Run Resume | Dedicated `resume_<pack_id>.json` (strictly isolated from `save_<pack_id>.json`), auto-checkpointed on human actions/phase boundaries and Limited draft picks/stages; Title `RESUME DUEL` / `RESUME RUN` + `DISCARD` prompt; graceful discard with toast on pack mismatch/corruption. |
| Save Backup & Deck Share Codes | Web JS/DOM bridge in `shell.html` (`.json` Blob download/upload + Clipboard/DOM paste box, zero canvas soft-keyboard dependency); Desktop native clipboard + `user_save_directory()/backups/`; checksummed `MC1:...` Deck Share Codes with friendly clamp-to-owned import and summary toast. |
| PWA Offline & Duel Polish | `manifest.webmanifest`, pixel icons (`192` / `512` / `apple-touch-icon`), versioned `sw.js` bundled via `labrador_bundle_web(... EXTRA_FILES ...)`; combat lethality/trade preview badges; `AI Speed` (`Normal` / `Fast`) setting; multi-note procedural chiptune jingles. |
| Hub & Compatibility | 7 symmetrically placed reachable Hub stations (`TROPHIES`, `SHOP`, `DECK PC`, `LIMITED`, `PUZZLES`, `CUP DESK`, `CLUB MAP`); additive pack schema v1 unchanged; CampaignSave schema v4 (`v1/v2/v3 -> v4` migration). |

---

## 3. Architecture, Schema & Boundary Rules

### Dependency Walls (Unchanged)

```mermaid
flowchart TD
    engine["LabradorEngine + LabradorMath<br/>(external/labrador)"]
    rules["ManaClubRules<br/>(rules/ — zero engine deps)"]
    world["ManaClubWorld<br/>(world/ — zero engine deps)"]
    loader["ManaClubPackLoader<br/>(game/pack_loader.* + save_io.* + resume_io.*)"]
    balance["ManaClubBalanceTool CLI<br/>(tools/balance_sim.cpp)"]
    core["ManaClubCore<br/>(audio, assets, theme, card_renderer, overworld, vfx, layout)"]
    app["ManaClub executable<br/>(game/ — 288x512 portrait UI + platform_transfer + post_fx)"]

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
```

- **`rules/` and `world/`** remain completely free of `engine/` headers and
  testable headlessly in milliseconds via `ctest`.
- **No edits in `external/labrador`:** PWA assets ship through the existing
  `labrador_bundle_web(... EXTRA_FILES ...)` parameter in `game/CMakeLists.txt`;
  clipboard/file transfer lives in `game/platform_transfer.*` and
  `game/web/shell.html`.
- **Explicit source lists:** every new `.cpp` is listed explicitly in its
  owning `CMakeLists.txt` (no `file(GLOB)`).
- **Strict validation:** every external JSON object (including `puzzles.json`,
  `save_<pack_id>.json`, and `resume_<pack_id>.json`) uses
  `reject_unknown_keys(...)` and throws loud errors naming the file, field, and
  offending ID.

### Additive Pack Schema (v1 Backward-Compatible)

Existing external packs continue loading without edits (`schema_version: 1`):

1. **`cards.json` (optional additive fields & enum values)**
   - `ward_cost`: optional integer `>= 0` (default `0`). Enforced as an
     additional generic mana cost when an *opponent* targets this permanent.
   - New `keywords`: `"double_strike"`, `"prowess"`, `"cant_attack"`,
     `"cant_block"` (also valid in Aura/Equipment `grants_keywords`).
   - New `triggers[].event`: `"when_deals_combat_damage"`, `"at_upkeep"`,
     `"at_end_step"`, `"when_cast_noncreature"`, `"when_gains_life"`,
     `"when_any_creature_dies"`.
   - New `effect.kind`: `"fight"`, `"opponent_sacrifices"`, `"drain_life"`,
     `"fetch_basic_land"`.
2. **`puzzles.json` (optional file)**
   - Root object: `{ "puzzles": [ ... ] }`.
   - Each puzzle object:
     - `id`, `title`, `difficulty` (`"easy"` | `"medium"` | `"hard"`),
       `description`, `hint`, `reward_currency` (`>= 0`), `turn_limit` (`>= 1`),
       `starting_phase`, `opponent_ai_tier` (`"rookie"` | `"veteran"` |
       `"master"`),
     - `player` & `opponent`: `{ "life", "hand", "battlefield", "graveyard",
       "library" }` (battlefield entries describe card ID, tapped/sick flags,
       `+1/+1` counters, damage, and optional attachments).
   - Validated with `reject_unknown_keys(...)` and `world::validate_pack(...)`.

### Campaign Save Schema v4 (`world/campaign.h` + `game/save_io.cpp`)

- Bump `current_save_schema_version = 4`.
- New fields:
  - `ai_speed`: `"normal"` (default) or `"fast"`.
  - `solved_puzzle_ids`: `string[]` (deduplicated, unknown IDs stripped).
  - `limited_runs_completed`: `int` (default `0`).
  - `limited_trophies`: `int` (default `0`).
  - `best_limited_wins`: `int` (default `0`).
- Strict `reject_unknown_keys(...)` paths maintained for schema versions `1`,
  `2`, `3`, and `4`, with transparent `v1/v2/v3 -> v4` migration inside
  `sanitize_save(...)`.

### Resume Snapshot Schema (`game/resume_io.*`, `resume_<pack_id>.json`)

- Separate versioned file (`resume_schema_version = 1`) written beside the
  campaign save in `user_save_directory("ManaClub")` — never touches
  `save_<pack_id>.json`.
- Holds optional `active_duel` (full `rules::MatchState` plus duel mode,
  club/NPC/puzzle/limited context, `ai_tier`, `boss_bgm`, `rematch_mode`, and
  seed) and/or `active_limited_run` (`world::LimitedRunState`: format, pod
  packs, current seat picks, built deck, round index, and AI pod decks).
- Validates `pack_id` and every card/NPC/club/booster ID against the active
  pack on load; discards cleanly with a user-facing toast on mismatch or
  corruption.

### Deck Share Code Format (`world/deck_code.*`)

- Pure C++ encoder/decoder in `ManaClubWorld`:
  `MC1:<pack_id>:<base64url_payload>:<crc32_hex>`
- Payload encodes deterministic sorted `(card_index, count)` pairs relative to
  the pack's card catalog ordering.
- Rejects malformed syntax, mismatched `pack_id`, or bad CRC32 checksum.
- On import, `import_deck_code_clamped(...)` clamps non-basic counts to owned
  collection copies and returns a concise summary (imported count, clamped
  cards, missing cards) for a toast.

### Hub 9×8 Grid Layout (`game/overworld_map.cpp`)

Expand the central Hub Lobby symmetrically to **7 reachable stations** around
the cross carpet (`(4,2..6)` and `(1..7,4)`):

- `TROPHIES` at `(4, 1)` — Profile & Badges
- `SHOP` at `(2, 1)` — Boosters & Singles
- `DECK PC` at `(6, 1)` — Edit Decks & Stats
- `LIMITED` at `(1, 3)` — Sealed & Booster Draft
- `PUZZLES` at `(7, 3)` — Lethal Duel Puzzles
- `CUP DESK` at `(2, 5)` — 4-Round Knockout
- `CLUB MAP` at `(6, 5)` — Browse All Clubs

Every station is orthogonally adjacent to a walkable floor/carpet tile and
BFS-verified from spawn `(4, 6)` in `ManaClubGameTests`.

---

## 4. Phased 7-Wave Execution Plan

### Wave 1 — MTG v2.5 Rules Engine, Lookahead AI & Puzzle Match Builder (`rules/`)

- `rules/card.h`, `rules/card.cpp`: add `ward_cost`, keywords (`double_strike`,
  `prowess`, `cant_attack`, `cant_block`), trigger events
  (`when_deals_combat_damage`, `at_upkeep`, `at_end_step`,
  `when_cast_noncreature`, `when_gains_life`, `when_any_creature_dies`), and
  effect kinds (`fight`, `opponent_sacrifices`, `drain_life`,
  `fetch_basic_land`).
- `rules/match.h`, `rules/match.cpp`:
  - `Phase::upkeep` (or pre-draw upkeep trigger window — verify smart auto-pass
    and zero regressions in existing turn-phase tests).
  - `StackItem::secondary_target` for 2-target spell `fight`.
  - `PendingSacrifice` (Edict prompt when opponent controls 2+ creatures;
    auto-sacrifices the lone creature when opponent controls exactly 1).
  - `PendingLandFetch` (tapped basic land from library via chosen basic color).
  - `effective_ward_cost` integrated into `can_cast_card`, `plan_auto_tap`,
    `cast_spell`, and `activate_ability` (applies only when an opponent targets
    a warded permanent).
  - `double_strike` two-step combat damage (first-strike step + regular step).
  - `prowess` and `when_cast_noncreature` cast hooks,
    `when_deals_combat_damage`, `when_gains_life`, `when_any_creature_dies`,
    `at_upkeep`, and `at_end_step`.
  - `cant_attack` / `cant_block` enforcement (including via Aura
    `grants_keywords`).
  - `create_puzzle_match(...)` deterministic fixed-board constructor.
  - `preview_combat_outcomes(...)` shared helper so Duel UI and AI use exact
    combat math (including first/double strike, deathtouch, trample, and
    indestructible).
- `rules/ai.h`, `rules/ai.cpp`: decisions for `PendingSacrifice` and
  `PendingLandFetch`, Ward-aware targeting/costing, 2-target `fight`
  evaluation, and `double_strike` / `prowess` / Pacify scoring in
  `evaluate_board` + 1-ply lookahead.
- **Verification:** `tests/rules_tests.cpp` unit tests covering every v2.5
  mechanic, interaction edge case, combat preview accuracy, and expanded
  deterministic AI soak test.

### Wave 2 — Additive Pack Schema, Limited Engine, Deck Codes, Save v4 & Balance CLI (`world/`, `game/`, `tools/`)

- `world/puzzle.h`, `world/puzzle.cpp`: `PuzzleDef`, `PuzzlePermanentSetup`,
  `PuzzleSideSetup`, and validation hooks.
- `world/limited.h`, `world/limited.cpp`: `LimitedFormat` (`sealed` / `draft`),
  `LimitedRunState`, deterministic pack generation (supports pack boosters or
  fallback), 4-seat color-aware AI drafters, AI limited deckbuilder, and 3-round
  gauntlet progression & rewards.
- `world/deck_code.h`, `world/deck_code.cpp`: `encode_deck_code`,
  `decode_deck_code` (CRC32 checksum), and `import_deck_code_clamped(...)`.
- `world/campaign.h`, `world/campaign.cpp`, `world/pack.h`, `world/pack.cpp`:
  Save v4 fields (`AiSpeed`, `solved_puzzle_ids`, Limited stats),
  `v1/v2/v3 -> v4` migration in `sanitize_save`, and v2.5 card + puzzle
  validation in `validate_pack`.
- `game/pack_loader.h`, `game/pack_loader.cpp`: parse v2.5 card fields &
  optional `puzzles.json`; add `discover_staged_packs(content_root)`.
- `game/save_io.cpp`: v4 serialization and strict parsing for v1 / v2 / v3 / v4.
- `tools/balance_sim.cpp` (registered as `ManaClubBalanceTool` in
  `CMakeLists.txt` / `tools/CMakeLists.txt`, explicit source list, headless):
  CLI running AI-vs-AI round-robin across any pack's decks with win-rate matrix,
  average turn count, color stats, and outlier flags.
- **Verification:** `tests/world_tests.cpp` and `tests/pack_loader_tests.cpp`
  covering puzzles, Sealed/Draft determinism, deck codes, Save v1/v2/v3 → v4
  migration, and multi-pack discovery.

### Wave 3 — Demo Pack v2.5 Expansion, 12 Crafted Puzzles & Pixel Art (`content/packs/demo/`, `tools/`)

- Expand `content/packs/demo/cards.json` by ~20–25 original cards across all 5
  colors showcasing every v2.5 trigger & primitive (zero third-party IP).
- Generate `<=256`-color PNG art frames for new cards and the 2 new Hub stations
  (`limited`, `puzzles`) in `art/card_art.png` and `art/overworld.png` via the
  reproducible Python asset pipeline (`tools/`).
- Refresh Leader and Rematch decks in `content/packs/demo/decks.json` to
  showcase new v2.5 archetypes cleanly.
- Author **12 Lethal Duel Puzzles** in `content/packs/demo/puzzles.json` (4 Easy,
  4 Medium, 4 Hard) covering v2.5 interactions.
- **Verification:** automated deterministic solution-replay test for all 12 demo
  puzzles in `tests/`, plus a `ManaClubBalanceTool` run against `demo` to tune
  deck balance.

### Wave 4 — Mid-Duel/Mid-Run Serialization, Duel v2.5 UX & Chiptune Jingles (`game/`)

- `game/resume_io.h`, `game/resume_io.cpp`: lossless JSON round-trip for
  `rules::MatchState`, duel context, and `world::LimitedRunState` stored in
  `resume_<pack_id>.json` with strict pack-ID/card-ID validation & safe discard.
- `game/states/duel_state.h`, `game/states/duel_state.cpp`,
  `game/card_renderer.cpp`:
  - Ward cost display & auto-tap preview.
  - 2-step `fight` targeting prompt.
  - `PendingSacrifice` board picker and `PendingLandFetch` color-pip picker
    modal.
  - Combat lethality/trade preview badges (`KILL` / `TRADE` / `DIES` / `TRMP`)
    driven by `rules::preview_combat_outcomes(...)`.
  - Puzzle HUD (`WIN IN N`, `HINT`, 1-tap `RESET`).
  - `ai_speed` pacing (`Normal` / `Fast`).
  - Automatic `resume_io` checkpoint writes on human actions & phase
    transitions (deleted on duel completion/forfeit).
- `game/audio_manager.h`, `game/audio_manager.cpp`: multi-note procedural
  chiptune jingles for victory, defeat, badge earned, puzzle solved, and Limited
  trophy.
- **Verification:** headless serialization round-trip checks + Duel build &
  smoke test under `x64-debug`.

### Wave 5 — Limited Gauntlet UI, Lethal Puzzles UI, 7-Station Hub & In-App Pack Switcher (`game/`)

- `game/states/limited_state.h`, `game/states/limited_state.cpp`: Sealed vs
  Draft launcher, portrait 1-of-K draft pick view with card inspector & picked
  pool curve strip, limited deckbuilder (unlimited basics, `STATS`, `AUTO-LANDS`),
  3-round Gauntlet bracket & rewards, wired to `resume_io` checkpoints.
- `game/states/puzzle_state.h`, `game/states/puzzle_state.cpp`: tier-grouped
  (Easy / Medium / Hard) puzzle browser with solved badges, currency reward
  badges, and direct Duel launch.
- `game/overworld_map.h`, `game/overworld_map.cpp`,
  `game/states/club_overworld_state.cpp`: 7-station Hub layout + quick-access
  HUD pills.
- `game/game_session.h`, `game/game_session.cpp`, `game/states/title_state.cpp`,
  `game/states/settings_state.cpp`, `game/states/profile_state.cpp`: In-App Pack
  Switcher (`switch_pack(pack_id)` when `>= 2` staged packs exist), Title
  `RESUME DUEL` / `RESUME RUN` + `DISCARD` banner, `AI Speed` setting, and
  Profile stats for Puzzles & Limited trophies.
- **Verification:** `ManaClubGameTests` coverage for 7-station BFS reachability
  and pack switching, plus desktop UI walkthrough.

### Wave 6 — Save Backup, Deck Share Codes & PWA Offline Packaging (`game/`, `game/web/`)

- `game/platform_transfer.h`, `game/platform_transfer.cpp`: platform abstraction
  for clipboard text copy/paste and Save JSON export/import (Emscripten JS
  bridge on Web; Win32 clipboard + `user_save_directory()/backups/` on Desktop;
  clean no-op/stub on null test backend).
- `game/web/shell.html`: minimal accessible DOM overlay for Save `.json`
  download/upload & Deck Share Code copy/paste modal (no canvas soft-keyboard
  reliance), plus PWA `<link rel="manifest">`, `apple-touch-icon`, Service
  Worker registration, and non-intrusive update banner.
- `game/states/settings_state.cpp`, `game/states/deck_builder_state.cpp`: wire
  `EXPORT SAVE` / `IMPORT SAVE` and `EXPORT CODE` / `IMPORT CODE` (clamp to
  owned with summary toast).
- `game/web/manifest.webmanifest`, `game/web/sw.js`, `game/web/icons/`
  (`icon-192.png`, `icon-512.png`, `apple-touch-icon.png` — generated
  `<=256`-color pixel art), wired via `labrador_bundle_web(... EXTRA_FILES ...)`
  in `game/CMakeLists.txt`.
- **Verification:** `wasm-release` build + `ManaClub_web_dist` artifact &
  Service Worker inspection.

### Wave 7 — Full Verification Matrix, Balance Audit, Docs & Web Release

- Expand `ManaClubGameTests` (7-station Hub BFS reachability, `resume_io`
  round-trip & corruption recovery, combat preview badges, deck code clamp
  behavior, multi-pack switcher).
- Run full preset test matrix (`x64-debug-null`, `x64-debug`,
  `x64-debug-null-packs` / `x64-debug-packs` if configured, `wasm-release` +
  `ManaClub_web_dist` PWA bundle inspection).
- Update [architecture.md](architecture.md), [pack-schema.md](pack-schema.md),
  [deployment.md](deployment.md), [../TODO.md](../TODO.md), and
  `.github/workflows/ci.yml` as needed; verify live PWA & mobile Safari/Chrome
  QA.

---

## 5. Verification & Key Pitfalls to Watch

- **`Phase::upkeep` compatibility:** ensure smart auto-pass skips empty upkeeps
  automatically and audit existing `rules_tests.cpp` expectations before
  introducing a new phase enum vs. a pre-draw upkeep hook.
- **2-step Fight & Ward interactions:** verify Ward applies only when an
  *opponent* targets the warded permanent (not self-buffs or your own Fight
  creature), and ensure `plan_auto_tap` + manual mana tap undo handle
  `cost + ward_cost` identically.
- **Resume snapshot safety:** `resume_<pack_id>.json` must remain strictly
  separate from `save_<pack_id>.json`, be deleted immediately upon duel/run
  completion or forfeit, and never crash if a pack update removes or renames a
  card ID.
- **PWA Service Worker cache invalidation:** version the cache name with the
  build/asset version and never serve stale `ManaClub.wasm` paired with a newer
  `ManaClub.js` or `ManaClub.data` (atomic precache of all 4 release
  artifacts).
- **Public-repo IP boundary:** never mention external pack IDs or third-party
  franchises in tracked docs, `ManaClubBalanceTool` defaults, `demo`, or PWA
  assets.
