# ManaClub — Content Pack Schema (v1, backward-compatible additive)

Every pack is a directory containing five required JSON files plus optional
`boosters.json`, `puzzles.json`, `art/`, and `audio/` assets. The schema is
**backward-compatible additive v1** (`"schema_version": 1`): existing packs that
contain only the five core JSON files continue loading unchanged with safe
defaults.

`ManaClubPackLoader` enforces `reject_unknown_keys(...)` on every JSON object
and runs `world::validate_pack(...)` after loading. Any unknown key, wrong type,
broken reference, or rule violation throws loudly naming the file, field, and
offending ID.

## Directory layout

```text
<pack_id>/
├── pack.json          # required
├── palette.json       # required
├── cards.json         # required
├── decks.json         # required
├── clubs.json         # required
├── boosters.json      # optional (synthesizes core_booster when omitted)
├── puzzles.json       # optional (Lethal Duel Puzzles)
├── art/               # optional (PNG + Labrador SpriteSheet JSON)
└── audio/             # optional (Ogg Vorbis .ogg music streams)
```

## `pack.json`

| Key | Type | Required | Contract |
|---|---|---|---|
| `schema_version` | integer | yes | Must be `1` |
| `id` | identifier string | yes | Non-empty unique pack ID (match directory name) |
| `display_name` | string | yes | Non-empty title shown on the portrait header |
| `currency_name` | string | yes | Non-empty reward currency label |
| `min_deck_size` | integer | yes | Must be `>= 1` (standard: `40`) |
| `max_copies_per_card` | integer | yes | Must be `>= 1` (standard: `4`; exempt for lands) |
| `max_creature_slots` | integer | no | Fixed battlefield creature slot cap per side (default `4`, must be `>= 1`). Same-name tokens stack into 1 slot. |
| `max_support_slots` | integer | no | Fixed battlefield support (artifact/enchantment) slot cap per side (default `4`, must be `>= 1`). |
| `starter_decks` | string[] | yes | Non-empty list of valid deck IDs from `decks.json` |
| `audio` | object | no | Optional BGM asset stems (see below) |
| `art_sheets` | object | no | Optional sprite sheet asset stems (see below) |
| `duplicate_refund` | object | no | Optional duplicate-copy refund amounts (see below) |

### `audio` object (optional)

| Key | Type | Default | Contract |
|---|---|---|---|
| `club_bgm` | string | `""` | Music stem loaded from `audio/<stem>.ogg` for club/menu screens |
| `duel_bgm` | string | `""` | Music stem loaded from `audio/<stem>.ogg` for duels |
| `boss_bgm` | string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Champion / Rematch / Cup Final duels (falls back to `duel_bgm`) |
| `cup_bgm` | string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Knockout Cup / Limited Gauntlet screens (falls back to `duel_bgm` / `club_bgm`) |
| `puzzle_bgm` | string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Lethal Duel Puzzles (falls back to `duel_bgm` / `club_bgm`) |
| `victory_bgm` | string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Victory / Hall of Fame screen (falls back to `club_bgm`) |

### `art_sheets` object (optional)

| Key | Type | Default | Contract |
|---|---|---|---|
| `card_art` | string | `""` | Sprite sheet stem (`art/<stem>.png` + `.json`) for card art |
| `portraits` | string | `""` | Sprite sheet stem (`art/<stem>.png` + `.json`) for NPC portraits |
| `badges` | string | `""` | Sprite sheet stem (`art/<stem>.png` + `.json`) for club badges |
| `overworld` | string | `""` | Optional sprite sheet stem (`art/<stem>.png` + `.json`) for Hub stations and 4-dir overworld character sprites |

### `duplicate_refund` object (optional)

Currency refunded when a booster pull exceeds the player's maximum usable copies
(`max_copies_per_card`) of a non-land card. All values must be `>= 0`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `common` | integer | `10` | Must be `>= 0` |
| `uncommon` | integer | `25` | Must be `>= 0` |
| `rare` | integer | `50` | Must be `>= 0` |

## `palette.json`

All hex strings use **6 or 8 hex digits with no leading `#`** (`RRGGBB` or
`RRGGBBAA`), matching Labrador's `colour_from_hex()`.

| Key | Type | Contract |
|---|---|---|
| `name` | string | Non-empty palette label |
| `max_colors` | integer | `2` to `256` (target: `256`) |
| `bg_hex` | string | Background colour |
| `panel_hex` | string | Card / UI panel surface colour |
| `border_hex` | string | Frame border colour |
| `accent_hex` | string | Highlight / title colour |
| `text_hex` | string | Primary body text colour |

## `cards.json`

