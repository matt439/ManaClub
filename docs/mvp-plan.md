# ManaClub — MVP Plan

> **Archived / Superseded (Milestone 3 complete):** This document preserves
> the historical Milestone 3 MVP plan for reference only; it is **not** the
> current specification. Most items listed under "Deferred to Post-MVP" have
> since shipped, and counts, architecture layers, Save schema version (`v2` ->
> `v9`), canvas sizing (`288x512` baseline -> adaptive `288x512`–`288x640`),
> deck slot count (`4` -> `12`), `rules/` file layout, and `shell.html` notes
> have been superseded. For current contracts, see
> [../README.md](../README.md), [architecture.md](architecture.md),
> [pack-schema.md](pack-schema.md), and [deployment.md](deployment.md).

## 1. MVP Goal & Definition of Done

Deliver a complete, playable, franchise-neutral **MTG-style Club RPG** loop on
**desktop (Windows / Direct3D 11)** and **mobile web (Emscripten / WebGL2 + Web
Audio)** inside the exact **`288x512` portrait** virtual canvas.

### End-to-End Player Loop

1. Open ManaClub to a polished **Title Screen** (`Continue` / `New Game` / `Settings`).
2. Start a **New Game** by choosing **1 starter deck** to seed the personal card collection and Deck Slot 0.
3. Navigate the upgraded **Club Hall** to inspect unlocked clubs, badge progress, NPC portraits, and dialogue.
4. Duel club members to earn currency, first-win bonus boosters, and unlock each club's **Leader**.
5. Defeat each club's **Leader** to earn its **Badge** and unlock higher-tier clubs.
6. Spend currency in the **Booster Shop** and open themed packs with rarity reveals and excess-copy currency refunds.
7. Build and tune up to **4 custom decks** in the touch-friendly **Deckbuilder** (unlimited basic lands, retro on-screen letter picker).
8. Earn the required badges to unlock the **Champion Club**, defeat the **Final Champion**, view the **Victory / Hall of Fame** screen, and continue post-game play.

### Deferred to Post-MVP

- Walkable `2x` pixel Club overworld rooms (tilemaps, tap-to-walk pathing, bottom-half virtual D-pad).
- Scripted step-by-step tutorial duel rail.
- Singles / crafting card shop.
- MTG expansion ladder beyond v1.1 (Artifacts & Equipment, Enchantments / Auras, Exile zone, Counterspells, multi-color / non-basic lands).
- Optional HLSL LCD / foil post-processing shader.
- Live public web hosting and deployment automation (handled separately from the production-ready local `wasm-release` bundle).

---

## 2. Agreed Design Decisions

| Area | MVP Decision |
|---|---|
| Navigation | Upgraded menu-driven Club Hall with progression map, badge gating, NPC portraits, and fast one-thumb mobile UX (no walkable rooms yet). |
| MTG Rules | Existing v1.0 + **v1.1** (`when_enters` / `when_dies` triggered abilities and `+1/+1` counters). |
| Collection & Decks | Classic TCG Club RPG: pick 1 starter deck on New Game, unlimited basic lands, 4 editable custom deck slots (retro on-screen letter picker + preset names). |
| Economy | Pack-defined themed boosters in a Shop + first-win/badge bonus boosters; copies beyond `max_copies_per_card` auto-convert to bonus currency. |
| Progression | Badge-gated clubs; beat a club's regular members to unlock its Leader for the badge; earn required badges to unlock the Champion Club and Hall of Fame (with post-game play). |
| Visuals | Pack-driven PNG art support (card art, NPC portraits, club badges) with procedural fallback, plus original 256-color pixel-art PNGs in `demo`. |
| Audio | Built-in procedural retro chiptune SFX + optional pack Ogg Vorbis BGM hooks + mute/volume controls + Web Audio first-tap unlock, plus 2 synthesized Ogg tracks in `demo`. |
| Pack Schema | Backward-compatible **additive** schema: all new fields/files are optional with clean defaults so existing v1 external packs continue loading and passing `ManaClubPackLoaderTests`. |
| Built-in `demo` Pack | ~40 cards across Common / Uncommon / Rare (with triggers and `+1/+1` counters), 3 starter decks, 3 themed boosters, 3 regular clubs + 1 Champion Club (~10 NPCs total). |
| UX & Polish | Title screen, Starter Picker, Settings / Audio / Reset Save, Graveyard viewer, Action/Trigger log, `?` Rules/Keywords quick-reference sheet, lightweight duel & booster-reveal animations. |
| Mobile Web Bar | Production-ready local `wasm-release` bundle, polished `shell.html`, Web Audio first-tap unlock, IDBFS save persistence, and real-phone LAN Wi-Fi QA (iOS Safari + Android Chrome). |

