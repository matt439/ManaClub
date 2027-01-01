# ManaClub — Milestone 8 Plan

> **Archived / Historical (Milestone 8 complete):** This document preserves
> the completed Milestone 8 baseline and is **not** the active specification.
> Current details have moved forward (for example: `.github/workflows/ci.yml`
> triggers on `[ master ]`, there are now 18 portrait UI states including
> `PackSelectState`, Save schema is `v9`, and `tools/demo_m8_audio.py` /
> `tools/generate_demo_assets.py` are shims delegating to `tools/demo_assets/`).
> See [architecture.md](architecture.md), [pack-schema.md](pack-schema.md), and
> [deployment.md](deployment.md) for current contracts.

## 1. Milestone 8 Goal & Definition of Done

**Theme:** Offline-first **Game Feel, Audio Atmosphere, Accessibility, Universal
Gamepad/Keyboard Parity, Desktop Packaging & Automated Web E2E QA** (6 waves).

### Explicit Non-Goals (Deferred)

- Online / Cloudflare backend features (Daily Challenge D1 leaderboards,
  shared deck/puzzle servers, live 2P room-code PvP via Durable Objects).
- **Planeswalkers**, **`-1/-1` counters**, and **Stun/Shield counters**.
- Deterministic **Match Replays** (`.json` step-by-step playback).
- **Card Dusting/Crafting**, 8 deck slots, or Best-of-3 sideboarding.
- Introducing `package.json` or `node_modules` into this C++ repository.

### Definition of Done (End-to-End)

1. **Duel Feel & Tactile Gestures:**
   - `PointerTracker` drag arbitration (`>= 12 px` threshold before long-press
     fires suppresses Card Inspector while keeping existing tap and long-press
     controls 100% intact).
   - Drag-to-cast / drag-to-play / drag-to-target from hand (live target
     highlight + auto-tap preview while hovering; drop back on hand to cancel).
   - Drag-to-attack & drag-to-block (live arrow + live combat trade preview
     badge before release).
   - `DuelVfxState` mini-card flight arcs (draw → hand, cast → board/stack,
     die/discard/exile/Flashback → `G:N`/`E:N`) and combat clash impact bursts.
   - Crisp `0.15s` retro palette fade transitions between overworld doors and
     duels (automatically suppressed when `reduce_motion` is enabled).
2. **Accessibility & Universal Input Parity:**
   - **Colorblind / High-Contrast Mode:** distinct geometric mana-pip shapes
     for W/U/B/R/G/Generic plus high-contrast outlines rendered centrally
     through `draw_mana_pip` and `card_renderer`.
   - OS `labrador::prefers_reduced_motion()` used as the default for
     `reduce_motion` on fresh saves (explicit player choices persist cleanly).
   - Subtle bounded gamepad rumble (`Gamepads::vibrate()`, suppressed when
     `!rumble_enabled || reduce_motion`, cleanly stopped on transitions).
   - Unified `game/ui_input.*` combining Keyboard + all 4 `Gamepads` slots with
     auto-hiding focus ring across **all 17 screens including full Duel
     cursoring** (hand, board, targets, modals), verified with
     `labrador::ScriptedGamepadSource` tests in `tests/game_tests.cpp`.
3. **Audio Atmosphere Expansion:**
   - Additive optional `pack.json` `audio` keys (`cup_bgm`, `puzzle_bgm`,
     `victory_bgm`, falling back cleanly to `duel_bgm`/`club_bgm` when omitted).
   - 3 new original ~24s mono 22050 Hz chiptune Ogg tracks in `demo`
     (`tools/demo_m8_audio.py` + `tools/generate_demo_assets.py`).
   - 6 new procedural SFX in `AudioManager` (`saga_chime`, `cycling_swoosh`,
     `flashback_echo`, `modal_select`, `bounty_complete`,
     `achievement_fanfare`).