Root object: `{ "cards": [ ... ] }`.

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique card ID within pack |
| `name` | string | yes | Non-empty display name |
| `cost` | string | yes | Mana cost like `""`, `"R"`, `"1U"`, `"2BB"`, `"10G"` (uppercase `W`/`U`/`B`/`R`/`G` + optional generic digits) |
| `type` | string | yes | `"land"`, `"creature"`, `"sorcery"`, `"instant"`, `"artifact"`, or `"enchantment"` |
| `rarity` | string | no | `"common"`, `"uncommon"`, or `"rare"` (default `"common"`) |
| `subtypes` | string[] | no | Generic tribal/group tags (default `[]`) |
| `produces` | string | land only | Single mana color letter: `"W"`, `"U"`, `"B"`, `"R"`, or `"G"`. Land cards must define `produces` or non-empty `produces_colors`. Forbidden on non-lands. |
| `produces_colors` | string[] | land only | Mana color array (e.g. `["W", "G"]`) for dual/multi-color lands (default `[]`). Lands with 2+ colors are collectible and subject to `max_copies_per_card` (not unlimited basic lands). Forbidden on non-lands. |
| `enters_tapped` | boolean | no | Permanent enters the battlefield tapped (default `false`; e.g. tap-dual lands) |
| `color` | string | no | Optional color identity letter (`"W"`, `"U"`, `"B"`, `"R"`, or `"G"`) for tokens/colorless frames |
| `is_token` | boolean | no | Marks a creature template as an uncollectible token (default `false`; forbidden in decks/boosters/gallery) |
| `is_equipment` | boolean | no | Marks an `artifact` card as Equipment (default `false`; only valid when `type == "artifact"`) |
| `is_aura` | boolean | no | Marks an `enchantment` card as an Aura (default `false`; only valid when `type == "enchantment"`) |
| `equip_cost` | string | no | Mana cost string for activating Equip (default `""`; only valid when `is_equipment == true`, non-negative generic/colored) |
| `grants_power` | integer | no | Power bonus granted to equipped/enchanted creature (default `0`; only valid when `is_equipment || is_aura`) |
| `grants_toughness` | integer | no | Toughness bonus granted to equipped/enchanted creature (default `0`; only valid when `is_equipment || is_aura`) |
| `grants_keywords` | string[] | no | Keywords granted to equipped/enchanted creature (default `[]`; only valid when `is_equipment || is_aura`) |
| `power` | integer | creature | Must be `>= 0` (default `0`) |
| `toughness` | integer | creature | Must be `>= 1` (default `0` for non-creatures) |
| `ward_cost` | integer | no | Additional generic mana cost paid by an *opponent* when targeting this permanent (default `0`, must be `>= 0`) |
| `keywords` | string[] | no | `"flying"`, `"haste"`, `"first_strike"`, `"double_strike"`, `"vigilance"`, `"deathtouch"`, `"trample"`, `"lifelink"`, `"reach"`, `"menace"`, `"hexproof"`, `"indestructible"`, `"defender"`, `"flash"`, `"prowess"`, `"cant_attack"`, `"cant_block"` |
| `effect` | object | no | Composable spell effect (see below; mutually exclusive with non-empty `effects` and `modal_options`) |
| `effects` | object[] | no | Ordered list of composable effects for multi-effect spells (see below; default `[]`; mutually exclusive with `effect` and `modal_options`) |
| `has_x_cost` | boolean | no | Allows paying chosen generic `X >= 0` when cast (default `false`; pairs with `effect.use_x`) |
| `cycling_cost` | string | no | Optional mana cost for instant-speed Cycling (discard + pay to draw 1; default `""` = disabled) |
| `flashback_cost` | string | no | Optional mana cost for Flashback cast from graveyard, always exiling on leaving the stack (default `""` = disabled; valid only on `instant` / `sorcery`) |
| `modal_options` | object[] | no | Optional "Choose One" modes (`0` or `2..4` entries, each `{ "label", "effect" | "effects" }`; mutually exclusive with top-level `effect`/`effects`) |
| `additional_cost` | object | no | Optional pre-stack cost `{ "kind": "none" \| "sacrifice_creature" \| "discard_card", "count": int >= 1 }` |
| `saga_chapters` | object[] | no | Optional Saga chapters (valid only when `type == "enchantment"` and `!is_aura`; contiguous `chapter: 1..N` with non-empty `label` and `effect` or `effects`) |
| `static_buffs` | object[] | no | Continuous anthem / tribal lord bonuses while permanent is on the battlefield (see below; default `[]`) |
| `activated_abilities` | object[] | no | Activated abilities payable on battlefield permanents (see below; default `[]`) |
| `triggers` | object[] | no | Triggered abilities (see below; default `[]`) |
| `rules_text` | string | no | Short player-facing card text (default `""`) |
| `flavor_text` | string | no | Optional flavor line (default `""`) |
| `art` | string | no | Sprite frame name in the `card_art` sheet (default `""`; falls back to `id`) |

