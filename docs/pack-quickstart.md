# ManaClub — Pack Authoring Quickstart

This guide walks through creating, validating, balancing, and optionally
illustrating a brand-new ManaClub content pack from scratch. For the complete
field-by-field reference (including v5.0 alt-cost/ally/multi-face and v4.0
card mechanics, `replacements`, `protection_colors`, v4.0 counters, combinable
`ModifierFlags`, `EmblemDef`, `palette.moods`, `cosmetics`, `limited_cubes`,
per-club `room`/`props`/`mood_id`/`master_modifier`/BGM, secret NPC
`unlock_condition`/`rule_overrides`, `achievements.json`, `bounties.json`,
branching `quests.json`, `rivals.json`, `beats.json`, `spire.json`,
`locales/*.json`, `tutorial.json`, adaptive audio layers, and survival
`puzzles.json`), see [docs/pack-schema.md](pack-schema.md).

## 1. Where to place your pack

Keep external packs in a **sibling directory** outside the `ManaClub` git repo
(for example, `../my-packs/my_pack/`). Do not commit third-party or private
packs under `content/packs/` — only the original `content/packs/demo/` pack
belongs inside the public repository.

Choose a pack ID that is a valid ASCII slug matching `[a-z0-9_-]+` (1–64
characters; no uppercase, spaces, `.`, `..`, `/`, `\`, or `:`). The folder name
must match `"id"` in `pack.json`.

```text
../my-packs/
└── my_pack/
    ├── pack.json          # required
    ├── palette.json       # required
    ├── cards.json         # required
    ├── decks.json         # required
    ├── clubs.json         # required
    ├── boosters.json      # optional
    ├── puzzles.json       # optional
    ├── achievements.json  # optional
    ├── bounties.json      # optional
    ├── quests.json        # optional (supports branching quests)
    ├── rivals.json        # optional
    ├── beats.json         # optional (clubhouse beat sheets)
    ├── spire.json         # optional (Relic Spire roguelite relics & encounters)
    ├── tutorial.json      # optional
    └── locales/           # optional (per-locale JSON translation tables)
```

## 2. Create the minimal 5-file pack

Every pack requires five JSON files. When `boosters.json` is omitted, ManaClub
automatically synthesizes a fallback `core_booster` from your non-land,
non-token cards.

### `pack.json`

```json
{
  "schema_version": 1,
  "id": "my_pack",
  "display_name": "My Club Pack",
  "currency_name": "Coins",
  "min_deck_size": 12,
  "max_copies_per_card": 4,
  "starter_decks": ["starter_ember"]
}
```

> Tip: Use `"min_deck_size": 40` for full MTG-style matches and Limited
> Draft/Sealed runs. Smaller sizes like `12` are handy while prototyping. You
> can also add optional `author`, `version`, `description`, `icon`,
> `crafting_shards`, `shop_deals`, `foil_pricing`, `limited_entry_fees`,
> `cosmetics`, and `limited_cubes` entries later.

### `palette.json`

Use 6- or 8-digit hex strings **without a leading `#`**.

```json
{
  "name": "Ember Slate 256",
  "max_colors": 256,
  "bg_hex": "141824",
  "panel_hex": "22293b",
  "border_hex": "687a9c",
  "accent_hex": "f2c14e",
  "text_hex": "f4f1ea"
}
```

### `cards.json`

Include at least one basic land plus one non-land card per rarity (`common`,
`uncommon`, `rare`) if you want the synthesized `core_booster` to have all three
rarity slots. Remember that `activated_abilities[].label` is **required**, and
non-vanilla cards should define `rules_text` to avoid lint warnings.

```json
{
  "cards": [
    {
      "id": "mp_mountain",
      "name": "Ash Ridge",
      "cost": "",
      "type": "land",
      "rarity": "common",
      "subtypes": ["Basic", "Mountain"],
      "produces": "R",
      "rules_text": "Tap: Add R."
    },
    {
      "id": "mp_scout",
      "name": "Cinder Runner",
      "cost": "1R",
      "type": "creature",
      "rarity": "common",
      "subtypes": ["Scout"],
      "power": 2,
      "toughness": 1,
      "keywords": ["haste"],
      "rules_text": "Haste."
    },
    {
      "id": "mp_spark",
      "name": "Ember Bolt",
      "cost": "R",
      "type": "instant",
      "rarity": "uncommon",
      "effect": {
        "kind": "deal_damage",
        "amount": 2,
        "target": "any"
      },
      "rules_text": "Deal 2 damage to any target."
    },
    {
      "id": "mp_drake",
      "name": "Ridgewing Drake",
      "cost": "3R",
      "type": "creature",
      "rarity": "rare",
      "subtypes": ["Drake"],
      "power": 4,
      "toughness": 3,
      "keywords": ["flying"],
      "rules_text": "Flying."
    }
  ]
}
```

### `decks.json`

Each deck must contain at least `min_deck_size` total cards, contain no tokens,
and obey `max_copies_per_card` on every non-basic card (basic lands with
`produces_colors.size() <= 1` are unlimited). Optional `archetype_tag`,
`difficulty_tag`, and `summary` fields display on `StarterPickerState`.

```json
{
  "decks": [
    {
      "id": "starter_ember",
      "name": "Ember Starter",
      "archetype_tag": "Aggro",
      "difficulty_tag": "Easy",
      "summary": "Fast hasty attackers backed by direct burn.",
      "cards": [
        { "card_id": "mp_mountain", "count": 5 },
        { "card_id": "mp_scout", "count": 4 },
        { "card_id": "mp_spark", "count": 2 },
        { "card_id": "mp_drake", "count": 1 }
      ]
    }
  ]
}
```

### `clubs.json`

Define at least one club and one NPC referencing a valid deck ID from
`decks.json`. Clubs can optionally customize their walkable `room` (theme/tile
overrides + 8×9 ASCII grid), inspectable lore `props` (`bookshelf`,
`chalkboard`, `brazier`, `banner`, `trophy_case`, `desk`, `plant`, `sign`),
`room_bgm`, `duel_bgm`, `modifier`/`modifiers`, and
`master_modifier`/`master_modifiers`. NPCs can optionally add
`dialogue_variants`, `post_defeat_greeting`, `ambient_lines`,
`unlock_condition` (secret challengers), `rule_overrides` (asymmetric
emblems/starting life/hand size), `secret_slot`, `master_deck_id`,
`master_ai_tier`, and `duel_bgm`.

```json
{
  "clubs": [
    {
      "id": "ember_club",
      "name": "Ember Hall",
      "badge_name": "Ember Badge",
      "required_badges": 0,
      "is_champion": true,
      "npcs": [
        {
          "id": "ember_lead",
          "name": "Kira",
          "title": "Club Captain",
          "role": "champion",
          "deck_id": "starter_ember",
          "greeting": "Ready for a quick match?",
          "victory_line": "Sharp play!",
          "defeat_line": "Rematch anytime.",
          "reward_currency": 50
        }
      ]
    }
  ]
}
```

## 3. Validate with `ManaClubPackValidator`

Build the headless tools first (from a Visual Studio x64 Native Tools prompt
with `VCPKG_ROOT` set, or use `linux-debug-null` / `macos-debug-null`):

```text
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null --target ManaClubPackValidator ManaClubBalanceTool
```

Scaffold a starter pack or validate your pack (with live `--watch` and Damerau-Levenshtein "did you mean" fix suggestions):

```text
# Scaffold a minimal 5-file starter pack
out/build/x64-debug-null/ManaClubPackValidator.exe --init ../my-packs/my_pack --id my_pack --name "My Club Pack"

# Standard validation (errors fail with exit code 1)
out/build/x64-debug-null/ManaClubPackValidator.exe --pack ../my-packs/my_pack

# Live watch mode while iterating on JSON/art/audio
out/build/x64-debug-null/ManaClubPackValidator.exe --pack ../my-packs/my_pack --watch --strict

# Strict mode (warnings also fail) + JSON output for CI or scripts (includes optional "suggestion" field)
out/build/x64-debug-null/ManaClubPackValidator.exe --pack ../my-packs/my_pack --strict --json

# Validate every pack directory containing pack.json in a parent folder
out/build/x64-debug-null/ManaClubPackValidator.exe --all-in ../my-packs --strict
```

`ManaClubPackValidator` checks strict JSON parsing, ASCII slugs, all
cross-references (including optional `achievements.json`, `bounties.json`,
`quests.json`, `rivals.json`, `tutorial.json`, `cosmetics`, `limited_cubes`, and
`room` BFS reachability), `world::lint_pack()` warnings, `art/*.json` sprite
sheet metadata, decoded `art/*.png` `<= 256`-color limits, and referenced
`audio/*.ogg` files.

## 4. Balance with `ManaClubBalanceTool`

Once you have at least two decks in `decks.json`, run the deterministic,
multithreaded AI round-robin balance simulator with card-level telemetry
(WRWD, WRWP, IWD, play rate, mulligan/cycling/flashback counts):

```text
out/build/x64-debug-null/ManaClubBalanceTool.exe \
  --pack ../my-packs/my_pack \
  --games 4 \
  --seed 42 \
  --tier veteran \
  --out balance_report.json \
  --html balance_report.html
```

CLI flags:
- `--mode constructed|limited|puzzles` — execution mode (default `constructed`)
- `--games <N>` — games per ordered deck pair (default `4`, range `1..1000000`)
- `--seed <S>` — base RNG seed (default `1`)
- `--tier rookie|veteran|master` — AI difficulty tier (default `veteran`)
- `--threads <N>` — worker threads (default: `hardware_concurrency()`; output is bit-identical regardless of thread count)
- `--json` — print machine-readable JSON to stdout
- `--out <path>` — write enriched JSON report (deck curves/color breakdowns, card telemetry, matchup matrix, or limited/puzzle report data)
- `--html <path>` — write a self-contained HTML report (matchup heatmap, sortable/filterable card table, outlier badges, baseline deltas, or limited/puzzle tables)
- `--baseline <prev.json>` — diff against a prior `--out` / `--json` report (validated with `reject_unknown_keys`)
- `--modifiers <comma-list|all>` — **constructed mode only**; runs the modifier matrix across the requested `DuelModifier` IDs (or `all` non-`none` modifiers)
- `--limited-format draft|sealed|both` — **limited mode only**; selects simulated format (default `both`)
- `--pods <N>` — **limited mode only**; number of simulated Limited pods (default `4`, range `1..10000`)
- `--puzzle-max-nodes <N>` — **puzzles mode only**; node search budget per puzzle (default `10000`, range `1..10000000`)
- CI gates (return exit code `2` on violation): `--max-timeouts <N>`, `--fail-on-outlier`, `--min-win-rate <pct>`, `--max-win-rate <pct>` (in `--mode puzzles`, exits `2` automatically if any puzzle is unsolved within `--puzzle-max-nodes`)

Examples for non-constructed modes:

```text
# Modifier matrix in constructed mode
out/build/x64-debug-null/ManaClubBalanceTool.exe \
  --pack ../my-packs/my_pack --mode constructed --modifiers all --games 2 --out mod_matrix.json

# Simulated Limited Draft/Sealed pods
out/build/x64-debug-null/ManaClubBalanceTool.exe \
  --pack ../my-packs/my_pack --mode limited --limited-format both --pods 4 --out limited.json --html limited.html

# Automated puzzle solvability gate (exit code 2 if any puzzle fails to solve)
out/build/x64-debug-null/ManaClubBalanceTool.exe \
  --pack ../my-packs/my_pack --mode puzzles --puzzle-max-nodes 10000 --json --out puzzles_check.json
```

Decks below `25%` or above `75%` win rate are flagged as outliers. For
`boosters.json`, also confirm that the maximum duplicate refund of a booster
(`sum(slot.count * duplicate_refund[rarity])`) stays below both the single-pack
`price` and the 5-pack bulk price (`90%` of `5 * price`).

## 5. Prepare optional `<=256`-color PNG art & Ogg audio

Art and audio are optional — missing sheets, frames, or music stems fall back
cleanly to procedural rendering and fallback BGM.

### PNG sprite sheets (`art/<stem>.png` + `art/<stem>.json`)

1. Wire up sheet stems in `pack.json` under `art_sheets`:
   `card_art`, `portraits`, `badges`, `overworld`, and optionally `card_back` /
   `card_frames` (all ASCII slugs).
2. Keep every PNG **<= 256 unique RGBA colors**. Export transparent sheets as
   8-bit paletted mode `'P'` with PNG `tRNS` chunks. Never use `.dds`/S3TC —
   mobile WebGL2 browsers lack desktop block compression. Assets render with
   `TextureFilter::point`.
3. Place a matching Labrador `SpriteSheet` JSON beside each PNG:

   ```json
   {
     "sprite_frames": [
       { "name": "mp_scout", "position": { "x": 0, "y": 0 }, "size": { "w": 48, "h": 32 } }
     ],
     "animation_strips": []
   }
   ```

4. Frame names match card `id`/`art`, NPC `id`/`portrait`, rival `portrait`,
   and club `id`/`badge_art`. For `overworld`, supply the 42 standard frames
   (32 character walk frames + 10 `station_*` Hub frames incl. `station_spire`)
   plus any optional `room.floor_tile_key` / `room.table_tile_key` keys.
5. Re-run `ManaClubPackValidator --strict`.

### Ogg Vorbis music (`audio/<stem>.ogg`)

1. Wire stems under `pack.json` `audio` (`club_bgm`, `duel_bgm`, `boss_bgm`,
   `cup_bgm`, `puzzle_bgm`, `victory_bgm`, `spire_bgm`, plus optional
   `adaptive_layers` mapping a track stem to `tension_stem` / `low_life_stem`),
   and optionally per-club `room_bgm`/`duel_bgm`, per-NPC `duel_bgm`, or
   per-rival-stage `duel_bgm`.
2. Export compact looping **Ogg Vorbis (`.ogg`)** tracks so web bundles stay
   within Brotli budgets. Playback unlocks automatically on the first user tap.

For the working reference asset pipeline behind the built-in `demo` pack, use
the modular `tools/demo_assets/` package (obsolete legacy shim scripts have been
removed):

```text
python -m tools.demo_assets --verify-only
python -m tools.demo_assets --art-only
python -m tools.demo_assets --sheet card_art
```

## 6. Run your pack in ManaClub

Either configure a local, gitignored `CMakeUserPresets.json` (do **not** edit
the tracked `CMakePresets.json`):

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "x64-debug-packs",
      "inherits": "x64-debug",
      "cacheVariables": {
        "MANACLUB_EXTRA_PACKS_DIR": "${sourceDir}/../my-packs",
        "MANACLUB_ACTIVE_PACK": "my_pack"
      }
    }
  ],
  "buildPresets": [
    {
      "name": "x64-debug-packs",
      "configurePreset": "x64-debug-packs"
    }
  ],
  "testPresets": [
    {
      "name": "x64-debug-packs",
      "configurePreset": "x64-debug-packs",
      "output": { "outputOnFailure": true }
    }
  ]
}
```

Or launch any desktop build with one of the runtime discovery roots (no
recompile needed):
- `--packs-dir <path>` CLI flag
- `MANACLUB_PACKS_DIR` environment variable
- `<user_save_directory("ManaClub")>/packs/<pack_id>/`
- `<executable_directory>/packs/<pack_id>/`

Then configure, build, and test:

```text
cmake --preset x64-debug-packs
cmake --build --preset x64-debug-packs
ctest --preset x64-debug-packs --output-on-failure
out/build/x64-debug-packs/game/ManaClub.exe
```

Use **`PackSelectState`** (accessible from `Title`; `Settings` -> `DATA`
provides pack cycling, refresh, and desktop reload) to switch, rescan, delete,
and `.zip`-import packs at runtime (selection persists in `active_pack.json`, and
each pack keeps isolated `save_<pack_id>.json` [v10], `resume_<pack_id>.json`
[v5], `spire_run_<pack_id>.json` [v1], and `replays/<pack_id>/` [v1] files).
Press **`F5`** on desktop to transactionally hot-reload the active pack while
iterating on JSON, PNG, or Ogg files. You can also validate, solve puzzles, and
run quick balance checks in the zero-backend **Browser Pack Studio** at
`/studio/`. `ManaClubPackLoaderTests` automatically validates every pack under
`MANACLUB_EXTRA_PACKS_DIR`.

## 7. Importing `.zip` packs (Web IDBFS & Desktop)

Players and pack testers can install packaged packs directly at runtime without
recompiling or manually placing folders:

- **Web (browser / PWA):** open **`PackSelectState`** and tap **`IMPORT ZIP`**
  (triggers hidden `#mc-zip-input` via `window.ManaClubBridge.requestImportPackZip()`),
  or **drag and drop a single `.zip` file** anywhere onto the window
  (`#mc-drop-overlay` appears while dragging). Archives are extracted safely
  into IDBFS staging at `/save/ManaClub/packs/.incoming_<nonce>`, queued via
  `pollPackZipImport()` (queue cap `8`), and validated/committed by
  `validate_and_commit_staged_pack()`.