4. **Desktop Packaging & Automated Web E2E QA:**
   - Multi-size original pixel-art Windows `.ico` (`game/icons/manaclub.ico`)
     wired via `labrador_add_game(... ICON_FILE ...)`.
   - Verified `x64-release` build + `cmake --install` desktop bundle.
   - **Zero-dependency Node 22+ CDP Web E2E smoke test**
     (`tools/web_e2e_smoke.mjs`, zero `package.json`/`node_modules`) booting
     `web-dist/manaclub/` in headless Chrome/Edge WebGL2 at `390x844` mobile
     portrait, asserting zero console/WASM errors, hidden `#status`, non-blank
     `<canvas>`, valid `manifest.webmanifest`, Service Worker registration, and
     interactive tap/key survival.
   - Fixed `.github/workflows/ci.yml` branch trigger (`master` + `milestone-8`).
5. **Compatibility & Hygiene:**
   - 100% additive backward-compatible pack schema (`schema_version: 1`).
   - **CampaignSave schema v6** (`v1/v2/v3/v4/v5 -> v6` migration).
   - Zero edits inside `external/labrador`; zero third-party franchise data in
     tracked files.
   - `x64-debug-null`, `x64-debug`, `x64-debug-null-packs`, `x64-release`
     install, and `wasm-release` + `tools/web_e2e_smoke.mjs` all green.

---

## 2. Agreed Design Decisions

| Area | Milestone 8 Decision |
|---|---|
| Scope & Pacing | 6-wave polish & platform milestone, offline-first, zero `package.json` / `node_modules`. |
| Touch & Drag Gestures | `>= 12 px` drag threshold suppressing long-press; full drag-to-cast/target + drag-to-attack/block alongside intact tap controls. |
| Card Flights & Transitions | `0.22s` mini-card flight arcs + combat clash bursts + `0.15s` retro fade transitions; all suppressed under `Reduce Motion`. |
| Colorblind & Accessibility | `colorblind_mode` geometric mana pips + high-contrast outlines, `rumble_enabled`, OS `labrador::prefers_reduced_motion()` first-launch default. |
| Universal Input Parity | `game/ui_input.*` Keyboard + 4-slot Gamepads across all 17 screens + Duel cursoring; auto-hiding focus ring; tested with `ScriptedGamepadSource`. |
| Audio Atmosphere | `cup_bgm`, `puzzle_bgm`, `victory_bgm` additive pack slots + 3 original Ogg tracks in `demo` + 6 procedural SFX. |
| Desktop Packaging | Multi-size pixel `game/icons/manaclub.ico` via `ICON_FILE` + verified `x64-release` `cmake --install`. |
| Automated Web E2E | `tools/web_e2e_smoke.mjs`, zero-dep Node 22+ native `http` + `WebSocket` CDP driving headless Chrome/Edge WebGL2 at `390x844`. |
| Compatibility & CI | Additive pack schema v1, Save v6 (`v1–v5 -> v6`), CI updated to `master` + `milestone-8`. |

---

## 3. Architecture, Schema & Boundary Rules

### Dependency Walls (Unchanged)

- **`rules/` (`ManaClubRules`)** — zero `engine/` headers.
- **`world/` (`ManaClubWorld`)** — links only `ManaClubRules`, zero `engine/`
  headers.
- **`game/` (`ManaClubPackLoader`, `ManaClubCore`, `ManaClub`)** — links upward
  cleanly.
- **Zero edits inside `external/labrador`**, explicit CMake source lists (no
  `file(GLOB)`), `/W4 /WX` + `-Wall -Wextra -Wpedantic -Werror`, `draw()`
  `const`, and strict `reject_unknown_keys(...)` on every external JSON object.

### Additive Pack Schema (v1 Backward-Compatible)

Existing external packs continue loading without edits (`schema_version: 1`):

- **`pack.json` `audio` (optional additive fields):**
  - `"cup_bgm"`: stem loaded from `audio/<stem>.ogg` for Knockout Cup /
    Limited Gauntlet screens (falls back to `duel_bgm` / `club_bgm`).
  - `"puzzle_bgm"`: stem loaded from `audio/<stem>.ogg` for Lethal Puzzles
    (falls back to `duel_bgm` / `club_bgm`).
  - `"victory_bgm"`: stem loaded from `audio/<stem>.ogg` for Victory / Hall of
    Fame screen (falls back to `club_bgm`).