### `effect` object

Used for both spell `effect` and trigger `effect`.

| Key | Type | Required | Contract |
|---|---|---|---|
| `kind` | string | yes | `"none"`, `"deal_damage"`, `"destroy_creature"`, `"tap_creature"`, `"buff_until_eot"`, `"draw_cards"`, `"gain_life"`, `"add_plus_counters"`, `"create_tokens"`, `"exile_creature"`, `"counter_spell"`, `"deal_damage_all"`, `"destroy_all_creatures"`, `"bounce_creature"`, `"destroy_support"`, `"scry"`, `"mill"`, `"discard_opponent"`, `"reanimate_creature"`, `"return_from_graveyard"`, `"add_mana"`, `"fight"`, `"opponent_sacrifices"`, `"drain_life"`, or `"fetch_basic_land"` |
| `amount` | integer | no | Numeric amount (default `0`; used by `deal_damage`, `deal_damage_all`, `draw_cards`, `gain_life`, `add_plus_counters`, `create_tokens`, `scry`, `mill`, `discard_opponent`, `add_mana`, `opponent_sacrifices`, `drain_life`) |
| `use_x` | boolean | no | When `true`, substitutes the spell's chosen `X` value as the numeric amount (default `false`; requires `has_x_cost: true` on the card) |
| `power_delta` | integer | no | Power modifier (default `0`; used by `buff_until_eot`) |
| `toughness_delta` | integer | no | Toughness modifier (default `0`; used by `buff_until_eot`) |
| `target` | string | no | `"default_target"`, `"self"`, `"creature"`, `"friendly_creature"`, or `"any"` (default `"default_target"`) |
| `token_id` | identifier string | `create_tokens` only | Card ID of a creature card in `cards.json` with `is_token: true` |
| `mana_color` | string | `add_mana` only | Mana color letter `"W"`, `"U"`, `"B"`, `"R"`, or `"G"` produced by `add_mana` |

Effect validation rules (`world::validate_pack`):
- `add_plus_counters` requires `amount >= 1` and forbids `target: "any"`.
- `create_tokens` requires `amount >= 1`, `target: "default_target"`, and a `token_id` referencing a creature card with `is_token: true`. Non-`create_tokens` effects must omit `token_id`.
- `exile_creature` allows `target` in `{"default_target", "creature", "friendly_creature"}` (forbids `"any"` and `"self"`).
- `counter_spell` requires `target: "default_target"` (targets a spell on the stack).
- `deal_damage_all`, `scry`, `mill`, `discard_opponent`, and `add_mana` require `amount >= 1`.
- `bounce_creature`, `destroy_support`, `reanimate_creature`, and `return_from_graveyard` resolve cleanly against legal permanents/graveyard targets.
- `fight` uses 1-target selection on creature triggers/abilities and 2-step friendly → enemy creature targeting on spells.
- `opponent_sacrifices` auto-sacrifices when the opponent controls 1 creature and prompts `PendingSacrifice` when they control 2+.
- `drain_life` requires `amount >= 1` (deals damage to opponent and gains that much life).
- `fetch_basic_land` searches the library for a basic land and puts it onto the battlefield tapped (using `PendingLandFetch` when multiple basic colors exist).
- `target: "self"` is only allowed on `"when_enters"` and `"when_attacks"` triggers (forbidden on
  non-trigger spells and on `"when_dies"` triggers).
- `deal_damage`, `draw_cards`, and `gain_life` require `amount >= 1`.
- Cards and activated abilities may specify either `effect` or non-empty `effects`, not both.

### `static_buffs` entry object (optional, v2.0)

| Key | Type | Required | Contract |
|---|---|---|---|
| `scope` | string | no | `"other_friendly_creatures"`, `"all_friendly_creatures"`, or `"friendly_subtype"` (default `"other_friendly_creatures"`) |
| `subtype` | string | when `scope == "friendly_subtype"` | Subtype tag matched case-insensitively |
| `power_delta` | integer | no | Continuous power bonus (default `0`) |
| `toughness_delta` | integer | no | Continuous toughness bonus (default `0`) |
| `keywords` | string[] | no | Continuous keywords granted (default `[]`) |

### `activated_abilities` entry object (optional, v2.0)

