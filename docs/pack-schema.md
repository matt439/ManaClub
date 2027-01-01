# ManaClub — Content Pack Schema (v1, backward-compatible additive)

Every pack is a directory containing five required JSON files plus optional
`boosters.json`, `puzzles.json`, `art/`, and `audio/` assets. The schema is
**backward-compatible additive v1** (`"schema_version": 1`): existing packs that
contain only the five core JSON files continue loading unchanged with safe
defaults.

`ManaClubPackLoader` enforces `reject_unknown_keys(...)` on every JSON object,
bounds JSON file sizes (`<= 4 MiB`, nesting depth `<= 32`), validates ASCII
slugs (`world::is_valid_slug()`: `[a-z0-9_-]+`, 1–64 characters; `.`, `..`, `/`,
`\`, `:` forbidden) on pack IDs and asset stems, and runs
`world::validate_pack(...)` after loading. During `discover_staged_packs()`,
pack directories are checked for path containment and symlink rejection, and
malformed or duplicate packs are quarantined (`valid = false`) instead of
crashing startup.

For a step-by-step walkthrough creating, validating, and balancing a new pack,
see [docs/pack-quickstart.md](pack-quickstart.md).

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
├── art/               # optional (<=256-color PNG + Labrador SpriteSheet JSON)
└── audio/             # optional (Ogg Vorbis .ogg music streams)
```

## `pack.json`

| Key | Type | Required | Contract |
|---|---|---|---|
| `schema_version` | integer | yes | Must be `1` |
| `id` | slug string | yes | Non-empty unique ASCII slug (`[a-z0-9_-]+`, 1–64 chars); must match directory name |
| `display_name` | string | yes | Non-empty title shown on the portrait header |
| `currency_name` | string | yes | Non-empty reward currency label |
| `min_deck_size` | integer | yes | Must be `>= 1` (standard: `40`) |
| `max_copies_per_card` | integer | yes | Must be `>= 1` (standard: `4`; exempt for basic lands) |
| `max_creature_slots` | integer | no | Fixed battlefield creature slot cap per side (default `4`, must be `>= 1`). Same-name tokens stack into 1 slot. |
| `max_support_slots` | integer | no | Fixed battlefield support (artifact/enchantment) slot cap per side (default `4`, must be `>= 1`). |
| `starter_decks` | string[] | yes | Non-empty list of valid deck IDs from `decks.json` |
| `audio` | object | no | Optional BGM asset stems (see below; each non-empty value must be a valid ASCII slug) |
| `art_sheets` | object | no | Optional sprite sheet asset stems (see below; each non-empty value must be a valid ASCII slug) |
| `duplicate_refund` | object | no | Optional duplicate-copy refund amounts (see below) |
| `singles_pricing` | object | no | Optional default Singles Shop prices by rarity (see below) |

### `audio` object (optional)

| Key | Type | Default | Contract |
|---|---|---|---|
| `club_bgm` | slug string | `""` | Music stem loaded from `audio/<stem>.ogg` for club/menu screens |
| `duel_bgm` | slug string | `""` | Music stem loaded from `audio/<stem>.ogg` for duels |
| `boss_bgm` | slug string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Champion / Rematch / Cup Final duels (falls back to `duel_bgm`) |
| `cup_bgm` | slug string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Knockout Cup / Limited Gauntlet screens (falls back to `duel_bgm` / `club_bgm`) |
| `puzzle_bgm` | slug string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Lethal Duel Puzzles (falls back to `duel_bgm` / `club_bgm`) |
| `victory_bgm` | slug string | `""` | Optional music stem loaded from `audio/<stem>.ogg` for Victory / Hall of Fame screen (falls back to `club_bgm`) |

### `art_sheets` object (optional)

| Key | Type | Default | Contract |
|---|---|---|---|
| `card_art` | slug string | `""` | Sprite sheet stem (`art/<stem>.png` + `.json`) for card art |
| `portraits` | slug string | `""` | Sprite sheet stem (`art/<stem>.png` + `.json`) for NPC portraits |
| `badges` | slug string | `""` | Sprite sheet stem (`art/<stem>.png` + `.json`) for club badges |
| `overworld` | slug string | `""` | Optional sprite sheet stem (`art/<stem>.png` + `.json`) for Hub stations and 4-dir overworld character sprites |

### `duplicate_refund` object (optional)

Currency refunded when a booster pull exceeds the player's maximum usable copies
(`max_copies_per_card`) of a collectible card. All values must be `>= 0`. To
prevent positive currency arbitrage, keep the maximum refund value of a booster
below its single-pack and 5-pack bulk-discounted (`10%` off) prices.

| Key | Type | Default | Contract |
|---|---|---|---|
| `common` | integer | `10` | Must be `>= 0` (the built-in `demo` pack uses `8`) |
| `uncommon` | integer | `25` | Must be `>= 0` (the built-in `demo` pack uses `20`) |
| `rare` | integer | `50` | Must be `>= 0` (the built-in `demo` pack uses `40`) |

### `singles_pricing` object (optional)

Default currency prices for buying individual collectible cards in the Shop's
Singles tab (overridable per card with `cards[].single_price`). All values must
be `>= 1`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `common` | integer | `40` | Must be `>= 1` |
| `uncommon` | integer | `100` | Must be `>= 1` |
| `rare` | integer | `220` | Must be `>= 1` |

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
| `subtypes` | string[] | no | Generic tribal/group tags (default `[]`; matched case-sensitively by `static_buffs[].subtype`) |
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
| `has_x_cost` | boolean | no | Allows paying chosen generic `X >= 0` when cast (default `false`; pairs with `effect.use_x` on cast spell/modal effects) |
| `cycling_cost` | string | no | Optional mana cost for instant-speed Cycling (discard + pay to draw 1; default `""` = disabled) |
| `flashback_cost` | string | no | Optional mana cost for Flashback cast from graveyard, always exiling on leaving the stack (default `""` = disabled; valid only on `instant` / `sorcery`) |
| `modal_options` | object[] | no | Optional "Choose One" modes (`0` or `2..4` entries, each `{ "label" (non-empty), "effect" | "effects" }`; mutually exclusive with top-level `effect`/`effects`) |
| `additional_cost` | object | no | Optional pre-stack cost `{ "kind": "none" | "sacrifice_creature" | "discard_card", "count": int >= 1 }` |
| `saga_chapters` | object[] | no | Optional Saga chapters (valid only when `type == "enchantment"` and `!is_aura`; contiguous `chapter: 1..N`, non-empty `label`, and `effect` or `effects`) |
| `static_buffs` | object[] | no | Continuous anthem / lord bonuses while permanent is on the battlefield (see below; default `[]`; valid only on creatures or non-aura/non-equipment supports) |
| `activated_abilities` | object[] | no | Activated abilities payable on battlefield permanents (see below; default `[]`; forbidden on lands) |
| `triggers` | object[] | no | Triggered abilities (see below; default `[]`) |
| `rules_text` | string | no | Short player-facing card text (default `""`; `lint_pack` warns if empty on non-vanilla cards) |
| `flavor_text` | string | no | Optional flavor line (default `""`) |
| `art` | slug string | no | Sprite frame name in the `card_art` sheet (default `""`; falls back to `id`; must be a valid ASCII slug when non-empty) |
| `single_price` | integer | no | Optional per-card Singles Shop price override (default `-1` = use `singles_pricing.<rarity>`; when specified must be `>= 0`) |
| `purchasable_single` | boolean | no | Controls whether the card can be purchased individually in the Singles Shop (default `true`) |

### `effect` object

Used for spell `effect`/`effects`, `modal_options`, `saga_chapters`,
`activated_abilities`, and `triggers`.

| Key | Type | Required | Contract |
|---|---|---|---|
| `kind` | string | yes | `"none"`, `"deal_damage"`, `"destroy_creature"`, `"tap_creature"`, `"buff_until_eot"`, `"draw_cards"`, `"gain_life"`, `"add_plus_counters"`, `"create_tokens"`, `"exile_creature"`, `"counter_spell"`, `"deal_damage_all"`, `"destroy_all_creatures"`, `"bounce_creature"`, `"destroy_support"`, `"scry"`, `"mill"`, `"discard_opponent"`, `"reanimate_creature"`, `"return_from_graveyard"`, `"add_mana"`, `"fight"`, `"opponent_sacrifices"`, `"drain_life"`, or `"fetch_basic_land"` |
| `amount` | integer | no | Numeric amount (default `0`; used by `deal_damage`, `deal_damage_all`, `draw_cards`, `gain_life`, `add_plus_counters`, `create_tokens`, `scry`, `mill`, `discard_opponent`, `add_mana`, `opponent_sacrifices`, `drain_life`) |
| `use_x` | boolean | no | When `true`, substitutes the spell's chosen `X` value as the numeric amount (default `false`; only allowed on cast spell/modal effects when the card has `has_x_cost: true` — forbidden on triggers, activated abilities, and saga chapters) |
| `power_delta` | integer | no | Power modifier (default `0`; used by `buff_until_eot`) |
| `toughness_delta` | integer | no | Toughness modifier (default `0`; used by `buff_until_eot`) |
| `target` | string | no | `"default_target"`, `"self"`, `"creature"`, `"friendly_creature"`, or `"any"` (default `"default_target"`) |
| `token_id` | identifier string | `create_tokens` only | Card ID of a creature card in `cards.json` with `is_token: true` |
| `mana_color` | string | `add_mana` only | Mana color letter `"W"`, `"U"`, `"B"`, `"R"`, or `"G"` produced by `add_mana` |

Effect validation rules (`world::validate_pack` / `world::lint_pack`):
- `add_plus_counters` requires `amount >= 1` (or `>= 0` with `use_x: true`) and forbids `target: "any"`.
- `deal_damage`, `deal_damage_all`, `draw_cards`, `gain_life`, `mill`, `discard_opponent`, and `drain_life` require `amount >= 1` (or `>= 0` with `use_x: true`).
- `scry` requires `amount` in `[1, 5]` (or `>= 0` with `use_x: true`).
- `create_tokens` requires `amount` in `[1, 20]` (or `[0, 20]` with `use_x: true`; `world::max_tokens_per_effect = 20`), `target: "default_target"`, and a `token_id` referencing a creature card with `is_token: true`. Non-`create_tokens` effects must omit `token_id`.
- `add_mana` requires `amount >= 1` and a `mana_color`. Non-`add_mana` effects must omit `mana_color`.
- `exile_creature`, `bounce_creature`, `destroy_support`, and `fight` forbid `target: "any"` and `target: "self"`. `fight` uses 1-target selection on creature triggers/abilities and 2-step friendly → enemy creature targeting on spells.
- `counter_spell`, `destroy_all_creatures`, `reanimate_creature`, `return_from_graveyard`, `opponent_sacrifices`, and `fetch_basic_land` require `target: "default_target"`.
- `opponent_sacrifices` requires `amount >= 0` (auto-sacrifices when the opponent controls 1 creature and prompts `PendingSacrifice` when they control 2+).
- `fetch_basic_land` searches the library for a basic land and puts it onto the battlefield tapped (using `PendingLandFetch` when multiple basic colors exist).
- `target: "self"` is only allowed on non-`when_dies` triggers (forbidden on non-trigger spells and on `"when_dies"` triggers).
- Any single `effect` is mutually exclusive with a non-empty `effects` array on cards, `modal_options`, `saga_chapters`, and `activated_abilities`.
- Each `effects` list allows **at most one targeted sub-effect** (`deal_damage`, `destroy_creature`, `tap_creature`, `buff_until_eot`, `add_plus_counters`, `exile_creature`, `counter_spell`, `bounce_creature`, `destroy_support`, `reanimate_creature`, `return_from_graveyard`, or `fight`).

### `static_buffs` entry object (optional, v2.0)

At least one of `power_delta`, `toughness_delta`, or `keywords` must be non-zero
/ non-empty. Only valid on creatures or non-aura, non-equipment supports.

| Key | Type | Required | Contract |
|---|---|---|---|
| `scope` | string | no | `"friendly_creatures"`, `"other_friendly_creatures"` (default), `"all_creatures"`, or `"opponent_creatures"` |
| `subtype` | string | no | Optional subtype filter matched **case-sensitively** (default `""` = all creatures matching `scope`) |
| `power_delta` | integer | no | Continuous power bonus (default `0`) |
| `toughness_delta` | integer | no | Continuous toughness bonus (default `0`) |
| `keywords` | string[] | no | Continuous keywords granted (default `[]`) |

### `activated_abilities` entry object (optional, v2.0)

Forbidden on `land` cards. Each entry must define either `effect` or a non-empty
`effects` array (not both).

| Key | Type | Required | Contract |
|---|---|---|---|
| `label` | string | **yes** | Required non-empty short button label shown in UI (`pack_loader.cpp` rejects missing `label`; `validate_pack` rejects empty `label`) |
| `mana_cost` | string | no | Mana payment cost (default `""`; generic and colored values must be `>= 0`) |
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
- Every `card_id` must exist in `cards.json` and must not have `is_token: true`.
- Total expanded card count must be `>= min_deck_size`. For player custom decks
  and share codes, `world::max_total_deck_cards(pack)` enforces
  `clamp(min_deck_size * 4, 250, 10000)`. `world::expand_deck()` caps expansion
  at `4096` cards as a safety bound.
- Basic lands (`type: "land"` with `produces_colors.size() <= 1`) are exempt
  from `max_copies_per_card` and unlimited in deckbuilding. Multi-color dual
  lands (`produces_colors.size() >= 2`) are collectible and capped at
  `max_copies_per_card`.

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
| `badge_art` | slug string | no | Sprite frame name in `badges` sheet (default `""`; falls back to club `id`; must be a valid ASCII slug when non-empty) |
| `modifier` | string | no | Optional club-wide `DuelModifier`: `"none"` (default), `"pauper"`, `"singleton"`, `"turbo_mana"`, `"fast_start"`, `"emblem_power"`, or `"emblem_draw"` |
| `npcs` | object[] | yes | Array of NPC objects (see below) |

Each NPC object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique NPC ID across the entire pack |
| `name` | string | yes | Non-empty display name |
| `title` | string | yes | Non-empty role/title subtitle |
| `role` | string | no | `"member"`, `"leader"`, or `"champion"` (default `"member"`) |
| `portrait` | slug string | no | Sprite frame name in `portraits` sheet (default `""`; falls back to NPC `id`; must be a valid ASCII slug when non-empty) |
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
| `price` | integer | yes | Shop price in pack currency (must be `>= 0`; engine applies a `10%` bulk discount at `5+` packs in `open_boosters_bulk()`) |
| `required_badges` | integer | no | Badges needed to unlock in shop (default `0`, must be `>= 0`) |
| `slots` | object[] | yes | Non-empty array of slot objects (see below) |

Each slot object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `rarity` | string | yes | `"common"`, `"uncommon"`, or `"rare"` |
| `count` | integer | yes | Number of cards drawn from this slot (must be `>= 1`) |
| `colors` | string[] | no | Optional mana color filter (`"W"`, `"U"`, `"B"`, `"R"`, `"G"`; default `[]` = any color) |
| `allow_colorless` | boolean | no | When `colors` is non-empty, allows non-land cards with zero colored mana pips to match this slot (default `false`) |
| `allow_dual_lands` | boolean | no | Allows collectible multi-color lands (`produces_colors.size() >= 2`) to match this slot when rarity (and optional `colors` intersection) match (default `false`) |

Slot validation (`world::card_matches_booster_slot`):
- Token cards (`is_token: true`) and basic lands (`produces_colors.size() <= 1`)
  never match any slot.
- Multi-color lands (`produces_colors.size() >= 2`) match only when
  `allow_dual_lands` is `true` (and if `colors` is non-empty, at least one
  produced color appears in `colors`).
- Non-land colorless cards (zero colored pips) match when `colors` is empty or
  `allow_colorless` is `true`.
- Every slot must match at least one eligible card in `cards.json`.
- At runtime, booster pulls bias toward unowned copies and apply pity timers
  (`pity_uncommon_threshold = 4`, `pity_rare_threshold = 5`).

### Default booster synthesis when omitted

If `boosters.json` does not exist in the pack directory and the pack contains at
least one non-land, non-token card, `world::synthesize_default_boosters(...)`
automatically creates a safe fallback booster:
- `id`: `"core_booster"`, `name`: `"Core Booster"`, `price`: `100`,
  `required_badges`: `0`.
- `common` slot: `count` `3` if the pack has any non-land uncommon or rare cards,
  or `5` if it only has commons (omitted if no non-land commons exist).
- `uncommon` slot: `count` `1` (if any non-land uncommon exists).
- `rare` slot: `count` `1` (if any non-land rare exists).
- Synthesized slots leave `colors` empty and `allow_colorless`/`allow_dual_lands`
  `false`.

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
| `starting_phase` | string | no | Starting match phase (default `"main_1"`). Accepted values from `parse_phase()`: `"mulligan"`, `"untap"`, `"upkeep"`, `"draw"`, `"main_1"`, `"combat_attackers"`, `"combat_blockers"`, `"combat_first_strike_damage"`, `"combat_damage"`, `"main_2"`, `"end"`, `"cleanup"`. |
| `opponent_ai_tier` | string | no | `"rookie"`, `"veteran"`, or `"master"` (default `"master"`) |
| `player` | object | yes | Starting player side setup (see below) |
| `opponent` | object | yes | Starting opponent side setup (see below) |

Each side setup object (`player` / `opponent`):

| Key | Type | Required | Contract |
|---|---|---|---|
| `life` | integer | no | Starting life total (default `20`, must be `> 0`) |
| `hand` | string[] | no | Non-token card IDs in hand (default `[]`) |
| `battlefield` | object[] | no | Permanent setup objects (default `[]`; instants/sorceries forbidden) |
| `graveyard` | string[] | no | Non-token card IDs in graveyard (default `[]`) |
| `library` | string[] | no | Ordered non-token card IDs in library (default `[]`) |

Each battlefield permanent setup object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `card_id` | identifier string | yes | Valid permanent card ID from `cards.json` (`instant`/`sorcery` forbidden) |
| `tapped` | boolean | no | Starts tapped (default `false`) |
| `summoning_sick` | boolean | no | Starts with summoning sickness (default `false`) |
| `plus_one_counters` | integer | no | Starting `+1/+1` counters (default `0`, must be `>= 0`) |
| `damage` | integer | no | Starting marked damage (default `0`, must be `>= 0`) |
| `attached_to_index` | integer | no | Optional 0-based index of a non-attached host **creature** on the same side (default `-1`; only valid on Auras and Equipment; cannot self-reference) |
| `is_token` | boolean | no | Marks permanent as a token (default `false`) |

## Optional `art/` and `audio/` assets

### `art/` (PNG + Labrador `SpriteSheet` JSON)

- Sprite sheets referenced in `pack.json` (`art_sheets.card_art`,
  `art_sheets.portraits`, `art_sheets.badges`, `art_sheets.overworld`) are
  loaded dynamically via Labrador's `AssetManifest` when both `art/<stem>.png`
  and `art/<stem>.json` exist. Missing sheets are skipped cleanly without
  failing pack load (all non-empty stems must still be valid ASCII slugs).
- PNG textures must stay **<= 256 unique RGBA colors** (pixel-art palette
  discipline; enforced as an error by `ManaClubPackValidator`, with a warning
  if color count exceeds `palette.max_colors`) and are rendered with
  `TextureFilter::point`. **Do not use `.dds`/S3TC** — mobile GPUs and WebGL2
  browsers often lack desktop block compression.
- Each `<stem>.json` uses Labrador's `SpriteSheet` format (accepting root keys
  `sprite_frames` and optional `animation_strips`):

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

