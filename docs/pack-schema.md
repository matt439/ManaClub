# ManaClub — Content Pack Schema (v1, backward-compatible additive)

Every pack is a directory containing five required JSON files plus optional
`boosters.json`, `puzzles.json`, `achievements.json`, `bounties.json`,
`quests.json`, `rivals.json`, `beats.json`, `spire.json`, `tutorial.json`,
`locales/`, `art/`, and `audio/` assets. The schema is **backward-compatible
additive v1** (`"schema_version": 1`): existing packs that contain only the five
core JSON files continue loading unchanged with safe defaults.

`ManaClubPackLoader` uses the declarative C++20 codec (`game/json_codec.h`),
enforces `reject_unknown_keys(...)` on every JSON object, bounds JSON file
sizes (`<= 4 MiB`, nesting depth `<= 32`), validates ASCII slugs
(`world::is_valid_slug()`: `[a-z0-9_-]+`, 1–64 characters; `.`, `..`, `/`, `\`,
`:` forbidden) on pack IDs, catalog IDs, and asset stems, and runs
`world::lint_pack(...)` / `world::validate_pack(...)` after loading.

During `discover_staged_packs()`, ManaClub scans `<content_root>/packs/*` and
(by default) merges `<executable_directory>/packs/*`,
`<user_save_directory("ManaClub")>/packs/*`, the `MANACLUB_PACKS_DIR`
environment variable, and any `--packs-dir` / `MANACLUB_EXTRA_PACKS_DIR` root
(`source`: `"bundled"`, `"executable"`, `"user"`, `"env"`, `"extra"`). Pack
directories and files are checked for path containment and symlink rejection;
malformed or duplicate packs are quarantined (`valid = false`) instead of
crashing startup. Runtime pack selection persists to
`<user_save_directory("ManaClub")>/active_pack.json` (`{ "active_pack": "<id>" }`).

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
├── achievements.json  # optional (pack-authored achievements merged with 18 built-ins)
├── bounties.json      # optional (pack-authored bounty templates merged with built-ins)
├── quests.json        # optional (club-linked & branching side-missions)
├── rivals.json        # optional (multi-stage recurring rival arcs)
├── beats.json         # optional (clubhouse narrative beat sheets)
├── spire.json         # optional (Relic Spire roguelite relics & encounters)
├── tutorial.json      # optional (declarative practice tutorial & coaching hints)
├── locales/           # optional (per-locale JSON translation tables)
├── art/               # optional (<=256-color PNG + Labrador SpriteSheet JSON)
└── audio/             # optional (Ogg Vorbis .ogg music streams)
```

## `pack.json`

| Key | Type | Required | Contract |
|---|---|---|---|
| `schema_version` | integer | yes | Must be `1` |
| `id` | slug string | yes | Non-empty unique ASCII slug (`[a-z0-9_-]+`, 1–64 chars); must match directory name |
| `display_name` | string | yes | Non-empty title shown on headers and Pack Select |
| `currency_name` | string | yes | Non-empty reward currency label |
| `min_deck_size` | integer | yes | Must be `>= 1` (standard: `40`) |
| `max_copies_per_card` | integer | yes | Must be `>= 1` (standard: `4`; exempt for basic lands) |
| `max_creature_slots` | integer | no | Fixed battlefield creature slot cap per side (default `4`, must be `>= 1`). Same-name tokens stack into 1 slot. |
| `max_support_slots` | integer | no | Fixed battlefield support (artifact/enchantment) slot cap per side (default `4`, must be `>= 1`). |
| `starter_decks` | string[] | yes | Non-empty list of valid deck IDs from `decks.json` |
| `author` | string | no | Optional pack author metadata displayed in Pack Select (default `""`) |
| `version` | string | no | Optional pack version string displayed in Pack Select (default `""`) |
| `description` | string | no | Optional short pack summary displayed in Pack Select (default `""`) |
| `icon` | slug string | no | Optional icon asset stem (default `""`; must be a valid ASCII slug when non-empty) |
| `audio` | object | no | Optional BGM asset stems (see below) |
| `art_sheets` | object | no | Optional sprite sheet asset stems (see below) |
| `duplicate_refund` | object | no | Optional duplicate-copy Coin refund amounts (see below) |
| `singles_pricing` | object | no | Optional default Singles Shop prices by rarity (see below) |
| `crafting_shards` | object | no | Optional shard refund & crafting costs by rarity (see below) |
| `shop_deals` | object | no | Optional rotating Shop deals configuration (see below) |
| `foil_pricing` | object | no | Optional card foil upgrade prices by rarity (see below) |
| `limited_entry_fees` | object | no | Optional Keeper Limited entry fees (see below) |
| `cosmetics` | object[] | no | Optional pack-authored cosmetic items (see below) |
| `limited_cubes` | object[] | no | Optional curated Limited Draft/Sealed cubes (see below, max `64`) |
| `locales` | object[] | no | Optional pack localization manifest entries (`code`, `display_name`, `file`, optional `font_file`; max `64`) |

### `audio` object (optional)

Each non-empty value must be a valid ASCII slug loaded from `audio/<stem>.ogg`.
Per-club (`room_bgm`, `duel_bgm`), per-NPC (`duel_bgm`), and per-rival-stage
(`duel_bgm`) overrides are supported in `clubs.json` and `rivals.json`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `club_bgm` | slug string | `""` | Club/hub/menu music stream |
| `duel_bgm` | slug string | `""` | Standard duel music stream |
| `boss_bgm` | slug string | `""` | Champion / Rematch / Cup Final duels (falls back to `duel_bgm`) |
| `cup_bgm` | slug string | `""` | Knockout Cup / Limited Gauntlet screens (falls back to `duel_bgm` / `club_bgm`) |
| `puzzle_bgm` | slug string | `""` | Lethal Duel Puzzles (falls back to `duel_bgm` / `club_bgm`) |
| `victory_bgm` | slug string | `""` | Victory / Hall of Fame screen (falls back to `club_bgm`) |
| `spire_bgm` | slug string | `""` | Relic Spire roguelite screen (falls back to `club_bgm` / `duel_bgm`) |
| `adaptive_layers` | object | `{}` | Optional map (`<= 64` entries) from base track stem (e.g. `"duel_bgm"`) to `{ "tension_stem": "<slug>", "low_life_stem": "<slug>" }` |

### `art_sheets` object (optional)

Each non-empty value must be a valid ASCII slug referencing `art/<stem>.png` +
`art/<stem>.json`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `card_art` | slug string | `""` | Card illustration frames |
| `portraits` | slug string | `""` | NPC, rival, and player avatar portrait frames |
| `badges` | slug string | `""` | Club badge crest frames |
| `overworld` | slug string | `""` | Hub stations, 4-dir character sprites, and optional room tile overrides |
| `card_back` | slug string | `""` | Optional custom card-back sleeves (e.g. `"default"` or cosmetic `art_key`) |
| `card_frames` | slug string | `""` | Optional custom card frame overlays |

### `duplicate_refund` object (optional)

Currency refunded when a booster pull exceeds `max_copies_per_card` of a
collectible card. All values must be `>= 0`. Keep the maximum refund value of a
booster below its single-pack and 5-pack bulk (`10%` off) prices to prevent
currency arbitrage.

| Key | Type | Default | Contract |
|---|---|---|---|
| `common` | integer | `2` | `>= 0` |
| `uncommon` | integer | `4` | `>= 0` |
| `rare` | integer | `8` | `>= 0` |

### `singles_pricing` object (optional)

Default currency prices for buying individual collectible cards in the Shop's
Singles tab (overridable per card via `cards[].single_price`). All values must
be `>= 1`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `common` | integer | `40` | `>= 1` |
| `uncommon` | integer | `100` | `>= 1` |
| `rare` | integer | `220` | `>= 1` |

### `crafting_shards` object (optional)

Shard economy values used for duplicate refunds, surplus collection salvage,
and crafting unowned singles. All values must be `>= 0`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `refund_common` | integer | `1` | `>= 0` |
| `refund_uncommon` | integer | `3` | `>= 0` |
| `refund_rare` | integer | `8` | `>= 0` |
| `cost_common` | integer | `24` | `>= 0` |
| `cost_uncommon` | integer | `64` | `>= 0` |
| `cost_rare` | integer | `160` | `>= 0` |

### `shop_deals` object (optional)

Deterministic rotating discounted deals in the Shop (`save.shop_rotation_seed`).
Purchased deal keys (`"<kind>:<item_id>"`) persist in optional v8 field
`save.purchased_shop_deals` and clear when the rotation advances or rerolls.

| Key | Type | Default | Contract |
|---|---|---|---|
| `deal_count` | integer | `3` | `[0, 8]` |
| `discount_percent` | integer | `25` | `[0, 90]` |
| `refresh_interval_duels` | integer | `3` | `>= 1` |
| `reroll_cost` | integer | `30` | `>= 0` |

### `foil_pricing` object (optional)

Currency cost to upgrade an owned card into a shimmering foil copy. All values
must be `>= 0`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `common` | integer | `100` | `>= 0` |
| `uncommon` | integer | `250` | `>= 0` |
| `rare` | integer | `500` | `>= 0` |

### `limited_entry_fees` object (optional)

Currency entry fees for **Keeper** Limited runs (Phantom runs remain free). All
values must be `>= 0`.

| Key | Type | Default | Contract |
|---|---|---|---|
| `keeper_draft_fee` | integer | `200` | `>= 0` |
| `keeper_sealed_fee` | integer | `250` | `>= 0` |

### `cosmetics` entry object (optional)

Cosmetics unlocked/bought in Shop (`STYLE` tab in `ProfileState`, `COSMETICS` tab
in `ShopState`, and live duel rendering). Hex strings use 6 or 8 hex digits
without `#`.

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | slug string | yes | Unique ASCII slug |
| `name` | string | yes | Non-empty display name |
| `description` | string | no | Default `""` |
| `kind` | string | yes | `"playmat"`, `"card_back"`, `"avatar"`, or `"foil_upgrade"` |
| `price` | integer | no | Default `150`, must be `>= 0` |
| `required_badges` | integer | no | Default `0`, must be `>= 0` |
| `art_key` | slug string | no | Optional sprite frame key in `card_back` / `portraits` / etc. (valid ASCII slug when non-empty) |
| `primary_hex` | hex string | no | Optional `RRGGBB`/`RRGGBBAA` fallback tint |
| `secondary_hex` | hex string | no | Optional `RRGGBB`/`RRGGBBAA` fallback tint |
| `accent_hex` | hex string | no | Optional `RRGGBB`/`RRGGBBAA` fallback tint |
| `target_card_id` | identifier string | no | Optional non-token, non-basic-land card ID from `cards.json` (allowed only when `kind` is `"foil_upgrade"`; syncs foil state on purchase/ownership/sanitize) |
| `default_unlocked` | boolean | no | Default `false` |
| `quest_only` | boolean | no | Default `false`; hides item from Shop so it is earned exclusively via quests (duplicate quest awards refund Coins/shards) |

### `limited_cubes` entry object (optional)

Curated pools selectable in `LimitedState` for Draft or Sealed runs.

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | slug string | yes | Unique ASCII slug |
| `name` | string | yes | Non-empty display name |
| `description` | string | no | Default `""` |
| `singleton` | boolean | no | Default `true` (rejects duplicate IDs in `card_ids` when `true`) |
| `pack_count` | integer | no | Default `3`, must be `1..24` (`pack_count * pack_size <= 512`) |
| `pack_size` | integer | no | Default `10`, must be `1..64` (`pack_count * pack_size <= 512`) |
| `sealed_pool_size` | integer | no | Default `36`, must be `1..512` |
| `card_ids` | string[] | yes | Non-empty list of non-token card IDs existing in `cards.json` |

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
| `moods` | object[] | Optional palette-LUT mood themes (`<= 64` entries) fed to single-pass `handheld_lcd.hlsl` |

Each `palette.moods[]` entry supports: `id` (required slug), `name` (required
string), `strength` (`0..1`), `quantize_levels` (`0` = smooth, `>= 2` =
ordered-dither quantization), `dither_strength` (`0..1`), `contrast`,
`saturation`, `shadow_hex`, `mid_dark_hex`, `mid_light_hex`, `highlight_hex`,
and `accent_preserve` (`0..1`). Demo ships 4 moods: `dusk_warm`,
`crimson_tension`, `astral_spire`, and `pocket_green`.

## `cards.json`

Root object: `{ "cards": [ ... ] }`. Supports all mechanics through **v5.0**.

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique card ID within pack |
| `name` | string | yes | Non-empty display name |
| `cost` | string | yes | Mana cost like `""`, `"R"`, `"1U"`, `"2BB"`, `"10G"` (uppercase `W`/`U`/`B`/`R`/`G` + optional generic digits) |
| `type` | string | yes | `"land"`, `"creature"`, `"sorcery"`, `"instant"`, `"artifact"`, `"enchantment"`, or `"ally"` (v5.0 Loyalty Ally; `default_max_ally_slots = 2`) |
| `rarity` | string | no | `"common"`, `"uncommon"`, or `"rare"` (default `"common"`) |
| `subtypes` | string[] | no | Generic tribal/group tags (default `[]`; matched case-sensitively by `static_buffs[].subtype` / `cost_modifiers`) |
| `produces` | string | land only | Single mana color letter (`"W"`, `"U"`, `"B"`, `"R"`, or `"G"`). Lands must define `produces` or non-empty `produces_colors`. Forbidden on non-lands. |
| `produces_colors` | string[] | land only | Mana color array for dual/multi-color lands (default `[]`). Lands with 2+ colors are collectible and capped at `max_copies_per_card`. Forbidden on non-lands. |
| `enters_tapped` | boolean | no | Permanent enters the battlefield tapped (default `false`) |
| `color` | string | no | Optional color identity letter (`"W"`, `"U"`, `"B"`, `"R"`, or `"G"`) for tokens/colorless frames |
| `is_token` | boolean | no | Marks an uncollectible token template (default `false`; allowed on `creature`, `artifact`, or non-aura `enchantment`; forbidden in decks/boosters/cubes/gallery) |
| `is_equipment` | boolean | no | Marks an `artifact` card as Equipment (default `false`; `type == "artifact"` only) |
| `is_aura` | boolean | no | Marks an `enchantment` card as an Aura (default `false`; `type == "enchantment"` only) |
| `equip_cost` | string | no | Mana cost for activating Equip (default `""`; valid only when `is_equipment == true`) |
| `grants_power` | integer | no | Power bonus granted to equipped/enchanted creature (default `0`; `is_equipment || is_aura` only) |
| `grants_toughness` | integer | no | Toughness bonus granted to equipped/enchanted creature (default `0`; `is_equipment || is_aura` only) |
| `grants_keywords` | string[] | no | Keywords granted to equipped/enchanted creature (default `[]`; `is_equipment || is_aura` only) |
| `grants_ward_cost` | integer | no | Ward generic surcharge granted to equipped/enchanted creature (default `0`, `>= 0`; `is_equipment || is_aura` only) |
| `power` | integer | creature | Must be `>= 0` (default `0`) |
| `toughness` | integer | creature | Must be `>= 1` (default `0` for non-creatures) |
| `ward_cost` | integer | no | Additional generic mana cost paid by an *opponent* when targeting this permanent (default `0`, `>= 0`) |
| `protection_colors` | string[] | no | v4.0 protection colors (`"W"`, `"U"`, `"B"`, `"R"`, `"G"`, limit `16`, default `[]`; permanent-only, forbidden on `instant` and `sorcery`) |
| `grants_protection_colors` | string[] | no | v4.0 protection colors granted by Equipment/Aura (`is_equipment || is_aura`, limit `16`, default `[]`) |
| `keywords` | string[] | no | `"flying"`, `"haste"`, `"first_strike"`, `"double_strike"`, `"vigilance"`, `"deathtouch"`, `"trample"`, `"lifelink"`, `"reach"`, `"menace"`, `"hexproof"`, `"indestructible"`, `"defender"`, `"flash"`, `"prowess"`, `"cant_attack"`, `"cant_block"` |
| `effect` | object | no | Composable spell effect (mutually exclusive with non-empty `effects` and `modal_options`) |
| `effects` | object[] | no | Ordered multi-effect list (default `[]`; mutually exclusive with `effect` and `modal_options`) |
| `has_x_cost` | boolean | no | Allows paying chosen generic `X >= 0` when cast (default `false`; pairs with `effect.use_x`) |
| `cycling_cost` | string | no | Optional mana cost for instant-speed Cycling (default `""` = disabled) |
| `flashback_cost` | string | no | Optional mana cost for Flashback cast from graveyard, exiling on leaving stack (default `""`; `instant`/`sorcery` only) |
| `modal_options` | object[] | no | Optional "Choose One" modes (`0` or `2..4` entries: `{ "label", "effect" | "effects" }`) |
| `additional_cost` | object | no | Optional pre-stack cost `{ "kind": "none" | "sacrifice_creature" | "discard_card", "count": int >= 1 }` |
| `saga_chapters` | object[] | no | Optional Saga chapters (non-aura `enchantment` only; contiguous `chapter: 1..N`, non-empty `label`, `effect` or `effects`) |
| `static_buffs` | object[] | no | Continuous anthem/lord bonuses (creatures or non-aura/non-equipment supports only) |
| `cost_modifiers` | object[] | no | Continuous spell/ability cost modifiers (v3.5+; creatures or non-aura/non-equipment supports only) |
| `static_rules` | object[] | no | Continuous enters-tapped / lifegain-prevention rules (v3.5+; creatures or non-aura/non-equipment supports only) |
| `replacements` | object[] | no | v4.0 replacement effects (see below; permanent-only, forbidden on `instant` and `sorcery`; default `[]`, limit `4096`) |
| `activated_abilities` | object[] | no | Activated abilities on battlefield permanents (forbidden on lands) |
| `triggers` | object[] | no | Triggered abilities (supports `effect` or `effects`) |
| `rules_text` | string | no | Short player-facing card text (default `""`; `lint_pack` warns if empty on non-vanilla cards) |
| `flavor_text` | string | no | Optional flavor line (default `""`) |
| `art` | slug string | no | Sprite frame name in `card_art` (default `""` → falls back to `id`; valid ASCII slug when non-empty) |
| `single_price` | integer | no | Per-card Singles Shop price override (default `-1` = use `singles_pricing.<rarity>`; `>= 0` when set) |
| `purchasable_single` | boolean | no | Whether buyable individually in Singles Shop (default `true`) |
| `has_delve` | boolean | no | v5.0 Delve: exiling `N` own graveyard cards reduces generic cost by `N` (default `false`) |
| `has_convoke` | boolean | no | v5.0 Convoke: tap untapped creatures (incl. summoning-sick) to pay 1 mana of their color or generic (default `false`) |
| `escape_cost` | string | no | v5.0 Escape mana cost to cast from graveyard (default `""` = disabled) |
| `escape_exile_count` | integer | no | v5.0 other graveyard cards exiled as Escape cost (default `0`, `>= 0`) |
| `kicker_cost` | string | no | v5.0 optional extra mana cost when casting (default `""` = disabled) |
| `kicked_effects` | object[] | no | v5.0 extra effects appended on resolution when kicked (default `[]`) |
| `kicked_plus_counters` | integer | no | v5.0 `+1/+1` counters added on permanent ETB when kicked (default `0`, `>= 0`) |
| `starting_loyalty` | integer | no | v5.0 starting loyalty counters for `type: "ally"` (default `0`, `>= 0`) |
| `loyalty_abilities` | object[] | no | v5.0 Loyalty Ally abilities (max `16`): `{ "label", "loyalty_delta", "effects"[], optional "creates_emblem" }` |
| `multi_face_kind` | string | no | v5.0 single-ID multi-face kind: `"none"` (default), `"adventure"`, `"transform_dfc"`, or `"modal_dfc"` |
| `back_face` | object | no | v5.0 non-recursive `CardFaceDef` (`name`, `cost`, `type`, `subtypes`, `produces`/`produces_colors`, `enters_tapped`, `color`, `power`, `toughness`, `starting_loyalty`, `ward_cost`, `keywords`, `effects`, `activated_abilities`, `static_buffs`, `triggers`, `loyalty_abilities`, `rules_text`, `flavor_text`, `art`, `protection_colors`, `replacements`) |

### `effect` object

Used for spell `effect`/`effects`, `modal_options`, `saga_chapters`,
`activated_abilities`, and `triggers`.

| Key | Type | Required | Contract |
|---|---|---|---|
| `kind` | string | yes | `"none"`, `"deal_damage"`, `"destroy_creature"`, `"tap_creature"`, `"buff_until_eot"`, `"draw_cards"`, `"gain_life"`, `"add_plus_counters"`, `"create_tokens"`, `"create_token_copy"`, `"exile_creature"`, `"counter_spell"`, `"deal_damage_all"`, `"destroy_all_creatures"`, `"bounce_creature"`, `"destroy_support"`, `"scry"`, `"mill"`, `"discard_opponent"`, `"reanimate_creature"`, `"return_from_graveyard"`, `"add_mana"`, `"fight"`, `"opponent_sacrifices"`, `"drain_life"`, `"fetch_basic_land"`, `"prevent_combat_damage"`, `"add_shield_counters"`, `"add_minus_counters"`, `"add_keyword_counter"`, `"add_stun_counters"`, `"add_charge_counters"`, or `"transform_permanent"` (v5.0) |
| `amount` | integer | no | Numeric amount (default `0`) |
| `use_x` | boolean | no | Substitutes spell's chosen `X` as numeric amount (default `false`; cast spell/modal effects with `has_x_cost: true` only) |
| `power_delta` | integer | no | Power modifier for `buff_until_eot` (default `0`) |
| `toughness_delta` | integer | no | Toughness modifier for `buff_until_eot` (default `0`) |
| `target` | string | no | `"default_target"`, `"self"`, `"creature"`, `"friendly_creature"`, `"any"`, `"attacking_creature"`, or `"blocking_creature"` (default `"default_target"`) |
| `token_id` | identifier string | `create_tokens` only | Card ID in `cards.json` with `is_token: true` (`creature`, `artifact`, or non-aura `enchantment`) |
| `mana_color` | string | `add_mana` only | `"W"`, `"U"`, `"B"`, `"R"`, or `"G"` |
| `enters_tapped` | boolean | no | Spawned tokens enter tapped (default `false`; `create_tokens` / `create_token_copy` only) |
| `haste` | boolean | no | Spawned tokens gain haste (default `false`; `create_tokens` / `create_token_copy` only) |
| `sacrifice_at_end_step` | boolean | no | Spawned tokens are sacrificed at end step (default `false`; `create_tokens` / `create_token_copy` only) |
| `grants_keywords` | string[] | no | Keywords granted by `buff_until_eot` (temporary) or `add_keyword_counter` (persistent keyword counters; required non-empty for `add_keyword_counter`; default `[]`) |

Key validation rules (`world::validate_pack` / `world::lint_pack`):
- `add_plus_counters` requires `amount >= 1` (or `>= 0` with `use_x: true`) and forbids `target: "any"`.
- v4.0 counter & fog effects: `prevent_combat_damage` prevents all combat damage for the turn and requires `target: "default_target"`; `add_shield_counters`, `add_minus_counters`, `add_stun_counters`, and `add_charge_counters` place their respective counters (`amount >= 1` or `>= 0` with `use_x: true`) and forbid `target: "any"`; `add_keyword_counter` grants persistent keyword counters via non-empty `grants_keywords` and forbids `target: "any"`.
- `deal_damage`, `deal_damage_all`, `draw_cards`, `gain_life`, `mill`, `discard_opponent`, and `drain_life` require `amount >= 1` (or `>= 0` with `use_x: true`).
- `scry` requires `amount` in `[1, 5]` (or `>= 0` with `use_x: true`).
- `create_tokens` requires `amount` in `[1, 20]` (or `[0, 20]` with `use_x: true`; `world::max_tokens_per_effect = 20`), `target: "default_target"`, and a `token_id` referencing an `is_token: true` creature, artifact, or non-aura enchantment.
- `create_token_copy` requires `amount` in `[1, 20]` (or `[0, 20]` with `use_x: true`).
- `add_mana` requires `amount >= 1` and a `mana_color`.
- `exile_creature`, `bounce_creature`, `destroy_support`, and `fight` forbid `target: "any"` and `target: "self"`. `fight` uses 1-target selection on creature triggers/abilities and 2-step friendly → enemy targeting on spells.
- `counter_spell`, `destroy_all_creatures`, `reanimate_creature`, `return_from_graveyard`, `opponent_sacrifices`, and `fetch_basic_land` require `target: "default_target"`.
- `opponent_sacrifices` requires `amount >= 0`.
- `target: "self"` is only allowed on card triggers other than `when_dies` and `when_leaves_battlefield` (disallowed on spells, activated abilities, and all emblem triggers).
- Single `effect` is mutually exclusive with non-empty `effects` on cards, `modal_options`, `saga_chapters`, `activated_abilities`, and `triggers`.
- Each `effects` list allows **at most one targeted sub-effect**.

### `static_buffs` entry object (optional, v2.0 / v3.5+)

At least one of `power_delta`, `toughness_delta`, `keywords`, `ward_delta`, or `protection_colors`
must be non-zero / non-empty. Only valid on creatures or non-aura, non-equipment
supports.

| Key | Type | Required | Contract |
|---|---|---|---|
| `scope` | string | no | `"friendly_creatures"` (default), `"other_friendly_creatures"`, `"all_creatures"`, or `"opponent_creatures"` |
| `subtype` | string | no | Case-sensitive subtype filter (default `""`) |
| `power_delta` | integer | no | Continuous power bonus (default `0`) |
| `toughness_delta` | integer | no | Continuous toughness bonus (default `0`) |
| `keywords` | string[] | no | Continuous keywords granted (default `[]`) |
| `ward_delta` | integer | no | Continuous ward surcharge granted (default `0`) |
| `protection_colors` | string[] | no | v4.0 continuous protection colors granted (`W`/`U`/`B`/`R`/`G`, limit `16`, default `[]`) |

### `cost_modifiers` entry object (optional, v3.5+)

Only valid on creatures or non-aura, non-equipment supports.

| Key | Type | Required | Contract |
|---|---|---|---|
| `scope` | string | no | `"controller_spells"` (default), `"opponent_spells"`, `"all_spells"`, or `"controller_abilities"` |
| `generic_delta` | integer | yes | Non-zero generic mana delta (negative discounts, positive taxes) |
| `card_type` | string | no | Optional `CardType` filter |
| `subtype` | string | no | Optional case-sensitive subtype filter (default `""`) |
| `noncreature_only` | boolean | no | Default `false` |
| `scale_per_matching_permanent` | boolean | no | Scales `generic_delta` by matching battlefield permanents (default `false`) |
| `scale_card_type` | string | no | Optional `CardType` counted for scaling |
| `scale_subtype` | string | no | Optional subtype counted for scaling (default `""`) |
| `scale_controller_only` | boolean | no | Default `true` |

### `static_rules` entry object (optional, v3.5+)

Only valid on creatures or non-aura, non-equipment supports. Each entry must set
`enters_tapped_scope` to a value other than `"none"` or set
`prevent_opponent_lifegain: true`.

| Key | Type | Required | Contract |
|---|---|---|---|
| `enters_tapped_scope` | string | no | `"none"` (default), `"opponent_permanents"`, `"opponent_creatures"`, `"opponent_lands"`, `"opponent_artifacts"`, `"all_permanents"`, `"all_creatures"`, `"all_lands"`, or `"all_artifacts"` |
| `prevent_opponent_lifegain` | boolean | no | Prevents opponent from gaining life (default `false`) |

### `replacements` entry object (optional, v4.0)

Each entry is parsed with strict `reject_unknown_keys(...)` (array limit `4096`).
Permanent-only (forbidden on `instant` and `sorcery` cards).

| Key | Type | Required | Contract |
|---|---|---|---|
| `kind` | string | yes | `"enters_with_plus_counters"`, `"exile_instead_of_graveyard"`, `"prevent_next_damage"`, or `"double_tokens"` (`"none"` is rejected) |
| `amount` | integer | no | Numeric parameter used by `enters_with_plus_counters` / `prevent_next_damage` (default `0`; must be `>= 1` for `enters_with_plus_counters` and `prevent_next_damage`, `>= 0` otherwise) |
| `controller_only` | boolean | no | Limit replacement scope to controller's permanents/events (default `true`) |
| `self_only` | boolean | no | Limit replacement scope to the source permanent itself (default `true`) |

### `activated_abilities` entry object (optional, v2.0)

Forbidden on `land` cards. Each entry must define `effect` or non-empty `effects`
(not both).

| Key | Type | Required | Contract |
|---|---|---|---|
| `label` | string | **yes** | Required non-empty short UI button label |
| `mana_cost` | string | no | Mana payment cost (default `""`) |
| `charge_cost` | integer | no | v4.0 charge counters removed from source as part of activation cost (default `0`, `>= 0`) |
| `tap` | boolean | no | Requires tapping source permanent (default `false`) |
| `sacrifice_self` | boolean | no | Sacrifices source permanent as cost (default `false`) |
| `once_per_turn` | boolean | no | Limit one activation per turn (default `false`) |
| `sorcery_speed` | boolean | no | Main phase, empty stack, own turn only (default `false`) |
| `effect` | object | no | Single composable effect (mutually exclusive with non-empty `effects`) |
| `effects` | object[] | no | Ordered composable effects (default `[]`) |

### `triggers` entry object

| Key | Type | Required | Contract |
|---|---|---|---|
| `event` | string | yes | `"when_enters"`, `"when_dies"`, `"when_attacks"`, `"when_deals_combat_damage"`, `"at_upkeep"`, `"at_end_step"`, `"when_cast_noncreature"`, `"when_gains_life"`, `"when_any_creature_dies"`, `"when_land_enters"`, `"when_other_creature_enters"`, `"when_blocks"`, `"when_becomes_blocked"`, `"when_cast_self"`, `"when_cast_creature"`, or `"when_leaves_battlefield"` |
| `effect` | object | no | Single composable `effect` object |
| `effects` | object[] | no | Ordered composable effects (default `[]`; mutually exclusive with `effect`) |

## `decks.json`

Root object: `{ "decks": [ ... ] }`.

Each deck object:
- `id` (identifier string, unique)
- `name` (string, non-empty)
- `cards` (array of `{ "card_id": identifier string, "count": integer >= 1 }`)
- `archetype_tag` (optional string, default `""` — shown as badge pill on `StarterPickerState`)
- `difficulty_tag` (optional string, default `""` — shown as badge pill on `StarterPickerState`)
- `summary` (optional string, default `""` — short strategy summary on `StarterPickerState`)

Validation rules:
- Every `card_id` must exist in `cards.json` and must not have `is_token: true`.
- Total expanded card count must be `>= min_deck_size`. Custom decks and share
  codes allow up to `world::max_total_deck_cards(pack) = clamp(min_deck_size * 4, 250, 10000)`.
- Basic lands (`type: "land"` with `produces_colors.size() <= 1`) are unlimited.
  Multi-color dual lands (`produces_colors.size() >= 2`) are capped at
  `max_copies_per_card`.

## `clubs.json`

Root object: `{ "clubs": [ ... ] }`.

Each club object:

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique club ID |
| `name` | string | yes | Non-empty club name |
| `badge_name` | string | yes | Non-empty badge label |
| `required_badges` | integer | no | Badges needed to unlock club (default `0`, `>= 0`) |
| `is_champion` | boolean | no | Marks the final Champion club (default `false`) |
| `badge_art` | slug string | no | Sprite frame name in `badges` (default `""` → falls back to club `id`) |
| `modifier` | string | no | Legacy single modifier: `"none"` (default), `"pauper"`, `"singleton"`, `"turbo_mana"`, `"fast_start"`, `"emblem_power"`, or `"emblem_draw"` |
| `modifiers` | string[] | no | v4.0 combinable `ModifierFlags` array (limit `32`; merged with `modifier`; see Shared `ModifierFlags` below) |
| `master_modifier` | string | no | Legacy single modifier applied in Master League / NG+ (default `"none"`) |
| `master_modifiers` | string[] | no | v4.0 combinable `ModifierFlags` array applied in Master League / NG+ (limit `32`; merged with `master_modifier`) |
| `room` | object | no | Optional custom room theme, tile overrides, ASCII grid, and NPC slots (see below) |
| `props` | object[] | no | v4.0 bespoke inspectable room lore props (up to `64`; see below) |
| `room_bgm` | slug string | no | Optional `audio/<stem>.ogg` override while inside this club room |
| `duel_bgm` | slug string | no | Optional `audio/<stem>.ogg` override for duels in this club |
| `mood_id` | slug string | no | Optional M13 palette-LUT mood ID (from `palette.moods` or built-ins) applied in this club |
| `npcs` | object[] | yes | Array of NPC objects (see below) |

### Shared `ModifierFlags` (v4.0)

Used by `clubs[].modifiers`, `clubs[].master_modifiers`, `puzzles[].modifiers`,
Skirmish Playtest Lab, Deck Builder format chips, and 8-entrant Cups. Up to 32
entries per JSON array:

- `"pauper"` — only common non-land cards (mutually exclusive with `"peasant"`).
- `"peasant"` — zero rares and at most `5` non-land uncommons (`world::peasant_max_uncommons`).
- `"singleton"` — at most 1 copy of each non-basic card.
- `"tribal"` — at least `12` non-land cards (`world::tribal_min_nonlands`) or `>= 50%` of creatures share 1 subtype.
- `"turbo_mana"` — up to 2 lands played per turn.
- `"fast_start"` — both players start at 15 life (unless overridden).
- `"emblem_power"` — all creatures get `+1/+1`.
- `"emblem_draw"` — players draw 1 extra card on their draw step.

### `props` entry object (optional, v4.0)

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | slug string | yes | Unique non-empty ASCII slug within the club |
| `kind` | string | yes | `"bookshelf"`, `"chalkboard"`, `"brazier"`, `"banner"`, `"trophy_case"`, `"desk"`, `"plant"`, or `"sign"` |
| `x` | integer | yes | Grid column (`0..8`) |
| `y` | integer | yes | Grid row (`0..7`) |
| `label` | string | no | Display name shown on inspection (default `""`) |
| `tip_line` | string | no | Concise lore or gameplay tip shown on inspection (default `""`) |
| `sprite_key` | slug string | no | Optional `overworld` sprite frame override (default `""`) |
| `solid` | boolean | no | Blocks walking movement when `true` (default `true`) |

### `room` object (optional)

| Key | Type | Required | Contract |
|---|---|---|---|
| `theme_hex` | hex string | no | Optional wall/theme color override (`RRGGBB`/`RRGGBBAA`, no `#`) |
| `carpet_hex` | hex string | no | Optional carpet color override (no `#`) |
| `felt_hex` | hex string | no | Optional table felt color override (no `#`) |
| `floor_tile_key` | slug string | no | Optional frame key in `overworld` sprite sheet |
| `table_tile_key` | slug string | no | Optional frame key in `overworld` sprite sheet |
| `grid` | string[] | no | Optional `8` rows × `9` cols ASCII map: `.` floor, `C` carpet, `#` wall, `T` table, `D` door (at least one required), `P` plinth, `S` station, `N` NPC slot. Validated for BFS reachability from doors. |
| `npc_slots` | object[] | no | Up to `64` entries `{ "x": 0..8, "y": 0..7, "facing": "down"|"up"|"left"|"right" }` |

### NPC object

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique NPC ID across the entire pack |
| `name` | string | yes | Non-empty display name |
| `title` | string | yes | Non-empty role/title subtitle |
| `role` | string | no | `"member"` (default), `"leader"`, `"champion"`, or `"rival"` |
| `portrait` | slug string | no | Sprite frame name in `portraits` (default `""` → falls back to NPC `id`) |
| `deck_id` | identifier string | yes | Must exist in `decks.json` |
| `rematch_deck_id` | string | no | Optional harder deck ID for `REMATCH ★` (default `""`) |
| `ai_tier` | string | no | `"rookie"`, `"veteran"`, or `"master"` (defaults by club tier) |
| `greeting` | string | yes | Non-empty pre-duel line |
| `rematch_greeting` | string | no | Optional greeting shown when `REMATCH ★` is toggled (default `""`) |
| `victory_line` | string | no | Post-duel line on player win (default `""`) |
| `defeat_line` | string | no | Post-duel line on player loss (default `""`) |
| `dialogue_variants` | object[] | no | Up to `64` entries `{ "trigger", "line" }` (triggers: `"first_meet"`, `"after_loss"`, `"after_win"`, `"after_badge"`, `"after_champion"`, `"active_quest"`, `"rematch"`) |
| `duel_bgm` | slug string | no | Optional `audio/<stem>.ogg` override when dueling this NPC |
| `reward_currency` | integer | yes | Must be `>= 0` |
| `reward_booster_id` | string | no | Optional booster ID awarded on victory (default `""`) |
| `post_defeat_greeting` | string | no | v4.0 greeting used after this NPC has been defeated (default `""`) |
| `ambient_lines` | string[] | no | v4.0 rotating idle bark lines (default `[]`) |
| `unlock_condition` | object | no | v4.0 secret-challenger gate (see below) |
| `rule_overrides` | object | no | v4.0 asymmetric `MatchRuleOverrides` with per-side `emblems` (see below) |
| `secret_slot` | object | no | v4.0 `{ "x": 0..8, "y": 0..7, "facing": "down"|"up"|"left"|"right" }` room placement override |
| `master_deck_id` | string | no | v4.0 optional deck ID override used in Master League / NG+ (default `""`) |
| `master_ai_tier` | string | no | v4.0 optional `"rookie"`/`"veteran"`/`"master"` override in Master League / NG+ |
| `ai_profile` | object | no | M12.4 numeric `AiProfile` (competence × personality × archetype mulligans; see below) |
| `master_ai_profile` | object | no | M12.4 optional `AiProfile` override in Master League / NG+ |
| `ai_tells` | object[] | no | M12.4 honest opponent tell lines `{ "trigger": AiTellKind, "text": string }` (rate-limited `>= 6s` beside `opp_portrait_rect`) |

#### `ai_profile` & `ai_tells` (optional, M12.4)

- `ai_profile` fields (all optional; clamped to valid ranges via `AiProfile::clamp_to_valid_ranges()`): `base_difficulty` (`"rookie"`/`"veteran"`/`"master"`), `aggression`, `card_advantage`, `tempo`, `patience`, `risk_tolerance`, `mulligan_min_lands`, `mulligan_max_lands`, `mulligan_curve_cap`, `max_mulligans`, `use_lookahead`, `hold_creatures_main2`, `max_instant_lookahead_sims`.
- `ai_tells[]` entry: `{ "trigger": "<AiTellKind>", "text": "<non-empty line>" }`. Supported `AiTellKind` values: `"holding_mana"`, `"all_in_attack"`, `"mulligan_aggro"`, `"mulligan_keep"`, `"low_life_defend"`, `"big_spell"`. Suppressed in puzzle and spectator modes.

#### `unlock_condition` object (optional, v4.0)

| Key | Type | Default | Contract |
|---|---|---|---|
| `min_badges` | integer | `0` | Minimum regular badges earned |
| `require_champion` | boolean | `false` | Requires `champion_defeated == true` |
| `min_tournaments_won` | integer | `0` | Minimum Knockout/Modifier/Swiss cups won |
| `min_win_streak` | integer | `0` | Minimum win streak achieved |
| `min_collection_pct` | integer | `0` | Minimum unique collection percentage (`0..100`) |
| `hidden_until_unlocked` | boolean | `false` | Hidden from club room & roster until unlocked (shows pulsing `!` on reveal) |

#### `rule_overrides` / `overrides` & `EmblemDef` object (optional, v4.0)

Asymmetric per-side match rules (`sides` must contain **exactly 2 elements**:
index `0` = player, index `1` = opponent).

- Side object keys: `starting_life` (optional int `>= 1`), `starting_hand_size`
  (optional int `0..20`), `emblems` (optional array, max `64`).
- `EmblemDef` keys: `id` (optional string, default `""`; must be a valid ASCII slug when non-empty), `label` (optional string, default `""`), `static_buffs` (optional
  array, max `64`), `triggers` (optional array, max `64`; `event` must be one of the
  8 supported watcher events: `"at_upkeep"`, `"at_end_step"`,
  `"when_cast_noncreature"`, `"when_cast_creature"`, `"when_gains_life"`,
  `"when_any_creature_dies"`, `"when_land_enters"`, or
  `"when_other_creature_enters"`).

## `boosters.json` (optional)

Root object: `{ "boosters": [ ... ] }`.

- Booster keys: `id`, `name`, `price` (`>= 0`; 5+ bulk purchases get `10%` off),
  `required_badges` (`>= 0`, default `0`), `slots` (non-empty, max `32`, total cards `<= 64`).
- Slot keys: `rarity` (`common`/`uncommon`/`rare`), `count` (`1..64`),
  `colors` (optional `W`/`U`/`B`/`R`/`G` array), `allow_colorless` (bool,
  default `false`), `allow_dual_lands` (bool, default `false`).
- Tokens and basic lands never match booster slots; pulls bias toward unowned
  copies with pity timers (`pity_uncommon_threshold = 4`,
  `pity_rare_threshold = 5`).
- If `boosters.json` is omitted and the pack has non-land non-token cards,
  `world::synthesize_default_boosters()` creates `core_booster` (`price: 100`).

## `puzzles.json` (optional)

Root object: `{ "puzzles": [ ... ] }`.

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | identifier string | yes | Unique puzzle ID within the pack |
| `title` | string | yes | Non-empty display title |
| `difficulty` | string | yes | `"easy"`, `"medium"`, or `"hard"` |
| `description` | string | no | Short puzzle premise (default `""`) |
| `hint` | string | no | Single legacy hint fallback (default `""`) |
| `hints` | string[] | no | Optional ordered progressive clues (`CLUE k/N`; overrides `hint` when populated) |
| `par_actions` | integer | no | Optional target action count for PAR badge (`0` = unspecified) |
| `reward_currency` | integer | no | One-time currency reward on first solve (default `25`, `>= 0`) |
| `turn_limit` | integer | no | Turns allowed to win (default `1`, `>= 1`) |
| `starting_phase` | string | no | Default `"main_1"`. Accepts: `"untap"`, `"upkeep"`, `"draw"`, `"main_1"`, `"combat_attackers"`, `"combat_blockers"`, `"combat_first_strike_damage"`, `"combat_damage"`, `"main_2"`, `"end"`, `"cleanup"` (`"mulligan"` is rejected). |
| `opponent_ai_tier` | string | no | `"rookie"`, `"veteran"`, or `"master"` (default `"master"`) |
| `goal` | string | no | v4.0 puzzle objective: `"lethal"` (default) or `"survive"` (stay alive for `turn_limit` turns) |
| `starting_active_player` | integer | no | v4.0 optional starting active seat (`0` = player, `1` = opponent) |
| `starting_stack` | object[] | no | v4.0 pre-populated LIFO stack items (max `64`; see below) |
| `modifiers` | string[] | no | v4.0 combinable `ModifierFlags` array (`pauper` and `peasant` cannot both be set) |
| `overrides` | object | no | v4.0 asymmetric `MatchRuleOverrides` (2-element `sides` + `emblems`) |
| `is_lesson` | boolean | no | v4.0 marks an Academy micro-lesson entry (default `false`) |
| `player` / `opponent` | object | yes | `{ "life": >0 (default 20), "hand": [], "battlefield": [], "graveyard": [], "library": [], "exile": [] }` (each zone array `<= 256` entries; battlefield fits `max_creature_slots` / `max_support_slots`) |

Battlefield permanent setup keys: `card_id`, `tapped`, `summoning_sick`,
`plus_one_counters` (`>= 0`), `minus_one_counters` (`>= 0`),
`saga_lore_counters` (`>= 0`), `shield_counters` (`>= 0`),
`keyword_counters` (string[] of keywords), `stun_counters` (`>= 0`),
`charge_counters` (`>= 0`), `damage` (`>= 0`), `attached_to_index` (0-based
host creature index on same side for Aura/Equipment, default `-1`), `is_token`.

`starting_stack` item keys (no tokens or lands): `card_id` (required),
`controller` (`0` or `1`, default `0`), `target` / `secondary_target`
(`{ "kind": "none"|"player"|"permanent"|"stack_item"|"graveyard_card", "id": int }`),
`chosen_x` (`>= 0`, default `0`), `chosen_mode` (`-1` or valid mode index),
`from_flashback` (bool, requires `flashback_cost` on card).

## Shared `ProgressionPredicate` (optional files below)

Used by `achievements.json`, `bounties.json`, and `quests.json` (closed C++
metric enum — no scripting language).

| Key | Type | Required | Contract |
|---|---|---|---|
| `metric` | string | yes | One of the 39 `PredicateMetric` values below |
| `min_value` | integer | no | Default `1` (`<= 1` for boolean snapshot metrics `all_badges_earned`, `champion_defeated`, `all_puzzles_solved`, and targeted `defeat_npc`/`defeat_club`; `<= 100` for `collection_percent`) |
| `modifier` | string | no | Optional `DuelModifier` filter |
| `color` | string | no | Optional mana color filter (`"W"`, `"U"`, `"B"`, `"R"`, `"G"`) |
| `subtype` | string | no | Optional subtype filter |
| `club_id` | string | no | Optional club reference validated against `clubs.json` |
| `npc_id` | string | no | Optional NPC reference validated against `clubs.json` |
| `puzzle_id` | string | no | Optional puzzle reference validated against `puzzles.json` |

`PredicateMetric` values:
- Cumulative / campaign metrics: `wins`, `losses`, `draws`, `badges_earned`,
  `all_badges_earned`, `champion_defeated`, `rematch_wins`, `win_streak`,
  `collection_unique_owned`, `collection_percent`, `tournaments_won`,
  `modifier_cups_won`, `limited_runs_completed`, `limited_trophies`,
  `puzzles_solved`, `all_puzzles_solved`, `bounties_completed`,
  `skirmishes_played`, `total_damage_dealt`, `total_spells_cast`,
  `total_creatures_summoned`.
- Per-duel / event metrics: `win_duel`, `win_mono_color`, `win_high_life`,
  `cast_spells_in_duel`, `summon_creatures_in_duel`, `deal_damage_in_duel`,
  `use_cycling_or_flashback`, `win_with_modifier`, `win_with_color`,
  `defeat_npc`, `defeat_club`, `defeat_club_with_modifier`, `solve_puzzle`,
  `solve_puzzle_set`, `win_cup_round`, `play_limited_match`, `win_rematch`,
  `win_with_subtype`.

## `achievements.json` (optional)

Root object: `{ "achievements": [ ... ] }`. Merged after the 18 built-in
pack-agnostic achievements (`world::merged_achievements()`).

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | slug string | yes | Unique ASCII slug |
| `name` | string | yes | Non-empty medal name |
| `description` | string | no | Default `""` |
| `reward_currency` | integer | no | Default `25`, `>= 0` |
| `predicate` | object | yes | Required `ProgressionPredicate` |

## `bounties.json` (optional)

Root object: `{ "bounties": [ ... ] }`. Merged with built-in bounty templates
in `BountyBoardState`'s 3-slot deterministic rotation (filtered via
`world::BountyRollContext` eligibility, with claimable completed slots and
3/6/10 streak milestone bonuses).

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | slug string | yes | Unique ASCII slug |
| `kind` | string | yes | One of 13 `BountyKind`s (`win_duels`, `mono_color_win`, `high_life_win`, `cast_spells`, `summon_creatures`, `deal_damage`, `win_with_modifier`, `solve_puzzle`, `play_skirmish`, `use_cycling_or_flashback`, `win_cup_round`, `play_limited_match`, `win_rematch`) |
| `label` | string | no | Optional custom display label (default `""` → generated from `kind`/`target_value`) |
| `target_value` | integer | no | Default `1`, `>= 1` |
| `reward_currency` | integer | no | Default `40`, `>= 0` |
| `predicate` | object | no | Optional `ProgressionPredicate` |

## `quests.json` (optional)

Root object: `{ "quests": [ ... ] }`. Displayed in `BountyBoardState`'s
`MISSIONS` tab as pack-authored side-missions.

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | slug string | yes | Unique ASCII slug |
| `title` | string | yes | Non-empty mission title |
| `description` | string | no | Default `""` |
| `club_id` | string | no | Optional valid club ID from `clubs.json` |
| `required_badges` | integer | no | Default `0`, `>= 0` |
| `objective` | object | yes | `ProgressionPredicate` |
| `reward_currency` | integer | no | Default `50`, `>= 0` |
| `reward_booster_id` | string | no | Optional valid booster ID |
| `reward_cosmetic_id` | string | no | Optional valid cosmetic ID from `pack.json` |
| `unlocks_npc_id` | string | no | Optional valid NPC ID from `clubs.json` |
| `prerequisite_quest_id` | string | no | Optional M13 quest ID that must be completed first |
| `exclusive_group_id` | string | no | Optional M13 mutual-exclusion group ID for branching quest pairs |
| `requires_story_flag` | string | no | Optional M13 story flag required to unlock quest |
| `choices` | object[] | no | Optional M13 branching choices (max `16`): `{ "id", "label", "summary", "sets_story_flag", "next_quest_id", "reward_currency", "reward_booster_id", "reward_cosmetic_id" }` |

## `beats.json` (optional, M13)

Root object: `{ "beats": [ ... ] }`. Declarative clubhouse narrative beat
sheets triggered on club entry or progression milestones (`world/narrative.*`).

- Beat keys: `id` (slug), `club_id` (optional, `""` = hub/global), `priority`
  (int, default `0`), `repeatable` (bool, default `false`), `condition`
  (`min_badges`, `max_badges`, `require_champion`, `min_spire_clears`,
  `requires_story_flag`, `forbids_story_flag`, `requires_completed_quest_id`),
  and `steps[]` (max `128`).
- Step keys: `speaker_name`, `speaker_portrait`, `speaker_npc_id`, `line`
  (required), `mood_id` (optional palette-LUT mood), and `choices[]` (max `16`:
  `id`, `label`, `response_line`, `sets_story_flag`, `reward_currency`,
  `unlocks_quest_id`).

## `spire.json` (optional, M13)

Root object: `{ "relics": [ ... ], "encounters": [ ... ] }`. Defines the
repeatable **Relic Spire** roguelite mode (`world/spire.*`, `SpireState`,
isolated run save `spire_run_<pack_id>.json` + `.bak`, `<= 256 KiB`).

- `relics[]` keys: `id` (slug), `name` (required), `description`, `rarity`
  (`common`/`uncommon`/`rare`), `icon_key`, `emblem` (`EmblemDef`), `life_bonus`,
  `starting_hand_bonus`, `shop_price`.
- `encounters[]` keys: `id` (slug), `floor_min`, `floor_max`, `tier`
  (`standard`/`elite`/`boss`), `name` (required), `title`, `portrait`, `deck_id`,
  `ai_tier`, `ai_profile`, `modifiers` (`ModifierFlags`), `enemy_emblems` (max
  `64` `EmblemDef`), `reward_currency`, `mood_id`.

## `locales/*.json` (optional, M13)

Referenced from `pack.json` `locales[]` (`code`, `display_name`, `file`,
optional `font_file`). Root object keys (all optional maps except metadata):
`code`, `display_name`, `font_file`, `ui_strings`, `card_names`, `card_rules`,
`card_flavors`, `club_names`, `npc_names`, `npc_greetings`, `quest_titles`,
`quest_descriptions`, and `beat_lines`. Strings are scanned into
`DynamicGlyphAtlas` (up to `2048` glyphs) at runtime.

## `rivals.json` (optional)

Root object: `{ "rivals": [ ... ] }`. Multi-stage recurring rival arcs that
appear in clubs as badge/stage requirements are met.

Arc object keys: `id` (slug), `name` (non-empty), `title` (non-empty),
`portrait` (optional slug), `stages` (non-empty array).

Stage object keys:

| Key | Type | Required | Contract |
|---|---|---|---|
| `id` | slug string | yes | Unique ASCII slug across all rival arcs |
| `stage_index` | integer | no | Defaults to array index |
| `min_badges` | integer | no | Default `0`, `>= 0` |
| `required_prev_stage_won` | boolean | no | Default `false` |
| `club_id` | identifier string | yes | Valid club ID from `clubs.json` |
| `deck_id` | identifier string | yes | Valid deck ID from `decks.json` |
| `ai_tier` | string | no | `"rookie"`, `"veteran"`, or `"master"` |
| `reward_currency` | integer | no | Default `0`, `>= 0` |
| `reward_booster_id` | string | no | Optional valid booster ID |
| `greeting` | string | yes | Non-empty pre-duel line |
| `victory_line` | string | no | Default `""` |
| `defeat_line` | string | no | Default `""` |
| `dialogue_variants` | object[] | no | Optional contextual lines (same format as NPCs) |
| `duel_bgm` | slug string | no | Optional `audio/<stem>.ogg` override |
| `ai_profile` | object | no | M12.4 optional numeric `AiProfile` for this rival stage |
| `ai_tells` | object[] | no | M12.4 optional honest `ai_tells` lines for this rival stage |

## `tutorial.json` (optional)

Defines a pack-authored practice tutorial board and declarative coaching hints
loaded into `world::TutorialDef` (`pack.has_tutorial = true`). When omitted,
ManaClub synthesizes a practice tutorial and uses built-in hints via
`tutorial_hint_for_state()`. All objects enforce `reject_unknown_keys(...)`
within the standard `<= 4 MiB` / depth `<= 32` pack JSON limits.

| Key | Type | Required | Contract |
|---|---|---|---|
| `seed` | uint64 | no | Deterministic RNG seed (default `1001`) |
| `tutor_npc` | object | yes | Tutor metadata object (see below) |
| `player` | object | yes | Same `PuzzleSideSetup` format as `puzzles.json` (`life`, `hand`, `battlefield`, `graveyard`, `library`, `exile`) |
| `opponent` | object | yes | Same `PuzzleSideSetup` format as `puzzles.json` |
| `hints` | object[] | no | Ordered closed-predicate coaching hint rules (first match wins; falls back to built-in hints when empty or unmatched) |

### `tutor_npc` object

Allowed keys: `id` (required valid ASCII slug), `name` (required non-empty
string), `title` (default `"Club Tutor"`), `role` (`"member"`, `"leader"`,
`"champion"`, or `"rival"`), `portrait` (optional valid ASCII slug),
`greeting`, `victory_line`, `defeat_line`, `ai_tier` (`"rookie"`, `"veteran"`,
or `"master"`), and `duel_bgm` (optional valid ASCII slug). `reward_currency`
is always fixed at `0`.

### `hints` entry object

Every predicate field is optional; all specified fields must match (logical
AND). Rules are evaluated in order by `world::match_tutorial_hint(...)` and the
first matching rule supplies `text`:

| Key | Type | Contract |
|---|---|---|
| `phase` | string | Optional `Phase` enum name (same names accepted by `puzzles.json`, e.g. `"main_1"`, `"combat_attackers"`, `"combat_blockers"`, `"main_2"`) |
| `min_turn` | integer | Optional minimum turn number (`>= 1`) |
| `max_turn` | integer | Optional maximum turn number (`>= 1`; must satisfy `min_turn <= max_turn` when both are set) |
| `targeting` | boolean | Whether player is currently selecting a target |
| `has_selected_hand` | boolean | Whether a hand card is currently selected |
| `stack_nonempty` | boolean | Whether the LIFO stack currently has at least one item |
| `has_playable_land` | boolean | Whether player can play a land from hand |
| `has_castable_spell` | boolean | Whether player can legally cast a spell now |
| `has_attackers` | boolean | Whether player has legal ready attackers |
| `text` | string | **Required.** Non-empty portrait hint text, **<= 46 chars** (`world::max_tutorial_hint_length`) |

Validation & soft-lint rules (`world::lint_pack` / `world::validate_pack`):
- `tutor_npc.id` must be a valid ASCII slug; `tutor_npc.name` must be non-empty.
- `tutor_npc.portrait` and `tutor_npc.duel_bgm` must be valid ASCII slugs when
  non-empty (and referenced assets are cross-checked against pack inventory).
- `player` and `opponent` are validated through `validate_puzzle(...)` (as a
  synthetic `main_1` board named `"tutorial"`), enforcing card IDs, token
  rules, attachment indices, `max_creature_slots` / `max_support_slots` caps,
  and positive life totals.
- Every `hints[i].text` must be non-empty and `<= 46` characters; `min_turn` and
  `max_turn` must be `>= 1` with `min_turn <= max_turn`.
- Soft-lint warnings fire when `hints` is empty (built-in hints will be used)
  or when `player` has both an empty `hand` and empty `library`.

## Optional `art/` and `audio/` assets

### `art/` (PNG + Labrador `SpriteSheet` JSON)

- Referenced sprite sheets (`card_art`, `portraits`, `badges`, `overworld`,
  `card_back`, `card_frames`) load when both `art/<stem>.png` and
  `art/<stem>.json` exist. Missing sheets or frames fall back gracefully to
  procedural drawing.
- Every PNG must contain **<= 256 unique RGBA colors** (enforced as an error by
  `ManaClubPackValidator`; export transparent sheets as 8-bit paletted mode `'P'`
  with `tRNS` chunks). **Do not use `.dds`/S3TC**. Rendered with
  `TextureFilter::point`.
- `art_sheets.overworld` resolves **42 standard frames** (32 character walk
  frames `{player|npc_member|npc_leader|npc_champion}_{down|up|left|right}_{0|1}`
  plus 10 Hub station frames `station_shop`, `station_deck`,
  `station_tournament`, `station_trophy`, `station_directory`, `station_limited`,
  `station_puzzles`, `station_bounties`, `station_skirmish`, `station_spire`),
  plus any optional `room.floor_tile_key` / `room.table_tile_key` overrides.
- `art_sheets.card_back` checks `"default"` and any cosmetic `art_key` matching
  equipped `card_back` cosmetics; `art_sheets.card_frames` provides optional
  custom frame sprites.

### `audio/` (Ogg Vorbis `.ogg` streams)

- Global pack stems (`club_bgm`, `duel_bgm`, `boss_bgm`, `cup_bgm`,
  `puzzle_bgm`, `victory_bgm`, `spire_bgm`), adaptive layer stems
  (`audio.adaptive_layers`: `duel_tension_stem`, `duel_low_life_stem` in demo),
  plus per-club `room_bgm`/`duel_bgm`, per-NPC `duel_bgm`, and per-rival-stage
  `duel_bgm` stream from `audio/<stem>.ogg`.
- In Emscripten builds, 8 non-hub mode BGMs & adaptive stems (`duel_bgm.ogg`,
  `boss_bgm.ogg`, `cup_bgm.ogg`, `puzzle_bgm.ogg`, `victory_bgm.ogg`,
  `spire_bgm.ogg`, `duel_tension_stem.ogg`, `duel_low_life_stem.ogg`) from
  `MANACLUB_ACTIVE_PACK` are split out of `ManaClub.data` and staged as flat
  files warmed asynchronously by `sw.js`.
- Playback unlocks automatically on the first user tap/click in browsers.