### Campaign Save Schema v6 (`world/campaign.h` + `game/save_io.cpp`)

- Bump `current_save_schema_version = 6`.
- New fields:
  - `bool colorblind_mode = false;`
  - `bool rumble_enabled = true;`
- Strict `reject_unknown_keys(...)` maintained for schema versions `1`–`6`, with
  transparent `v1/v2/v3/v4/v5 -> v6` migration inside `sanitize_save(...)`.
- Fresh saves (`make_default_save` / `make_new_game_save` when initialized via
  `GameSession`) seed `reduce_motion` from `labrador::prefers_reduced_motion()`,
  while explicit saved player preferences always win on reload.

### Unified Input Policy (`game/ui_input.*`)

- Combines **Keyboard** and all **4 `labrador::Gamepads` slots** using
  **combined held-level edge detection** (matching `engine/input/gamepad.h`
  guidance so two held sources never emit double edges).
- Applies analogue stick deadzone once via `labrador::apply_deadzone(...)`.
- Tracks `InputVisualMode` (`pointer` vs `nav`) so focus rings render only
  during keyboard/gamepad navigation and hide automatically on mouse/touch.
- Routes rumble requests through `GameSession::trigger_rumble(...)` (bounded
  duration/intensity; no-op when `!rumble_enabled || reduce_motion`), calling
  `stop_vibration` on every state push/pop/exit.

### Zero-Dependency Web E2E (`tools/web_e2e_smoke.mjs`)

- Pure ESM using Node 22+ built-ins (`node:http`, `node:fs`, `node:path`,
  `node:child_process`, native global `WebSocket`).
- Automatically locates local Chrome/Edge (with `CHROME_PATH` env override) and
  launches headless WebGL2 with `--use-gl=angle --use-angle=swiftshader
  --enable-unsafe-swiftshader`.
- Always tears down both the spawned browser process and local HTTP server in a
  `finally` block even on assertion failure.

---

## 4. Phased 6-Wave Execution Plan

### Wave 1 (`M8.1`) — Save Schema v6, Additive Audio Schema, Unified Input Core & Drag Arbitration

- `world/pack.h`, `world/campaign.h`, `world/campaign.cpp`: add optional audio
  config fields (`cup_bgm`, `puzzle_bgm`, `victory_bgm`), bump Save schema to
  `v6` (`colorblind_mode`, `rumble_enabled`), migrate `v1–v5 -> v6`.
- `game/pack_loader.cpp`, `game/save_io.cpp`: parse new optional `audio` keys
  and v6 save fields with strict `reject_unknown_keys(...)`.
- `game/ui_input.h`, `game/ui_input.cpp`: unified `UiInputState`, directional
  repeat, `confirm`/`cancel`/`alt_x`/`alt_y`/`tab_prev`/`tab_next`/`start`/
  `back`, `InputVisualMode` tracking, and rumble helper.
- `game/ui_theme.h`, `game/ui_theme.cpp`: extend `PointerSnapshot` with drag
  fields (`drag_started`, `dragging`, `drag_released`, `drag_delta`) using a
  `>= 12 px` threshold before long-press fires; add `draw_focus_ring(...)`.
- `game/game_session.h`, `game/game_session.cpp`: seed `reduce_motion` from
  `labrador::prefers_reduced_motion()` on fresh saves, poll `UiInput`, expose
  `trigger_rumble` / `stop_rumble`.
- **Verification:** tests in `tests/world_tests.cpp`,
  `tests/pack_loader_tests.cpp`, and `tests/game_tests.cpp` (`v1–v5 -> v6`
  migration, `PointerTracker` drag vs long-press arbitration, `UiInput`
  combined edges & deadzone with `labrador::ScriptedGamepadSource`).