---

## 3. Architecture & Additive Schema Design

### Dependency Walls (Unchanged)

```text
rules/ (ManaClubRules)         — zero engine deps (labrador_settings only)
  ▲
world/ (ManaClubWorld)         — links ManaClubRules, zero engine deps
  ▲
game/  (ManaClubPackLoader)    — links ManaClubWorld + LabradorEngine
  ▲
game/  (ManaClub executable)   — portrait UI, states, run_app(), WebGL2 shell
```

- All new simulation mechanics (triggers, `+1/+1` counters, AI decisions) live in `rules/` with zero engine headers.
- All new campaign/progression logic (boosters, collection, custom deck legality, club/leader/champion unlocks) lives in `world/` with zero engine headers.
- All new `.cpp` files are listed explicitly in their owning `CMakeLists.txt` (no `file(GLOB)`).
- Every external JSON object continues to be validated with `reject_unknown_keys(...)` and loud error messages naming the file, field, and offending ID.

### Additive Pack Schema (v1 Backward-Compatible)

Existing v1 external packs with only `pack.json`, `palette.json`, `cards.json`, `decks.json`, and `clubs.json` remain valid without modification.

1. **`cards.json` (optional fields per card)**
   - `rarity`: `"common"` (default), `"uncommon"`, or `"rare"`.
   - `triggers`: optional array of `{ "event": "when_enters" | "when_dies", "effect": { ... } }`.
   - New effect kind: `"add_plus_counters"` with `amount` (`>= 1`) and optional `target` (`"self"`, `"creature"`, `"friendly_creature"`, or `"any"`).
   - `art`: optional frame/asset key inside the pack's `card_art` sheet (falls back to procedural card art if omitted or missing).

2. **`boosters.json` (optional file)**
   - Root object: `{ "boosters": [ ... ] }`.
   - Each booster object:
     - `id` (unique identifier)
     - `name` (display label)
     - `price` (non-negative integer currency cost)
     - `required_badges` (optional integer, default `0`)
     - `slots` (non-empty array of `{ "rarity": "common" | "uncommon" | "rare", "count": int >= 1, "colors": string[] (optional) }`)
   - If `boosters.json` is omitted in a v1 pack, the Shop synthesizes a safe default core booster from the pack's non-land cards (or disables the Shop cleanly if no non-land cards exist).

3. **`clubs.json` (optional fields)**
   - Club: `required_badges` (optional integer, default `0`), `is_champion` (optional bool, default `false`), `badge_art` (optional asset key).
   - NPC: `role` (`"member"` default, `"leader"`, or `"champion"`), `portrait` (optional asset key), `reward_booster_id` (optional booster ID granted on first win), `victory_line` (optional string), `defeat_line` (optional string).

