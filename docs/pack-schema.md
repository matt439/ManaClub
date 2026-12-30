# ManaClub — Content Pack Schema (v1)

Every pack is a directory containing five JSON files. `ManaClubPackLoader`
enforces `reject_unknown_keys(...)` on every object and runs
`world::validate_pack(...)` after loading. Any unknown key, wrong type, broken
reference, or rule violation throws loudly naming the file and offending ID.

## Required files

```text
<pack_id>/
├── pack.json
├── palette.json
├── cards.json
├── decks.json
└── clubs.json
```

## `pack.json`

| Key | Type | Contract |
|---|---|---|
| `schema_version` | integer | Must be `1` |
| `id` | string | Non-empty unique pack ID (match directory name) |
| `display_name` | string | Non-empty title shown on the portrait header |
| `currency_name` | string | Non-empty reward currency label |
| `min_deck_size` | integer | Positive integer (default standard: `40`) |
| `max_copies_per_card` | integer | Positive integer (default standard: `4`; exempt for lands) |
| `starter_decks` | string[] | Non-empty list of valid deck IDs from `decks.json` |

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
| `id` | string | yes | Unique card ID within pack |
| `name` | string | yes | Non-empty display name |
| `cost` | string | yes | Mana cost like `""`, `"R"`, `"1U"`, `"2BB"`, `"10G"` (uppercase `W`/`U`/`B`/`R`/`G` + optional generic digits) |
| `type` | string | yes | `"land"`, `"creature"`, `"sorcery"`, or `"instant"` |
| `subtypes` | string[] | no | Generic tribal/group tags (default `[]`) |
| `produces` | string | land only | Single mana color letter: `"W"`, `"U"`, `"B"`, `"R"`, or `"G"` |
| `power` | integer | creature | Must be `>= 0` |
| `toughness` | integer | creature | Must be `>= 1` |
| `keywords` | string[] | no | `"flying"`, `"haste"`, `"first_strike"`, `"vigilance"`, `"deathtouch"` |
| `effect` | object | no | Composable spell effect (see below) |
| `rules_text` | string | no | Short player-facing card text |
| `flavor_text` | string | no | Optional flavor line |

### `effect` object

| Key | Type | Contract |
|---|---|---|
| `kind` | string | `"deal_damage"`, `"destroy_creature"`, `"tap_creature"`, `"buff_until_eot"`, `"draw_cards"`, or `"gain_life"` |
| `amount` | integer | Numeric amount (used by `deal_damage`, `draw_cards`, `gain_life`) |
| `power_delta` | integer | Power modifier (used by `buff_until_eot`) |
| `toughness_delta` | integer | Toughness modifier (used by `buff_until_eot`) |

## `decks.json`

Root object: `{ "decks": [ ... ] }`.

Each deck object:
- `id` (string, unique)
- `name` (string, non-empty)
- `cards` (array of `{ "card_id": string, "count": integer > 0 }`)

Validation rules:
- Every `card_id` must exist in `cards.json`.
- Total expanded card count must be `>= min_deck_size`.
- Non-land cards must not exceed `max_copies_per_card`.

## `clubs.json`

Root object: `{ "clubs": [ ... ] }`.

Each club object:
- `id` (string, unique)
- `name` (string, non-empty)
- `badge_name` (string, non-empty)
- `npcs` (array of NPC objects):
  - `id` (string, unique across the pack)
  - `name` (string, non-empty)
  - `title` (string, non-empty)
  - `deck_id` (string, must exist in `decks.json`)
  - `greeting` (string, non-empty)
  - `reward_currency` (integer, `>= 0`)