### Wave 2 (`M8.2`) — Audio Atmosphere Expansion (3 Ogg BGM Tracks + 6 Procedural SFX)

- `game/pack_assets.h`, `game/pack_assets.cpp`, `game/audio_manager.h`,
  `game/audio_manager.cpp`: add `BgmTrack::cup`, `puzzle`, `victory` with clean
  fallbacks to `duel_bgm`/`club_bgm`, plus 6 new procedural SFX
  (`saga_chime`, `cycling_swoosh`, `flashback_echo`, `modal_select`,
  `bounty_complete`, `achievement_fanfare`).
- `tools/demo_m8_audio.py`, `tools/generate_demo_assets.py`,
  `content/packs/demo/pack.json`: synthesize 3 original ~24s mono 22050 Hz
  chiptune Ogg tracks (`cup_bgm.ogg`, `puzzle_bgm.ogg`, `victory_bgm.ogg`) via
  `ffmpeg`/`libvorbis` (~100–170 KB each).
- Wire new BGM & SFX cues across `TournamentState`, `LimitedState`,
  `PuzzleState`, `VictoryState`, `DuelState`, `BountyBoardState`,
  `SkirmishState`, and `ProfileState`.
- **Verification:** confirm Ogg tracks load cleanly via `PackAssets`, audio
  settings mute/volume apply to all tracks, and `x64-debug-null` passes.

### Wave 3 (`M8.3`) — Duel Feel, Drag Gestures, Card Flights & Retro Fade Transitions

- `game/duel_vfx.h`, `game/duel_vfx.cpp`: add `CardFlight` arcs (deck → hand,
  hand → board/stack, board/hand → `G:N`/`E:N`) and `ClashRing` combat impact
  bursts (suppressed when `reduce_motion` is true).
- `game/screen_transition.h`, `game/screen_transition.cpp`: lightweight `0.15s`
  retro palette fade helper in `ManaClubCore` for overworld doors and duel
  entry/exit (suppressed when `reduce_motion` is true).
- `game/states/duel_state.h`, `game/states/duel_state.cpp`:
  - Drag-to-play/cast/target from hand (live hover ring + auto-tap mana preview
    + drop-on-hand cancel).
  - Drag-to-attack & drag-to-block (live arrow + live combat trade preview
    badge before release).
  - Subtle rumble triggers on combat clashes, lethal hits, and match victory
    (stopped on exit).
  - `CardFlight` spawns wired into `observe_match_feedback()`.
- `game/states/club_overworld_state.cpp`: crisp retro door fade transitions.
- **Verification:** `DuelVfxState` & `ScreenTransition` unit checks in
  `tests/game_tests.cpp` plus `x64-debug-null` green.

### Wave 4 (`M8.4`) — Colorblind Visuals & Full Gamepad/Keyboard Parity Across All 17 Screens

- `game/ui_theme.h`, `game/ui_theme.cpp`, `game/card_renderer.h`,
  `game/card_renderer.cpp`: session-driven `colorblind_mode` geometric mana-pip
  shapes (`W` = sun/cross, `U` = drop, `B` = diamond, `R` = triangle/flame,
  `G` = hex/leaf, generic = circle) + crisp high-contrast outlines and combat
  badge markers.
- `game/states/settings_state.h`, `game/states/settings_state.cpp`: add
  persisted `COLORBLIND` and `RUMBLE` toggles alongside `REDUCE MOTION`.
- Wire `UiInput` + auto-hiding focus ring cleanly across **all 17 screens**:
  `TitleState`, `StarterPickerState`, `ClubOverworldState`, `ClubHallState`,
  `ShopState`, `BoosterOpenState`, `DeckBuilderState`, `CardGalleryState`,
  `TournamentState`, `LimitedState`, `PuzzleState`, `BountyBoardState`,
  `SkirmishState`, `ProfileState`, `SettingsState`, `VictoryState`, and
  **`DuelState`** (zone-switching between Hand / Player Board / Opponent Board /
  Controls + modal cursoring).