| Key | Type | Required | Contract |
|---|---|---|---|
| `label` | string | no | Short button label shown in UI (default `""`) |
| `mana_cost` | string | no | Mana payment cost (default `""`) |
| `tap` | boolean | no | Requires tapping source permanent (default `false`) |
| `sacrifice_self` | boolean | no | Sacrifices source permanent as cost (default `false`) |
| `once_per_turn` | boolean | no | Limit one activation per turn (default `false`) |
| `sorcery_speed` | boolean | no | Main phase, empty stack, own turn only (default `false`) |
| `effect` | object | no | Single composable effect (mutually exclusive with non-empty `effects`) |
| `effects` | object[] | no | Ordered composable effects (default `[]`) |

### `triggers` entry object

| Key | Type | Required | Contract |
|---|---|---|---|
| `event` | string | yes | `"when_enters"`, `"when_dies"`, `"when_attacks"`, `"when_deals_combat_damage"`, `"at_upkeep"`, `"at_end_step"`, `"when_cast_noncreature"`, `"when_gains_life"`, or `"when_any_creature_dies"` |
| `effect` | object | yes | Composable `effect` object (validated with trigger rules above) |

## `decks.json`

Root object: `{ "decks": [ ... ] }`.

Each deck object:
- `id` (identifier string, unique)
- `name` (string, non-empty)
- `cards` (array of `{ "card_id": identifier string, "count": integer >= 1 }`)

Validation rules:
- Every `card_id` must exist in `cards.json`.
- Total expanded card count must be `>= min_deck_size`.
- Basic lands (`type: "land"` with `produces_colors.size() <= 1`) are exempt from `max_copies_per_card` and unlimited in deckbuilding. Multi-color dual lands (`produces_colors.size() >= 2`) are collectible and capped at `max_copies_per_card`.

## `clubs.json`

Root object: `{ "clubs": [ ... ] }`.

Each club object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique club ID |
| `name` | string | yes | Non-empty club name |
| `badge_name` | string | yes | Non-empty badge label |
| `required_badges` | integer | no | Badges needed to unlock club (default `0`, must be `>= 0`) |
| `is_champion` | boolean | no | Marks the final Champion club (default `false`) |
| `badge_art` | string | no | Sprite frame name in `badges` sheet (default `""`; falls back to club `id`) |
| `modifier` | string | no | Optional club-wide `DuelModifier`: `"none"` (default), `"pauper"`, `"singleton"`, `"turbo_mana"`, `"fast_start"`, `"emblem_power"`, or `"emblem_draw"` |
| `npcs` | object[] | yes | Array of NPC objects (see below) |

Each NPC object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique NPC ID across the entire pack |
| `name` | string | yes | Non-empty display name |
| `title` | string | yes | Non-empty role/title subtitle |
| `role` | string | no | `"member"`, `"leader"`, or `"champion"` (default `"member"`) |
| `portrait` | string | no | Sprite frame name in `portraits` sheet (default `""`; falls back to NPC `id`) |
| `deck_id` | identifier string | yes | Must exist in `decks.json` |
| `rematch_deck_id` | string | no | Optional harder deck ID in `decks.json` used when challenging a beaten Leader/Champion with `REMATCH ★` (default `""`) |
| `ai_tier` | string | no | Optional AI difficulty override: `"rookie"`, `"veteran"`, or `"master"` (defaults by club tier) |
| `greeting` | string | yes | Non-empty pre-duel line |
| `rematch_greeting` | string | no | Optional greeting shown when `REMATCH ★` is toggled (default `""`) |
| `victory_line` | string | no | Post-duel line shown when the player wins (default `""`) |
| `defeat_line` | string | no | Post-duel line shown when the player loses (default `""`) |
| `reward_currency` | integer | yes | Must be `>= 0` |
| `reward_booster_id` | string | no | Optional booster ID awarded on victory (default `""`; if non-empty, must match a loaded or synthesized booster ID) |

## `boosters.json` (optional)

Root object: `{ "boosters": [ ... ] }`.

Each booster object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique booster ID |
| `name` | string | yes | Non-empty display name |
| `price` | integer | yes | Shop price in pack currency (must be `>= 0`) |
| `required_badges` | integer | no | Badges needed to unlock in shop (default `0`, must be `>= 0`) |
| `slots` | object[] | yes | Non-empty array of slot objects (see below) |

Each slot object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `rarity` | string | yes | `"common"`, `"uncommon"`, or `"rare"` |
| `count` | integer | yes | Number of cards drawn from this slot (must be `>= 1`) |
| `colors` | string[] | no | Optional mana color filter (`"W"`, `"U"`, `"B"`, `"R"`, `"G"`; default `[]` = any color) |