4. **`pack.json` (optional fields)**
   - `audio`: `{ "club_bgm": "<track_stem>", "duel_bgm": "<track_stem>" }` (Ogg Vorbis stems inside the pack's audio directory).
   - `art_sheets`: optional declarations for `card_art`, `portraits`, and `badges` sprite sheets (PNG + sheet JSON).
   - `duplicate_refund`: optional `{ "common": int, "uncommon": int, "rare": int }` refund values when opening copies past `max_copies_per_card` (with sensible defaults when omitted).

### Campaign Save Schema v2 (`world/campaign.h` + `game/save_io.cpp`)

- Extends `CampaignSave` to `schema_version = 2`:
  - Existing fields preserved: `pack_id`, `selected_deck_id`, `currency`, `wins`, `losses`, `draws`, `defeated_npc_ids`, `earned_badge_club_ids`.
  - New fields:
    - `collection`: owned card counts (`card_id -> count`).
    - `custom_decks`: up to 4 editable slots (`name` + `entries`).
    - `active_deck_slot`: selected slot index (or starter reference).
    - `pending_bonus_boosters`: unopened booster IDs earned from first wins / badges.
    - `champion_defeated`: boolean flag for Hall of Fame completion.
    - `sfx_volume`, `music_volume`, `muted`: persistent audio preferences.
- **Transparent v1 → v2 migration on load**: reads `schema_version = 1` saves without data loss, preserves currency, win/loss/draw record, defeated NPCs, and badges, seeds `collection` from `selected_deck_id`, populates Deck Slot 0, defaults audio settings, and runs `sanitize_save(...)` against the active pack.

### Labrador Engine Integration Strategy

- **Dynamic pack assets (`ResourceLoader::load_manifest`)**: load pack PNG sprite sheets (`sprite_sheet` / `texture`) and optional pack Ogg music (`music`) through `app->resource_loader()->load_manifest(AssetManifest)`. This guarantees automatic GPU texture replay on D3D11 and WebGL2 device-loss restoration, and lets missing optional `music` tracks degrade cleanly to `MusicStream::silent()`.
- **Procedural retro SFX (`AudioDevice::open_memory_bank`)**: synthesize lightweight chiptune UI/duel/booster waveforms into owned `WaveData` PCM buffers at startup, wrap them in a `SoundBank` assigned to an `"sfx"` `SoundGroup`, and drive pack BGM through a `"music"` `SoundGroup`.
- **Web Audio first-gesture unlock**: gate SFX playback and initial BGM start behind the first valid user gesture (pointer tap/click or non-Escape key press) so browser autoplay policies are respected cleanly.
- **Asset format discipline**: PNG textures only (no `.dds`/S3TC), `truetype_font` load-time baking only, `TextureFilter::point` on the `288x512` virtual canvas.

---

## 4. Phased Execution Plan

### M3.1 — MTG v1.1 Rules & AI (`rules/`)
- **Targets**: `rules/card.h`, `rules/card.cpp`, `rules/match.h`, `rules/match.cpp`, `rules/ai.h`, `rules/ai.cpp`, `tests/rules_tests.cpp`.
- **Deliverables**:
  - Add `CardRarity` (`common`, `uncommon`, `rare`), `TriggerEvent` (`when_enters`, `when_dies`), `TriggerDef`, and `EffectKind::add_plus_counters` (supporting target modes `self`, `creature`, `friendly_creature`, `any`).
  - Add `plus_one_counters` to `Permanent` and factor it into `effective_power` / `effective_toughness`.
  - Extend `StackItem` to represent triggered abilities alongside spells; implement APNAP ordering, trigger target legality, and a loop-safety cap for runaway trigger chains.
  - Fire `when_enters` when creatures resolve onto the battlefield and `when_dies` whenever creatures move to the graveyard from combat damage, spell destruction, or SBAs (0 toughness / lethal damage / deathtouch).
  - Update deterministic AI (`rules/ai.cpp`) to evaluate counter buffs and triggered-ability targets cleanly.
  - Add targeted unit tests and expanded AI-vs-AI soak tests covering ETB/Dies chains, `+1/+1` counters, and lethal combat interactions.
- **Verification**: `ManaClubRulesTests` passes under `x64-debug-null`.

### M3.2 — Progression, Boosters, Deckbuilder Model & Additive Schema (`world/`, `game/pack_loader.*`, `game/save_io.*`)
- **Targets**: `world/pack.h`, `world/pack.cpp`, `world/club.h`, `world/club.cpp`, `world/campaign.h`, `world/campaign.cpp`, `game/pack_loader.cpp`, `game/save_io.h`, `game/save_io.cpp`, `tests/world_tests.cpp`, `tests/pack_loader_tests.cpp`.
- **Deliverables**:
  - Add `BoosterDef`, `BoosterSlot`, `BoosterResult`, and deterministic `open_booster(...)` that samples pools honoring rarity/color filters, adds pulled cards to `collection` (capped at `max_copies_per_card` for non-lands), and refunds excess copies as currency.
  - Add `CustomDeck` slot model (up to 4 slots) and deck legality validation against `collection` (exempting basic lands, enforcing `min_deck_size` and `max_copies_per_card`).
  - Add progression query helpers: `is_club_unlocked`, `is_npc_unlocked` (regular members → Leader), `is_champion_unlocked`, and first-win bonus booster grants.
  - Extend `game/pack_loader.cpp` with strict optional parsing for the additive fields above and optional `boosters.json` (plus safe fallback booster generation when absent).
  - Implement Save Schema v2 serialization/parsing and transparent v1 → v2 migration in `game/save_io.cpp`.
  - Add unit tests in `tests/world_tests.cpp` and `tests/pack_loader_tests.cpp` covering schema validation, v1 backward compatibility (including any configured external packs), booster math/refunds, deck legality, gating rules, and v1 → v2 save migration.
- **Verification**: `ManaClubWorldTests` and `ManaClubPackLoaderTests` pass under `x64-debug-null` (and `x64-debug-null-packs` when configured).

### M3.3 — Pack Asset Loader & Retro Audio (`game/`)
- **Targets**: `game/pack_assets.h`, `game/pack_assets.cpp`, `game/audio_manager.h`, `game/audio_manager.cpp`, `game/CMakeLists.txt`.
- **Deliverables**:
  - Build `PackAssets` helper that discovers optional pack PNG sprite sheets (`card_art`, `portraits`, `badges`) and optional Ogg music (`club_bgm`, `duel_bgm`), registers them via `ResourceLoader::load_manifest(AssetManifest)`, resolves typed handles, and degrades cleanly to procedural fallbacks when assets are omitted.
  - Build `AudioManager` creating `"sfx"` and `"music"` `SoundGroup`s, synthesizing retro chiptune SFX (UI tap, back/cancel, card draw, land tap, cast, trigger chime, hit/damage, death, victory fanfare, defeat sting, booster tear/flip/rare reveal) into memory-backed `WaveData` banks, managing looping Ogg BGM crossfades between Club Hall and Duel, honoring mute/volume settings, and enforcing Web Audio first-gesture unlock.
  - Add explicit sources to `game/CMakeLists.txt` and ensure clean compilation under null and D3D11 backends.
- **Verification**: `x64-debug-null` and `x64-debug` build cleanly; `--smoke-test` exits 0 with zero missing-resource errors.

### M3.4 — Core RPG Loop Screens (`game/states/`)
- **Targets**: `game/main.cpp`, `game/states/title_state.*`, `game/states/starter_picker_state.*`, `game/states/club_hall_state.*`, `game/states/shop_state.*`, `game/states/booster_open_state.*`, `game/states/deck_builder_state.*`, `game/states/settings_state.*`, `game/states/victory_state.*`, `game/states/card_gallery_state.*`, `game/CMakeLists.txt`.
- **Deliverables**:
  - `TitleState`: portrait landing header, `CONTINUE` (when save exists), `NEW GAME`, `SETTINGS`, pack indicator, and first-gesture audio unlock.
  - `StarterPickerState`: browse and preview starter decks with key cards, confirm choice to seed collection + Deck Slot 0.
  - Upgraded `ClubHallState`: club progression overview, locked/unlocked badges & required-badge indicators, Leader lock state (unlocked once regular members are beaten), Champion Club banner, NPC portraits + greetings/victory/defeat lines, pending bonus-booster alert badge, bottom navigation bar (`HALL` / `DECKS` / `SHOP` / `CARDS` / `MENU`).
  - `ShopState` & `BoosterOpenState`: themed booster storefront + free pending bonus boosters; animated tap-to-tear and tap-to-flip card reveals with rarity glow, `"NEW!"` tag, and excess-copy refund readout.
  - `DeckBuilderState`: 4 custom deck slots, scissor-clipped scrollable collection/deck lists with touch-friendly paging, color/type/rarity filters, basic-land quick +/- controls, live mana curve & legality bar, and on-screen retro letter picker + preset deck names (no soft-keyboard dependency).
  - `SettingsState`: SFX volume, music volume, mute toggle, and two-step confirmed Reset Save.
  - `VictoryState`: Hall of Fame completion summary (record, badges, collection %) with return to post-game Club Hall.
  - Upgraded `CardGalleryState`: owned count badges, collection completion percentage, rarity frame styling, and pack PNG art.
- **Verification**: Full click-through on desktop (`x64-debug`) from New Game → duel → reward → booster open → deck edit → Leader unlock → Champion Victory, with save reload verified.

### M3.5 — Duel v1.1 Support & UX Polish (`game/states/duel_state.*`, `game/card_renderer.*`, `game/ui_theme.*`)
- **Targets**: `game/states/duel_state.h`, `game/states/duel_state.cpp`, `game/card_renderer.h`, `game/card_renderer.cpp`, `game/ui_theme.h`, `game/ui_theme.cpp`.
- **Deliverables**:
  - Render `+1/+1` counter badges on creature tiles and Card Inspector.
  - Render pack PNG card art, rarity gems, and opponent NPC portrait (with clean procedural fallbacks).
  - Display triggered abilities clearly on the LIFO stack badge/popup and support interactive target selection for targeted triggers.
  - Add **Graveyard Viewer** overlay (both players), compact **Action / Trigger Log** modal, **`?` Rules / Keywords Quick-Reference** modal, and in-duel **Settings / Audio** controls.
  - Add lightweight juice/animations (draw/cast pop, attack nudge, trigger pulse, damage flash) and wire duel SFX + BGM transitions.
- **Verification**: Headless build + interactive D3D11 duel testing covering ETB/Dies triggers, `+1/+1` counter math, graveyard inspection, action log, help sheet, and mobile-sized (`288x512` / `432x768`) touch targets.

### M3.6 — Expanded `demo` Pack & Reproducible Public-Safe Asset Pipeline (`content/packs/demo/`, `tools/`)
- **Targets**: `content/packs/demo/*.json`, `content/packs/demo/art/*`, `content/packs/demo/audio/*`, `tools/` generator script(s).
- **Deliverables**:
  - Expand `demo` to **~40 original cards** (5 basic lands + ~35 non-lands across Common / Uncommon / Rare showcasing `when_enters`, `when_dies`, and `+1/+1` counters alongside all v1.0 keywords and spell effects).
  - Update 3 balanced starter decks (`ember_vanguard`, `tide_scholars`, `dusk_grove`) and add opponent decks scaled for members, Leaders, and the Champion.
  - Author `content/packs/demo/boosters.json` with **3 themed boosters** plus first-win/badge reward hooks.
  - Author **3 regular clubs** (2 members + 1 Leader each) + **1 Champion Club** (1 Final Champion) = **10 NPCs total**, with original greetings and win/loss lines.
  - Add reproducible script(s) under `tools/` generating palette-quantized **256-color pixel-art PNG sprite sheets** + sheet JSONs (`card_art`, `portraits`, `badges`) and **2 original synthesized chiptune Ogg Vorbis tracks** (`club_bgm`, `duel_bgm`) so every asset hook in `demo` is exercised end-to-end with zero third-party IP.
  - Run headless AI-vs-AI balance/soak tests across all `demo` decks to catch deadlocks, infinite triggers, or lopsided win rates.
- **Verification**: `ManaClubPackLoaderTests`, `ManaClubRulesTests` soak tests, and manual playthrough of the expanded `demo` pack.

### M3.7 — Mobile Web Polish & MVP QA Sign-Off (`game/web/shell.html`, `cmake/stage_content.cmake`)
- **Targets**: `game/web/shell.html`, `cmake/stage_content.cmake` (audit/verify).
- **Deliverables**:
  - Update `game/web/shell.html` to remove the stale `"Tap or press Left/Right to browse cards."` status line, refine safe-area / viewport-fit / pixelated canvas framing, and ensure clean error reporting and focus behavior on touch devices.
  - Verify `cmake/stage_content.cmake` properly stages `art/` and `audio/` subdirectories for both built-in `demo` and `MANACLUB_EXTRA_PACKS_DIR` (including `MANACLUB_BUNDLE_ONLY_ACTIVE=ON`).
  - Run the full build & test matrix (`x64-debug-null`, `x64-debug`, `*-packs` presets when configured, `wasm-debug`, `wasm-release`, and `--smoke-test`).
  - Complete **real-phone LAN Wi-Fi QA pass** on **iOS Safari** and **Android Chrome**:
    - Portrait `9:16` framing with notch/home-indicator safe areas and zero horizontal overflow or unintended pinch/zoom.
    - Comfortable one-thumb button reachability (`>= 36` virtual-px hit targets) and reliable tap vs long-press Card Inspector.
    - Web Audio unlocks cleanly on the first tap and survives tab background/resume without glitches.
    - IDBFS save persistence verified across full browser reload (`collection`, custom decks, badges, audio prefs).
    - Full New Game → Champion playthrough completed without softlocks or crashes.

---

## 5. Verification Commands

Run from Visual Studio's x64 Native Tools Command Prompt (`vcvars64.bat`) with `VCPKG_ROOT` set (and `EMSDK` set for `wasm-*` presets):

```text
# Public baseline (demo pack only, headless null backends)
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null
ctest --preset x64-debug-null --output-on-failure

# Public baseline (D3D11 desktop window + smoke test)
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug --output-on-failure

# Local private packs (when configured in gitignored CMakeUserPresets.json)
cmake --preset x64-debug-null-packs
cmake --build --preset x64-debug-null-packs
ctest --preset x64-debug-null-packs --output-on-failure

cmake --preset x64-debug-packs
cmake --build --preset x64-debug-packs
ctest --preset x64-debug-packs --output-on-failure

# WebAssembly (Emscripten / WebGL2)
cmake --preset wasm-debug
cmake --build --preset wasm-debug
cmake --preset wasm-release
cmake --build --preset wasm-release
```

---

## 6. Key Risks & Mitigations

- **Trigger chains & APNAP ordering / infinite loops**: Keep trigger resolution strictly stack-based with deterministic APNAP ordering, enforce a bounded trigger-depth safety guard, and stress-test via headless AI-vs-AI soak tests in `ManaClubRulesTests`.
- **Device-loss texture recovery on D3D11 / WebGL2**: Load all pack textures through `ResourceLoader::load_manifest(AssetManifest)` rather than ad-hoc one-off `add_texture_asset(...)` calls so GPU resources replay automatically after context loss.
- **Web Audio autoplay & iOS Safari suspension**: Never start audio before a valid user gesture (excluding Escape), and verify tab-switch / lock-screen resume during real-phone QA.
- **Backward compatibility with v1 external packs & saves**: Make every new JSON key and `boosters.json` optional with strict `reject_unknown_keys(...)` coverage, test v1 → v2 save migration explicitly, and run `ManaClubPackLoaderTests` against `demo` and any configured external packs after every schema change.
- **Mobile portrait ergonomics**: Avoid soft-keyboard reliance entirely, keep interactive targets `>= 36` virtual px, support scissor-clipped scrolling with clear paging affordances, and validate on physical iOS/Android screens.