- **Verification:** headless `labrador::ScriptedGamepadSource` navigation tests
  in `tests/game_tests.cpp` + `x64-debug-null` green.

### Wave 5 (`M8.5`) — Native Windows Icon, Release Install Check & Zero-Dep Node CDP Web E2E

- `tools/generate_app_icon.py` (reusing the original ManaClub emblem): generate
  multi-size (`16, 32, 48, 64, 128, 256`) pixel-art `game/icons/manaclub.ico`.
- `game/CMakeLists.txt`: pass `ICON_FILE icons/manaclub.ico` to
  `labrador_add_game(ManaClub ...)`.
- `tools/web_e2e_smoke.mjs`: zero-dependency Node 22+ CDP smoke test (local
  HTTP server, headless Chrome/Edge WebGL2, `390x844` mobile portrait viewport,
  zero console/page/WASM errors, hidden `#status`, non-blank `<canvas>`, valid
  `manifest.webmanifest`, SW registration, simulated tap & keyboard events).
- **Verification:** `x64-release` build + `cmake --install
  out/build/x64-release --prefix out/install/x64-release` AND `wasm-release`
  (`ManaClub_web_dist`, force-repacking `.data`/`.html`) +
  `node tools/web_e2e_smoke.mjs`.

### Wave 6 (`M8.6`) — Parallel Quality Audits, Full Verification Matrix, Docs & CI

- 3 parallel read-only audits:
  1. **IP Boundary & JSON Strictness:** zero franchise leaks, `external/labrador`
     untouched, `reject_unknown_keys` on every new parser, ignored local files.
  2. **Architecture, Const, Input & Rumble Safety:** zero `engine/` includes in
     `rules/` or `world/`, explicit CMake lists, `draw()` `const`, combined-level
     input edges, `stop_vibration` on transitions, `Reduce Motion` consistency.
  3. **Assets, Audio, Mobile-Web, PWA & Desktop Packaging:** PNGs `<=256`
     colors, compact Ogg sizes, `.ico` multi-size check, all 11 PWA artifacts,
     fresh `sw.js` hash, ONLY `/packs/demo/` preloaded, clean `web_e2e_smoke`.
- Remediation + full verification matrix (`x64-debug-null`, `x64-debug`,
  `x64-debug-null-packs`, `x64-release` install, `wasm-release` +
  `node tools/web_e2e_smoke.mjs`).
- Update [architecture.md](architecture.md), [pack-schema.md](pack-schema.md),
  [deployment.md](deployment.md), [../TODO.md](../TODO.md) (mark Milestone 8
  `(done)` and `M8.1`–`M8.6` `[x]`), and `.github/workflows/ci.yml`
  (`branches: [ master, milestone-8 ]`).

---

## 5. Verification & Key Pitfalls to Watch

- **Touch drag vs. long-press arbitration:** a stationary finger holding
  `>= 0.35s` must still open Card Inspector cleanly, while moving `>= 12 px`
  immediately enters drag and suppresses long-press until release.
- **Gamepad edge hygiene & rumble stop:** never OR raw `pressed()` edges across
  two held devices (track combined held level per `gamepad.h`), and always call
  `stop_vibration` on state exit/pause/error so a pad never stays stuck
  vibrating.
- **Reduce Motion consistency:** when `reduce_motion` is true (from OS
  `prefers_reduced_motion()` or user toggle), suppress card flights, clash
  bursts, screen shake, foil shimmer, screen fades, AND gamepad rumble.
- **WASM bundle size & audio quality:** keep each new mono 22050 Hz `.ogg`
  track compact (`~100–170 KB`) so total `ManaClub.data` stays lean for mobile
  networks, and remove stale `ManaClub.data` / `ManaClub.html` before rebuilding
  `ManaClub_web_dist` so `sw.js` gets a fresh content hash.
- **Headless WebGL2 cleanup in `web_e2e_smoke.mjs`:** pass SwiftShader WebGL2
  flags and always kill the spawned browser process and close the HTTP server
  inside a `finally` block even on assertion failure.