Slot validation:
- Each slot must match at least one **non-land** card of the specified `rarity`
  (and if `colors` is non-empty, containing at least one of those colors in its
  mana cost).

### Default booster synthesis when omitted

If `boosters.json` does not exist in the pack directory and the pack contains at
least one non-land card, `world::synthesize_default_boosters(...)` automatically
creates a safe fallback booster:
- `id`: `"core_booster"`, `name`: `"Core Booster"`, `price`: `100`,
  `required_badges`: `0`.
- `common` slot: `count` `3` if the pack has any non-land uncommon or rare cards,
  or `5` if it only has commons (omitted if no non-land commons exist).
- `uncommon` slot: `count` `1` (if any non-land uncommon exists).
- `rare` slot: `count` `1` (if any non-land rare exists).
- Synthesized slots leave `colors` empty (any color).

## `puzzles.json` (optional)

Root object: `{ "puzzles": [ ... ] }`.

Each puzzle object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique puzzle ID within the pack |
| `title` | string | yes | Non-empty display title |
| `difficulty` | string | yes | `"easy"`, `"medium"`, or `"hard"` |
| `description` | string | no | Short puzzle premise (default `""`) |
| `hint` | string | no | Optional on-demand hint text (default `""`) |
| `reward_currency` | integer | no | One-time currency reward on first solve (default `25`, must be `>= 0`) |
| `turn_limit` | integer | no | Turns allowed to win (default `1`, must be `>= 1`) |
| `starting_phase` | string | no | Optional starting match phase |
| `opponent_ai_tier` | string | no | `"rookie"`, `"veteran"`, or `"master"` (default `"master"`) |
| `player` | object | yes | Starting player side setup (see below) |
| `opponent` | object | yes | Starting opponent side setup (see below) |

Each side setup object (`player` / `opponent`):

| Key | Type | Required | Contract |
|---|---|---|---|
| `life` | integer | no | Starting life total (default `20`) |
| `hand` | string[] | no | Card IDs in hand (default `[]`) |
| `battlefield` | object[] | no | Permanent setup objects (default `[]`) |
| `graveyard` | string[] | no | Card IDs in graveyard (default `[]`) |
| `library` | string[] | no | Ordered card IDs in library (default `[]`) |

Each battlefield permanent setup object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `card_id` | identifier string | yes | Valid card ID from `cards.json` |
| `tapped` | boolean | no | Starts tapped (default `false`) |
| `summoning_sick` | boolean | no | Starts with summoning sickness (default `false`) |
| `plus_one_counters` | integer | no | Starting `+1/+1` counters (default `0`) |
| `damage` | integer | no | Starting marked damage (default `0`) |
| `attached_to_index` | integer | no | Optional 0-based index of host permanent on the same side (default `-1`) |
| `is_token` | boolean | no | Marks permanent as a token (default `false`) |

## Optional `art/` and `audio/` assets

### `art/` (PNG + Labrador `SpriteSheet` JSON)

- Sprite sheets referenced in `pack.json` (`art_sheets.card_art`,
  `art_sheets.portraits`, `art_sheets.badges`) are loaded dynamically via
  Labrador's `AssetManifest` when both `art/<stem>.png` and `art/<stem>.json`
  exist. Missing sheets are skipped cleanly without failing pack load.
- PNG textures must stay **<= 256 colors** (pixel-art palette discipline) and
  are rendered with `TextureFilter::point`. **Do not use `.dds`/S3TC** — mobile
  GPUs and WebGL2 browsers often lack desktop block compression.
- Each `<stem>.json` uses Labrador's `SpriteSheet` format:

```json
{
  "sprite_frames": [
    {
      "name": "frame_id",
      "position": { "x": 0, "y": 0 },
      "size": { "w": 48, "h": 32 }
    }
  ]
}
```

- Frame lookup keys default to each card's `id`, NPC's `id`, or club's `id` when
  `art`, `portrait`, or `badge_art` is omitted. Missing individual frames fall
  back gracefully to procedural drawing.

### `audio/` (Ogg Vorbis `.ogg` streams)

- Optional looping background music streams referenced by stem in `pack.json`
  (`audio.club_bgm`, `audio.duel_bgm`, `audio.boss_bgm`, `audio.cup_bgm`,
  `audio.puzzle_bgm`, `audio.victory_bgm`) are queued as streaming `"music"`
  entries from `audio/<stem>.ogg`. Optional stems fall back cleanly to
  `duel_bgm` / `club_bgm` when omitted.
- In browser builds, audio playback unlocks on the first user tap/click.
