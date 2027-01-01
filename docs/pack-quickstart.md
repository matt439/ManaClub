# ManaClub — Pack Authoring Quickstart

This guide walks through creating, validating, balancing, and optionally
illustrating a brand-new ManaClub content pack from scratch. For the complete
field-by-field reference (including v2.0/v2.5/v3.0 card mechanics,
`boosters.json`, and `puzzles.json`), see [docs/pack-schema.md](pack-schema.md).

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
    ├── pack.json
    ├── palette.json
    ├── cards.json
    ├── decks.json
    └── clubs.json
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
> Draft/Sealed runs. Smaller sizes like `12` are handy while prototyping.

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
`produces_colors.size() <= 1` are unlimited).

```json
{
  "decks": [
    {
      "id": "starter_ember",
      "name": "Ember Starter",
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
`decks.json`.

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

Validate your pack:

```text
# Standard validation (errors fail with exit code 1)
out/build/x64-debug-null/ManaClubPackValidator.exe --pack ../my-packs/my_pack

# Strict mode (warnings also fail) + JSON output for CI or scripts
out/build/x64-debug-null/ManaClubPackValidator.exe --pack ../my-packs/my_pack --strict --json

# Validate every pack directory containing pack.json in a parent folder
out/build/x64-debug-null/ManaClubPackValidator.exe --all-in ../my-packs --strict
```

`ManaClubPackValidator` enforces:
- Strict JSON parsing (`reject_unknown_keys`, `<= 4 MiB`, depth `<= 32`)
- ASCII slug rules on pack IDs and asset stems
- Cross-references across cards, tokens, decks, starters, boosters, clubs, NPCs,
  and puzzles
- Non-throwing `world::lint_pack()` warnings (orphaned decks, unreachable
  badges/boosters, dead tribal lords, unreferenced tokens, empty `rules_text`,
  unpullable cards, missing/unused sprite frames, missing audio files)
- `art/*.json` Labrador sprite sheet metadata and decoded `art/*.png`
  `<= 256`-color RGBA limits (plus `palette.max_colors` warnings)
- Presence of referenced `audio/*.ogg` music stems

## 4. Balance with `ManaClubBalanceTool`

Once you have at least two decks in `decks.json`, run the deterministic AI
round-robin balance simulator (each matchup swaps seats every odd game):

```text
out/build/x64-debug-null/ManaClubBalanceTool.exe \
  --pack ../my-packs/my_pack \
  --games 4 \
  --seed 42 \
  --tier veteran
```

Useful flags:
- `--games <N>` — games per ordered deck pair (default `4`, range `1..1000000`)
- `--seed <S>` — base RNG seed (default `1`)
- `--tier rookie|veteran|master` — AI difficulty tier (default `veteran`)
- `--json` — emit machine-readable win-rate matrix and outlier list

Any deck finishing below `25%` or above `75%` win rate is flagged as an
outlier. When adding `boosters.json`, also verify that the maximum duplicate
refund of a pack (`sum(slot.count * duplicate_refund[rarity])`) stays below both
the single-pack `price` and the 5-pack bulk price (`90%` of `5 * price`).

## 5. Prepare optional `<=256`-color PNG art & Ogg audio

Art and audio are entirely optional — missing sheets, frames, or music stems
fall back cleanly to procedural rendering and silence/fallback BGM.

### PNG sprite sheets (`art/<stem>.png` + `art/<stem>.json`)

1. Wire up sheet stems in `pack.json` under `art_sheets`:
   `card_art`, `portraits`, `badges`, and `overworld` (all ASCII slugs).
2. Keep every PNG **<= 256 unique RGBA colors** (indexed or quantized PNG).
   Never use `.dds`/S3TC — mobile WebGL2 browsers lack desktop block
   compression. Assets render with `TextureFilter::point`.
3. Create a matching Labrador `SpriteSheet` JSON beside each PNG:

   ```json
   {
     "sprite_frames": [
       { "name": "mp_scout", "position": { "x": 0, "y": 0 }, "size": { "w": 48, "h": 32 } }
     ],
     "animation_strips": []
   }
   ```

4. Frame names match card `id`/`art`, NPC `id`/`portrait`, and club
   `id`/`badge_art`. For `overworld`, supply these 41 frame names:
   - Character walks (32): `{player|npc_member|npc_leader|npc_champion}_{down|up|left|right}_{0|1}`
   - Hub stations (9): `station_shop`, `station_deck`, `station_tournament`,
     `station_trophy`, `station_directory`, `station_limited`,
     `station_puzzles`, `station_bounties`, `station_skirmish`
5. Re-run `ManaClubPackValidator --strict` to verify every PNG decodes cleanly
   at `<= 256` colors with zero missing or unused frames.

### Ogg Vorbis music (`audio/<stem>.ogg`)

1. Wire up stems in `pack.json` under `audio`:
   `club_bgm`, `duel_bgm`, `boss_bgm`, `cup_bgm`, `puzzle_bgm`, `victory_bgm`.
2. Export looping stereo or mono **Ogg Vorbis (`.ogg`)** tracks (keep file
   sizes compact so WebAssembly `ManaClub.data` stays within the `2048 KiB`
   Brotli budget if bundling for web).
3. In browser builds, playback unlocks automatically on the first user gesture.

For working reference asset scripts that generate the built-in `demo` pack's
sheets and chiptune tracks, inspect `tools/generate_demo_assets.py`,
`tools/demo_v2_assets.py`, `tools/demo_v25_assets.py`,
`tools/demo_v3_assets.py`, and `tools/demo_m8_audio.py`.

## 6. Run your pack in ManaClub

Add a local, gitignored `CMakeUserPresets.json` at the repo root (do **not**
edit the tracked `CMakePresets.json`):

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
  ]
}
```

Then configure, build, and run:

```text
cmake --preset x64-debug-packs
cmake --build --preset x64-debug-packs
ctest --preset x64-debug-packs --output-on-failure
out/build/x64-debug-packs/game/ManaClub.exe
```

When two or more valid packs are staged, players can also switch packs at
runtime from `Title` or `Settings` (each pack keeps its own isolated
`save_<pack_id>.json` and `resume_<pack_id>.json` files).
`ManaClubPackLoaderTests` automatically loads and validates every pack under
`MANACLUB_EXTRA_PACKS_DIR`.