- **Desktop:** open **`PackSelectState`** and click **`IMPORT ZIP`**. On
  Windows, a native `GetOpenFileNameW` file picker opens (defaulting to
  `<user_save_directory("ManaClub")>/imports/` when present). On non-Windows
  or non-interactive environments, ManaClub falls back to picking the newest
  `.zip` in `<user_save_directory("ManaClub")>/imports/`, then parses and
  commits it via `import_pack_zip_file()`.

Sandboxing, format, and validation rules enforced on both Web and Desktop:
- **Archive & size caps:** `.zip` extension required, non-empty, `<= 24 MiB`
  archive size (`max_zip_archive_bytes`), `<= 1024` entries (`max_zip_entries`),
  `<= 8 MiB` per uncompressed file (`max_zip_entry_uncompressed_bytes`),
  `<= 32 MiB` total uncompressed bytes (`max_zip_total_uncompressed_bytes`).
- **Compression & integrity:** only `STORE` (`0`) and `DEFLATE` (`8`) entries
  with CRC-32 verification; rejects encrypted entries, multi-disk archives,
  ZIP64 headers/extra fields, overlapping local entry ranges, non-UTF-8
  filenames, symlinks, and special Unix filesystem entries.
- **Path safety:** relative path `<= 240` UTF-8 bytes and `<= 16` segments;
  normalizes internal `\` to `/`; rejects leading `/` or `\`, control chars,
  `< > " | ? * :` (including Windows drive letters and NTFS ADS), `.`/`..`/empty
  segments, trailing spaces/dots, and Windows reserved device names (`CON`,
  `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`).
- **Extension allowlist:** case-insensitive `.json`, `.png`, and `.ogg` files
  only (must have a non-empty stem).
- **Wrapper & manifest rules:** requires **exactly one** `pack.json` (strips at
  most one single top-level wrapper folder; rejects mixed files outside the
  wrapper or case-insensitive duplicate paths).
- **PNG & pack validation:** every PNG is checked via `lodepng_inspect`
  (dimension `<= 16384`, pixels `<= 16M`, ICC chunk `<= 262144` bytes) and
  `lodepng_decode32` for **`<= 256` unique RGBA colors**, then loaded and
  checked via `load_pack_from_directory()`, `world::validate_pack()`,
  `world::lint_pack()`, and ASCII slug rules.
- **Atomic commit & collision protection:** built-in/reserved pack IDs (always
  including `"demo"`) are rejected. Valid packs are staged under a
  dot-prefixed directory in `<user_save_directory("ManaClub")>/packs/` and
  atomically moved into `<packs_root>/<pack_id>/`; any error deletes the
  staging directory and leaves existing installed packs untouched.