- Frame lookup keys for `card_art`, `portraits`, and `badges` default to each
  card's `id`, NPC's `id`, or club's `id` when `art`, `portrait`, or `badge_art`
  is omitted. Missing individual frames fall back gracefully to procedural
  drawing.

#### `art_sheets.overworld` frame contract

`PackAssets::load()` resolves the following **41 frame names** from
`art_sheets.overworld` (any missing frame falls back to procedural drawing):

- **Walkable character sprites (32 frames):**
  `{player|npc_member|npc_leader|npc_champion}_{down|up|left|right}_{0|1}`
  (for example, `player_down_0`, `player_down_1`, `npc_leader_left_0`,
  `npc_champion_up_1`).
- **Central Hub station sprites (9 frames):**
  `station_shop`, `station_deck`, `station_tournament`, `station_trophy`,
  `station_directory`, `station_limited`, `station_puzzles`,
  `station_bounties`, `station_skirmish`.

### `audio/` (Ogg Vorbis `.ogg` streams)

- Optional looping background music streams referenced by stem in `pack.json`
  (`audio.club_bgm`, `audio.duel_bgm`, `audio.boss_bgm`, `audio.cup_bgm`,
  `audio.puzzle_bgm`, `audio.victory_bgm`) are queued as streaming `"music"`
  entries from `audio/<stem>.ogg`. Optional stems fall back cleanly to
  `duel_bgm` / `club_bgm` when omitted.
- In browser builds, audio playback unlocks on the first user tap/click.
