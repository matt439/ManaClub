#include "world/pack.h"

#include "world/campaign.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace manaclub::world
{
namespace
{
	constexpr std::size_t k_max_expanded_deck_cards =
		static_cast<std::size_t>(max_total_deck_cards_cap);
	constexpr std::size_t k_max_activated_abilities = 32;
	constexpr std::size_t k_max_booster_slots = 32;
	constexpr int k_max_booster_slot_count = 64;
	constexpr int k_max_booster_total_cards = 64;
	constexpr int k_max_cube_pack_count = 24;
	constexpr int k_max_cube_pack_size = 64;
	constexpr int k_max_cube_total_draft_cards = 512;
	constexpr int k_max_cube_sealed_pool_size = 512;

	using RoomReachabilityGrid = std::array<std::array<bool, room_grid_width>, room_grid_height>;

	constexpr std::array<std::pair<int, int>, 4> k_room_dirs = {{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};

	bool is_room_reachable_or_adjacent(const RoomReachabilityGrid& visited, int x, int y) noexcept
	{
		if (visited[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)])
		{
			return true;
		}
		for (const auto [dx, dy] : k_room_dirs)
		{
			const int nx = x + dx;
			const int ny = y + dy;
			if (nx >= 0 && nx < room_grid_width && ny >= 0 && ny < room_grid_height &&
				visited[static_cast<std::size_t>(ny)][static_cast<std::size_t>(nx)])
			{
				return true;
			}
		}
		return false;
	}

	int duplicate_refund_unit(const PackData& pack, rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return std::max(0, pack.duplicate_refund.common);
		case rules::CardRarity::uncommon:
			return std::max(0, pack.duplicate_refund.uncommon);
		case rules::CardRarity::rare:
			return std::max(0, pack.duplicate_refund.rare);
		}
		return 0;
	}

	int shard_refund_unit(const PackData& pack, rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return std::max(0, pack.crafting_shards.refund_common);
		case rules::CardRarity::uncommon:
			return std::max(0, pack.crafting_shards.refund_uncommon);
		case rules::CardRarity::rare:
			return std::max(0, pack.crafting_shards.refund_rare);
		}
		return 0;
	}

	int shard_cost_unit(const PackData& pack, rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return std::max(0, pack.crafting_shards.cost_common);
		case rules::CardRarity::uncommon:
			return std::max(0, pack.crafting_shards.cost_uncommon);
		case rules::CardRarity::rare:
			return std::max(0, pack.crafting_shards.cost_rare);
		}
		return 0;
	}

	std::int64_t saturating_add_i64(std::int64_t a, std::int64_t b) noexcept
	{
		constexpr std::int64_t max_val = std::numeric_limits<std::int64_t>::max();
		if (b > 0 && a > max_val - b)
		{
			return max_val;
		}
		return a + b;
	}

	std::int64_t saturating_mul_i64(std::int64_t a, std::int64_t b) noexcept
	{
		if (a <= 0 || b <= 0)
		{
			return 0;
		}
		constexpr std::int64_t max_val = std::numeric_limits<std::int64_t>::max();
		if (a > max_val / b)
		{
			return max_val;
		}
		return a * b;
	}

	std::int64_t shard_total_to_coin_ev(const PackData& pack, std::int64_t total_shards) noexcept
	{
		if (total_shards <= 0)
		{
			return 0;
		}

		// Exact maximum Coin liquidation rate across rarities via craft->salvage:
		// dup_r / (cost_r - refund_r) where cost_r > refund_r.
		constexpr std::array<rules::CardRarity, 3> rarities = {
			rules::CardRarity::common,
			rules::CardRarity::uncommon,
			rules::CardRarity::rare,
		};
		std::int64_t best_num = 0;
		std::int64_t best_den = 1;
		for (const rules::CardRarity r : rarities)
		{
			const std::int64_t dup = duplicate_refund_unit(pack, r);
			const std::int64_t cost = shard_cost_unit(pack, r);
			const std::int64_t refund = shard_refund_unit(pack, r);
			if (dup <= 0 || cost <= refund)
			{
				continue;
			}
			const std::int64_t den = cost - refund;
			// dup, cost, refund are non-negative int values, so dup * best_den <= INT_MAX^2 <
			// INT64_MAX.
			if (best_num == 0 || dup * best_den > best_num * den)
			{
				best_num = dup;
				best_den = den;
			}
		}
		if (best_num <= 0)
		{
			return 0;
		}
		constexpr std::int64_t max_val = std::numeric_limits<std::int64_t>::max();
		if (total_shards > (max_val - (best_den - 1)) / best_num)
		{
			return max_val;
		}
		return (total_shards * best_num + (best_den - 1)) / best_den;
	}

	std::int64_t ceil_mul_div_i64(std::int64_t a, std::int64_t b, std::int64_t den) noexcept
	{
		if (a <= 0 || b <= 0 || den <= 0)
		{
			return 0;
		}
		constexpr std::int64_t max_val = std::numeric_limits<std::int64_t>::max();
		const std::int64_t prod = saturating_mul_i64(a, b);
		if (prod == max_val)
		{
			return max_val;
		}
		return ((prod - 1) / den) + 1;
	}

	bool is_boolean_per_duel_metric(PredicateMetric metric) noexcept
	{
		switch (metric)
		{
		case PredicateMetric::win_duel:
		case PredicateMetric::win_mono_color:
		case PredicateMetric::win_high_life:
		case PredicateMetric::win_with_modifier:
		case PredicateMetric::win_with_color:
		case PredicateMetric::defeat_club_with_modifier:
		case PredicateMetric::solve_puzzle:
		case PredicateMetric::win_cup_round:
		case PredicateMetric::play_limited_match:
		case PredicateMetric::win_rematch:
		case PredicateMetric::win_with_subtype:
			return true;
		default:
			return false;
		}
	}

	bool is_allowed_bounty_metric(PredicateMetric metric) noexcept
	{
		switch (metric)
		{
		case PredicateMetric::win_duel:
		case PredicateMetric::win_mono_color:
		case PredicateMetric::win_high_life:
		case PredicateMetric::cast_spells_in_duel:
		case PredicateMetric::summon_creatures_in_duel:
		case PredicateMetric::deal_damage_in_duel:
		case PredicateMetric::use_cycling_or_flashback:
		case PredicateMetric::win_with_modifier:
		case PredicateMetric::win_with_color:
		case PredicateMetric::defeat_npc:
		case PredicateMetric::solve_puzzle:
		case PredicateMetric::win_cup_round:
		case PredicateMetric::play_limited_match:
		case PredicateMetric::win_rematch:
		case PredicateMetric::win_with_subtype:
			return true;
		default:
			return false;
		}
	}

	BoosterDef make_standard_limited_pool_shape(int subpack_count, int subpack_size)
	{
		BoosterDef shape;
		if (subpack_count <= 0 || subpack_size <= 0)
		{
			return shape;
		}
		int rare_count = 0;
		int uncommon_count = 0;
		int common_count = 0;
		if (subpack_size >= 3)
		{
			rare_count = std::max(1, (subpack_size + 5) / 10);
			uncommon_count = (subpack_size * 3) / 10;
			common_count = subpack_size - rare_count - uncommon_count;
		}
		else
		{
			common_count = subpack_size;
		}
		if (common_count > 0)
		{
			shape.slots.push_back({rules::CardRarity::common, common_count * subpack_count, {}});
		}
		if (uncommon_count > 0)
		{
			shape.slots.push_back(
				{rules::CardRarity::uncommon, uncommon_count * subpack_count, {}});
		}
		if (rare_count > 0)
		{
			shape.slots.push_back({rules::CardRarity::rare, rare_count * subpack_count, {}});
		}
		return shape;
	}

#if defined(__GNUC__) || defined(__clang__)
#define MANACLUB_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define MANACLUB_NOINLINE __declspec(noinline)
#else
#define MANACLUB_NOINLINE
#endif

	struct DiagPiece
	{
		union
		{
			const char* str;
			std::uint64_t uval;
		} data;
		std::int32_t tag = 0; // >=0: text length, -1: c-string, -2: unsigned, -3: negative

		DiagPiece(const char* s) noexcept : tag(-1)
		{
			data.str = s;
		}
		DiagPiece(std::string_view s) noexcept : tag(static_cast<std::int32_t>(s.size()))
		{
			data.str = s.data();
		}
		DiagPiece(const std::string& s) noexcept : tag(static_cast<std::int32_t>(s.size()))
		{
			data.str = s.data();
		}
		DiagPiece(int v) noexcept : tag(v < 0 ? -3 : -2)
		{
			data.uval =
				v < 0 ? (0ULL - static_cast<std::uint64_t>(v)) : static_cast<std::uint64_t>(v);
		}
		DiagPiece(std::int64_t v) noexcept : tag(v < 0 ? -3 : -2)
		{
			data.uval =
				v < 0 ? (0ULL - static_cast<std::uint64_t>(v)) : static_cast<std::uint64_t>(v);
		}
		DiagPiece(std::size_t v) noexcept : tag(-2)
		{
			data.uval = static_cast<std::uint64_t>(v);
		}
	};

	void append_diag_pieces(std::string& msg, std::initializer_list<DiagPiece> pieces)
	{
		for (const DiagPiece& p : pieces)
		{
			if (p.tag >= 0)
			{
				msg.append(p.data.str, static_cast<std::size_t>(p.tag));
				continue;
			}
			if (p.tag == -1)
			{
				if (p.data.str != nullptr)
				{
					msg.append(p.data.str, std::strlen(p.data.str));
				}
				continue;
			}
			char buf[24];
			char* end = buf + sizeof(buf);
			char* cur = end;
			std::uint64_t v = p.data.uval;
			do
			{
				*--cur = static_cast<char>('0' + (v % 10));
				v /= 10;
			} while (v != 0);
			if (p.tag == -3)
			{
				*--cur = '-';
			}
			msg.append(cur, static_cast<std::size_t>(end - cur));
		}
	}

	MANACLUB_NOINLINE void add_diag(std::vector<PackDiagnostic>& out,
									PackDiagnosticSeverity severity, std::string_view file,
									std::string_view entity_id, std::string_view field,
									std::string_view message)
	{
		out.push_back(PackDiagnostic{
			severity,
			std::string(file),
			std::string(entity_id),
			std::string(field),
			std::string(message),
			{},
		});
	}

#if !defined(__EMSCRIPTEN__)
	enum class CardMatchFilter : std::uint8_t
	{
		non_token,
		non_token_non_basic,
		valid_token,
	};

	inline char lower_ascii_char(char ch) noexcept
	{
		if (ch >= 'A' && ch <= 'Z')
		{
			return static_cast<char>(ch - 'A' + 'a');
		}
		return ch;
	}

	void set_last_suggestion(std::vector<PackDiagnostic>& out, std::string_view suggestion)
	{
		if (!out.empty() && !suggestion.empty())
		{
			out.back().suggestion.assign(suggestion);
		}
	}

	std::string_view closest_in_set(std::string_view input, const std::set<std::string>& ids)
	{
		if (ids.empty() || input.empty())
		{
			return {};
		}
		std::vector<std::string_view> candidates;
		candidates.reserve(ids.size());
		for (const std::string& id : ids)
		{
			candidates.push_back(id);
		}
		return closest_match(input, candidates);
	}

	std::string_view
	closest_in_sheet_map(std::string_view input,
						 const std::map<std::string, std::set<std::string>>& sheets)
	{
		if (sheets.empty() || input.empty())
		{
			return {};
		}
		std::vector<std::string_view> candidates;
		candidates.reserve(sheets.size());
		for (const auto& entry : sheets)
		{
			candidates.push_back(entry.first);
		}
		return closest_match(input, candidates);
	}

	bool is_token_allowed_type(const rules::CardDef& card) noexcept;

	std::string_view
	closest_in_card_map(std::string_view input,
						const std::map<std::string, const rules::CardDef*>& card_map,
						CardMatchFilter filter)
	{
		if (card_map.empty() || input.empty())
		{
			return {};
		}
		std::vector<std::string_view> candidates;
		candidates.reserve(card_map.size());
		for (const auto& [id, def] : card_map)
		{
			if (filter == CardMatchFilter::valid_token &&
				(!def->is_token || !is_token_allowed_type(*def)))
			{
				continue;
			}
			if (filter == CardMatchFilter::non_token && def->is_token)
			{
				continue;
			}
			if (filter == CardMatchFilter::non_token_non_basic &&
				(def->is_token || is_basic_land(*def)))
			{
				continue;
			}
			candidates.push_back(id);
		}
		return closest_match(input, candidates);
	}
#endif

	MANACLUB_NOINLINE void add_diag_parts(std::vector<PackDiagnostic>& out,
										  PackDiagnosticSeverity severity, std::string_view file,
										  std::string_view entity_id, std::string_view field,
										  std::initializer_list<DiagPiece> parts)
	{
		std::string msg;
		append_diag_pieces(msg, parts);
		add_diag(out, severity, file, entity_id, field, msg);
	}

	void add_pack_diag_impl(std::vector<PackDiagnostic>& out, PackDiagnosticSeverity severity,
							std::string_view pack_id, std::string_view file,
							std::string_view entity_id, std::string_view field,
							std::initializer_list<DiagPiece> parts)
	{
		std::string msg;
		msg.append("Pack '", 6);
		msg.append(pack_id);
		msg.append("' ", 2);
		append_diag_pieces(msg, parts);
		add_diag(out, severity, file, entity_id, field, msg);
	}

	MANACLUB_NOINLINE void add_pack_err(std::vector<PackDiagnostic>& out, std::string_view pack_id,
										std::string_view file, std::string_view entity_id,
										std::string_view field,
										std::initializer_list<DiagPiece> parts)
	{
		add_pack_diag_impl(out, PackDiagnosticSeverity::error, pack_id, file, entity_id, field,
						   parts);
	}

	MANACLUB_NOINLINE void add_pack_warn(std::vector<PackDiagnostic>& out, std::string_view pack_id,
										 std::string_view file, std::string_view entity_id,
										 std::string_view field,
										 std::initializer_list<DiagPiece> parts)
	{
		add_pack_diag_impl(out, PackDiagnosticSeverity::warning, pack_id, file, entity_id, field,
						   parts);
	}

	bool is_valid_hex_string(std::string_view hex) noexcept
	{
		if (hex.size() != 6 && hex.size() != 8)
		{
			return false;
		}
		for (const char ch : hex)
		{
			const bool is_digit = ch >= '0' && ch <= '9';
			const bool is_lower = ch >= 'a' && ch <= 'f';
			const bool is_upper = ch >= 'A' && ch <= 'F';
			if (!is_digit && !is_lower && !is_upper)
			{
				return false;
			}
		}
		return true;
	}

	bool is_token_allowed_type(const rules::CardDef& card) noexcept
	{
		return card.type == rules::CardType::creature || card.type == rules::CardType::artifact ||
			   (card.type == rules::CardType::enchantment && !card.is_aura);
	}

	bool is_permanent_ability_host(const rules::CardDef& card) noexcept
	{
		const bool can_have_static = card.type == rules::CardType::creature ||
									 card.type == rules::CardType::artifact ||
									 card.type == rules::CardType::enchantment;
		return can_have_static && !card.is_equipment && !card.is_aura;
	}

	bool is_creature_only_trigger_event(rules::TriggerEvent event) noexcept
	{
		switch (event)
		{
		case rules::TriggerEvent::when_dies:
		case rules::TriggerEvent::when_attacks:
		case rules::TriggerEvent::when_deals_combat_damage:
		case rules::TriggerEvent::when_blocks:
		case rules::TriggerEvent::when_becomes_blocked:
			return true;
		default:
			return false;
		}
	}

	bool is_non_vanilla_card(const rules::CardDef& card) noexcept
	{
		if (card.type == rules::CardType::land)
		{
			return false;
		}
		return !card.keywords.empty() || !card.effects.empty() || card.has_x_cost ||
			   card.cycling_cost.has_value() || card.flashback_cost.has_value() ||
			   !card.modal_options.empty() ||
			   card.additional_cost.kind != rules::AdditionalCostKind::none ||
			   !card.saga_chapters.empty() || !card.activated_abilities.empty() ||
			   !card.static_buffs.empty() || !card.cost_modifiers.empty() ||
			   !card.static_rules.empty() || !card.triggers.empty() || card.ward_cost > 0 ||
			   card.grants_ward_cost > 0 || !card.protection_colors.empty() ||
			   !card.grants_protection_colors.empty() || !card.replacements.empty() ||
			   card.is_equipment || card.is_aura || card.has_delve || card.has_convoke ||
			   card.escape_cost.has_value() || card.kicker_cost.has_value() ||
			   card.multi_face_kind != rules::MultiFaceKind::none ||
			   !card.loyalty_abilities.empty();
	}

	void validate_mana_cost(std::vector<PackDiagnostic>& out, const std::string& pack_id,
							const std::string& card_id, const std::string& field_name,
							const rules::ManaCost& cost)
	{
		if (cost.generic < 0)
		{
			add_pack_err(out, pack_id, "cards.json", card_id, field_name,
						 {"card '", card_id, "' '", field_name, "' generic cost must be >= 0."});
		}
		for (const int colored_cost : cost.colored)
		{
			if (colored_cost < 0)
			{
				add_pack_err(
					out, pack_id, "cards.json", card_id, field_name,
					{"card '", card_id, "' '", field_name, "' colored costs must be >= 0."});
				break;
			}
		}
	}

	void validate_asset_slug(std::vector<PackDiagnostic>& out, const std::string& pack_id,
							 const char* file, const std::string& entity_id, const char* field,
							 std::string_view stem)
	{
		if (!stem.empty() && !is_valid_slug(stem))
		{
			add_pack_err(out, pack_id, file, entity_id, field,
						 {field, " value '", stem, "' must be a valid ASCII slug ([a-z0-9_-]+, 1..",
						  max_slug_length, " chars)."});
		}
	}

	struct EffectSourceContext
	{
		bool allow_use_x = false;
		bool is_trigger = false;
		std::optional<rules::TriggerEvent> trigger_event = std::nullopt;
		bool is_spell = false;
		bool is_emblem = false;
		std::optional<rules::CardType> card_type = std::nullopt;
		bool sacrifice_self = false;
		const char* file = "cards.json";
	};

	std::string effect_source_noun(const EffectSourceContext& source)
	{
		if (!source.is_emblem)
		{
			return "card";
		}
		const std::string_view file = source.file;
		if (file == "cards.json")
		{
			return "card";
		}
		if (file == "spire.json")
		{
			return "spire entry";
		}
		return "NPC";
	}

	void collect_effect_diagnostics(std::vector<PackDiagnostic>& out,
									std::set<std::string>& referenced_tokens,
									const std::string& pack_id, const std::string& entity_id,
									const std::string& field, const rules::SpellEffect& effect,
									const EffectSourceContext& source,
									const std::map<std::string, const rules::CardDef*>& card_map)
	{
		const std::string context =
			source.is_emblem ? "Pack '" + pack_id + "' " + effect_source_noun(source) + " '" + entity_id + "' emblem trigger '" +
								   std::string(rules::to_string(*source.trigger_event)) + "'"
							 : (source.is_trigger
									? "Pack '" + pack_id + "' card '" + entity_id + "' trigger '" +
										  std::string(rules::to_string(*source.trigger_event)) + "'"
									: "Pack '" + pack_id + "' card '" + entity_id + "'");

		const auto err = [&](std::string_view suffix, std::initializer_list<DiagPiece> parts)
		{
			std::string sub_field = field;
			sub_field.append(suffix);
			std::string msg = context;
			append_diag_pieces(msg, parts);
			add_diag(out, PackDiagnosticSeverity::error, source.file, entity_id, sub_field, msg);
		};

		if (effect.use_x && !source.allow_use_x)
		{
			err(".use_x", {" cannot set 'use_x=true' unless card has 'has_x_cost=true' on a cast "
						   "spell effect."});
		}

		if (!source.is_trigger && effect.target == rules::EffectTarget::self &&
			(source.is_spell || effect.kind != rules::EffectKind::transform_permanent))
		{
			err(".target", {" non-trigger spell cannot use target 'self'."});
		}
		if (source.is_trigger &&
			(source.trigger_event == rules::TriggerEvent::when_cast_self ||
			 source.trigger_event == rules::TriggerEvent::when_dies ||
			 source.trigger_event == rules::TriggerEvent::when_leaves_battlefield) &&
			effect.target == rules::EffectTarget::self)
		{
			err(".target", {" cannot use target 'self'."});
		}

		if (effect.kind != rules::EffectKind::create_tokens && !effect.token_card_id.empty())
		{
			err(".token_id", {" cannot specify 'token_id' unless kind is 'create_tokens'."});
		}

		if (effect.kind != rules::EffectKind::add_mana && effect.mana_color.has_value())
		{
			err(".mana_color", {" cannot specify 'mana_color' unless kind is 'add_mana'."});
		}

		const bool is_token_spawn = effect.kind == rules::EffectKind::create_tokens ||
									effect.kind == rules::EffectKind::create_token_copy;
		if (!is_token_spawn &&
			(effect.enters_tapped || effect.haste || effect.sacrifice_at_end_step))
		{
			err("", {" cannot specify 'enters_tapped', 'haste', or 'sacrifice_at_end_step' "
					 "unless kind is 'create_tokens' or 'create_token_copy'."});
		}
		if (effect.kind != rules::EffectKind::buff_until_eot &&
			effect.kind != rules::EffectKind::add_keyword_counter &&
			!effect.grants_keywords.empty())
		{
			err(".grants_keywords", {" cannot specify 'grants_keywords' unless kind is "
									 "'buff_until_eot' or 'add_keyword_counter'."});
		}

		switch (effect.kind)
		{
		case rules::EffectKind::add_plus_counters:
		case rules::EffectKind::add_shield_counters:
		case rules::EffectKind::add_minus_counters:
		case rules::EffectKind::add_stun_counters:
		case rules::EffectKind::add_charge_counters:
			if (!effect.use_x && effect.amount < 1)
			{
				err(".amount", {" '", rules::to_string(effect.kind), "' requires amount >= 1."});
			}
			if (effect.use_x && effect.amount < 0)
			{
				err(".amount", {" '", rules::to_string(effect.kind), "' requires amount >= 0."});
			}
			if (effect.target == rules::EffectTarget::any)
			{
				err(".target", {" '", rules::to_string(effect.kind), "' cannot use target 'any'."});
			}
			break;
		case rules::EffectKind::add_keyword_counter:
			if (effect.grants_keywords.empty())
			{
				err(".grants_keywords",
					{" 'add_keyword_counter' requires non-empty 'grants_keywords'."});
			}
			if (effect.target == rules::EffectTarget::any)
			{
				err(".target", {" 'add_keyword_counter' cannot use target 'any'."});
			}
			break;
		case rules::EffectKind::prevent_combat_damage:
			if (effect.target != rules::EffectTarget::default_target)
			{
				err(".target", {" 'prevent_combat_damage' must use default target."});
			}
			break;
		case rules::EffectKind::deal_damage:
			if (effect.target == rules::EffectTarget::self)
			{
				err(".target", {" 'deal_damage' cannot use target 'self'."});
			}
			[[fallthrough]];
		case rules::EffectKind::deal_damage_all:
		case rules::EffectKind::draw_cards:
		case rules::EffectKind::gain_life:
		case rules::EffectKind::mill:
		case rules::EffectKind::discard_opponent:
			if (!effect.use_x && effect.amount < 1)
			{
				err(".amount", {" '", rules::to_string(effect.kind), "' requires amount >= 1."});
			}
			if (effect.use_x && effect.amount < 0)
			{
				err(".amount", {" '", rules::to_string(effect.kind), "' requires amount >= 0."});
			}
			break;
		case rules::EffectKind::scry:
			if (!effect.use_x && (effect.amount < 1 || effect.amount > 5))
			{
				err(".amount", {" 'scry' requires amount in [1, 5]."});
			}
			if (effect.use_x && effect.amount < 0)
			{
				err(".amount", {" 'scry' requires amount >= 0."});
			}
			break;
		case rules::EffectKind::add_mana:
			if (effect.amount < 1)
			{
				err(".amount", {" 'add_mana' requires amount >= 1."});
			}
			if (!effect.mana_color.has_value())
			{
				err(".mana_color", {" 'add_mana' requires 'mana_color'."});
			}
			break;
		case rules::EffectKind::bounce_creature:
		case rules::EffectKind::destroy_support:
			if (effect.target == rules::EffectTarget::any ||
				effect.target == rules::EffectTarget::self)
			{
				err(".target", {" '", rules::to_string(effect.kind), "' cannot use target '",
								rules::to_string(effect.target), "'."});
			}
			break;
		case rules::EffectKind::reanimate_creature:
		case rules::EffectKind::return_from_graveyard:
			if (effect.target != rules::EffectTarget::default_target)
			{
				err(".target", {" '", rules::to_string(effect.kind), "' must use default target."});
			}
			break;
		case rules::EffectKind::create_tokens:
		{
			if (!effect.use_x && effect.amount < 1)
			{
				err(".amount", {" 'create_tokens' requires amount >= 1."});
			}
			if (effect.use_x && effect.amount < 0)
			{
				err(".amount", {" 'create_tokens' requires amount >= 0."});
			}
			if (effect.amount > max_tokens_per_effect)
			{
				err(".amount", {" 'create_tokens' amount ", effect.amount,
								" exceeds max_tokens_per_effect (", max_tokens_per_effect, ")."});
			}
			if (effect.target != rules::EffectTarget::default_target)
			{
				err(".target", {" 'create_tokens' must use default target."});
			}
			if (effect.token_card_id.empty())
			{
				err(".token_id", {" 'create_tokens' requires non-empty 'token_id'."});
			}
			else
			{
				referenced_tokens.insert(effect.token_card_id);
				const auto found = card_map.find(effect.token_card_id);
				if (found == card_map.end())
				{
					err(".token_id", {" 'create_tokens' references unknown token_id '",
									  effect.token_card_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_card_map(effect.token_card_id, card_map,
																 CardMatchFilter::valid_token));
#endif
				}
				else if (!found->second->is_token || !is_token_allowed_type(*found->second))
				{
					err(".token_id", {" 'create_tokens' token_id '", effect.token_card_id,
									  "' must reference a creature, artifact, or non-aura "
									  "enchantment card with is_token=true."});
				}
			}
			break;
		}
		case rules::EffectKind::create_token_copy:
		{
			if (!effect.use_x && effect.amount < 1)
			{
				err(".amount", {" 'create_token_copy' requires amount >= 1."});
			}
			if (effect.use_x && effect.amount < 0)
			{
				err(".amount", {" 'create_token_copy' requires amount >= 0."});
			}
			if (effect.amount > max_tokens_per_effect)
			{
				err(".amount", {" 'create_token_copy' amount ", effect.amount,
								" exceeds max_tokens_per_effect (", max_tokens_per_effect, ")."});
			}
			break;
		}
		case rules::EffectKind::exile_creature:
			if (effect.target == rules::EffectTarget::any ||
				effect.target == rules::EffectTarget::self)
			{
				err(".target", {" 'exile_creature' cannot use target '",
								rules::to_string(effect.target), "'."});
			}
			break;
		case rules::EffectKind::counter_spell:
		case rules::EffectKind::destroy_all_creatures:
			if (effect.target != rules::EffectTarget::default_target)
			{
				err(".target", {" '", rules::to_string(effect.kind), "' must use default target."});
			}
			break;
		case rules::EffectKind::drain_life:
			if (!effect.use_x && effect.amount < 1)
			{
				err(".amount", {" 'drain_life' requires amount >= 1."});
			}
			if (effect.use_x && effect.amount < 0)
			{
				err(".amount", {" 'drain_life' requires amount >= 0."});
			}
			break;
		case rules::EffectKind::fight:
			if (effect.target == rules::EffectTarget::any ||
				effect.target == rules::EffectTarget::self)
			{
				err(".target",
					{" 'fight' cannot use target '", rules::to_string(effect.target), "'."});
			}
			if (!source.is_spell)
			{
				if (source.is_emblem)
				{
					err("", {" 'fight' cannot be used on emblem triggers (no source creature)."});
				}
				else if (source.sacrifice_self)
				{
					err("",
						{" 'fight' cannot be used on activated abilities with "
						 "'sacrifice_self=true' (source leaves battlefield before resolution)."});
				}
				else if (source.is_trigger &&
						 (source.trigger_event == rules::TriggerEvent::when_cast_self ||
						  source.trigger_event == rules::TriggerEvent::when_dies ||
						  source.trigger_event == rules::TriggerEvent::when_leaves_battlefield))
				{
					err("", {" 'fight' cannot be used on off-battlefield trigger '",
							 rules::to_string(*source.trigger_event), "'."});
				}
				else if (source.card_type.has_value() &&
						 *source.card_type != rules::CardType::creature)
				{
					err("", {" 'fight' on non-spell sources requires a creature card (got '",
							 rules::to_string(*source.card_type), "')."});
				}
			}
			break;
		case rules::EffectKind::opponent_sacrifices:
			if (effect.amount < 0)
			{
				err(".amount", {" 'opponent_sacrifices' requires amount >= 0."});
			}
			if (effect.target != rules::EffectTarget::default_target)
			{
				err(".target", {" 'opponent_sacrifices' must use default target."});
			}
			break;
		case rules::EffectKind::fetch_basic_land:
			if (effect.target != rules::EffectTarget::default_target)
			{
				err(".target", {" 'fetch_basic_land' must use default target."});
			}
			break;
		case rules::EffectKind::destroy_creature:
		case rules::EffectKind::tap_creature:
			if (effect.target == rules::EffectTarget::any ||
				effect.target == rules::EffectTarget::self)
			{
				err(".target", {" '", rules::to_string(effect.kind), "' cannot use target '",
								rules::to_string(effect.target), "'."});
			}
			break;
		case rules::EffectKind::buff_until_eot:
			if (effect.target == rules::EffectTarget::any)
			{
				err(".target", {" 'buff_until_eot' cannot use target 'any'."});
			}
			break;
		case rules::EffectKind::transform_permanent:
			if (effect.target != rules::EffectTarget::default_target &&
				effect.target != rules::EffectTarget::self)
			{
				err(".target", {" 'transform_permanent' must use default or 'self' target."});
			}
			break;
		case rules::EffectKind::none:
			break;
		}
	}

	void validate_effect_list(std::vector<PackDiagnostic>& out,
							  std::set<std::string>& referenced_tokens, const std::string& pack_id,
							  const std::string& entity_id, const std::string& field_label,
							  const std::vector<rules::SpellEffect>& effects,
							  const EffectSourceContext& source,
							  const std::map<std::string, const rules::CardDef*>& card_map)
	{
		int targeted_count = 0;
		for (std::size_t i = 0; i < effects.size(); ++i)
		{
			const rules::SpellEffect& eff = effects[i];
			if (eff.kind == rules::EffectKind::none)
			{
				add_pack_err(out, pack_id, source.file, entity_id,
							 field_label + "[" + std::to_string(i) + "].kind",
							 {(effect_source_noun(source) + " '"), entity_id, "' ", field_label,
							  "[", i, "] cannot have kind 'none'."});
			}
			collect_effect_diagnostics(out, referenced_tokens, pack_id, entity_id,
									   field_label + "[" + std::to_string(i) + "]", eff, source,
									   card_map);
			if (rules::effect_requires_target(eff))
			{
				++targeted_count;
			}
		}
		if (targeted_count > 1)
		{
			add_pack_err(out, pack_id, source.file, entity_id, field_label,
						 {(effect_source_noun(source) + " '"), entity_id, "' ", field_label,
						  " allows at most one targeted sub-effect."});
		}
	}

	// Validates an EmblemDef authored on a card (`creates_emblem`) or in spire.json. When
	// `require_content` is true the emblem must grant at least one static buff or trigger.
	// Effect token references are added to `referenced_tokens` so that tokens created only
	// through emblems do not trigger false 'unused token' warnings.
	void validate_emblem_def(std::vector<PackDiagnostic>& out,
							 std::set<std::string>& referenced_tokens, const std::string& pack_id,
							 const char* file, const std::string& entity_id,
							 const std::string& prefix, const rules::EmblemDef& emb,
							 bool require_content,
							 const std::map<std::string, const rules::CardDef*>& card_map)
	{
		if (emb.id.empty() || !is_valid_slug(emb.id))
		{
			add_pack_err(out, pack_id, file, entity_id, prefix + ".id",
						 {entity_id, " ", prefix, ".id '", emb.id,
						  "' must be a valid ASCII slug ([a-z0-9_-]+, 1..", max_slug_length,
						  " chars)."});
		}
		if (emb.label.empty())
		{
			add_pack_err(out, pack_id, file, entity_id, prefix + ".label",
						 {entity_id, " ", prefix, " must have a non-empty label."});
		}
		if (require_content && emb.static_buffs.empty() && emb.triggers.empty())
		{
			add_pack_err(out, pack_id, file, entity_id, prefix,
						 {entity_id, " ", prefix,
						  " must define at least one static_buff or trigger."});
		}
		for (std::size_t bi = 0; bi < emb.static_buffs.size(); ++bi)
		{
			const rules::StaticBuffDef& b = emb.static_buffs[bi];
			if (b.power_delta == 0 && b.toughness_delta == 0 && b.keywords.empty() &&
				b.ward_delta == 0 && b.protection_colors.empty())
			{
				add_pack_err(out, pack_id, file, entity_id,
							 prefix + ".static_buffs[" + std::to_string(bi) + "]",
							 {entity_id, " ", prefix, ".static_buffs[", bi,
							  "] must modify power, toughness, keywords, ward_delta, or "
							  "protection_colors."});
			}
		}
		for (std::size_t ti = 0; ti < emb.triggers.size(); ++ti)
		{
			const rules::TriggerDef& tr = emb.triggers[ti];
			const std::string tf = prefix + ".triggers[" + std::to_string(ti) + "]";
			if (!rules::is_supported_emblem_trigger_event(tr.event))
			{
				add_pack_err(out, pack_id, file, entity_id, tf + ".event",
							 {entity_id, " ", tf, " emblem trigger does not support event '",
							  rules::to_string(tr.event), "'."});
			}
			if (tr.effects.empty())
			{
				add_pack_err(out, pack_id, file, entity_id, tf,
							 {entity_id, " ", tf, " must define an effect."});
			}
			for (std::size_t efi = 0; efi < tr.effects.size(); ++efi)
			{
				if (tr.effects[efi].target == rules::EffectTarget::self)
				{
					add_pack_err(out, pack_id, file, entity_id,
								 tf + "[" + std::to_string(efi) + "].target",
								 {entity_id, " ", tf, " emblem trigger cannot target 'self'."});
				}
			}
			const EffectSourceContext emb_ctx{false, true,	 tr.event, false,
											  true,	 std::nullopt, false, file};
			validate_effect_list(out, referenced_tokens, pack_id, entity_id, tf, tr.effects, emb_ctx,
								 card_map);
		}
	}

	// Validates `loyalty_abilities` of an ally card or back face (`prefix` is "" or "back_face.").
	void validate_loyalty_abilities(std::vector<PackDiagnostic>& out,
									std::set<std::string>& referenced_tokens,
									const std::string& pack_id, const std::string& card_id,
									const std::string& prefix, rules::CardType card_type,
									const std::vector<rules::LoyaltyAbilityDef>& abilities,
									const std::map<std::string, const rules::CardDef*>& card_map)
	{
		for (std::size_t li = 0; li < abilities.size(); ++li)
		{
			const rules::LoyaltyAbilityDef& ab = abilities[li];
			const std::string ab_field = prefix + "loyalty_abilities[" + std::to_string(li) + "]";
			if (ab.label.empty())
			{
				add_pack_err(out, pack_id, "cards.json", card_id, ab_field + ".label",
							 {"ally card '", card_id, "' ", ab_field,
							  " requires non-empty 'label'."});
			}
			if (ab.effects.empty() && !ab.creates_emblem.has_value())
			{
				add_pack_err(out, pack_id, "cards.json", card_id, ab_field,
							 {"ally card '", card_id, "' ", ab_field,
							  " must define effects or creates_emblem."});
			}
			if (!ab.effects.empty())
			{
				const EffectSourceContext ab_ctx{false,		 false, std::nullopt, false, false,
												 card_type, false, "cards.json"};
				validate_effect_list(out, referenced_tokens, pack_id, card_id, ab_field, ab.effects,
									 ab_ctx, card_map);
			}
			if (ab.creates_emblem.has_value())
			{
				validate_emblem_def(out, referenced_tokens, pack_id, "cards.json", card_id,
									ab_field + ".creates_emblem", *ab.creates_emblem, true,
									card_map);
			}
		}
	}

	struct AggregatedSheetUsage
	{
		std::set<std::string> referenced_frames;
		bool check_unused_frames = true;
		std::string first_field;
	};

	void
	check_sprite_sheet_role(std::vector<PackDiagnostic>& out, const PackAssetInventory& inventory,
							std::map<std::string, AggregatedSheetUsage>& aggregated_usage,
							const std::string& sheet_stem, const std::string& sheet_field,
							const std::set<std::string>& referenced_frames,
							const std::vector<std::pair<std::string, std::string>>& entity_refs,
							bool check_unused_frames)
	{
		if (sheet_stem.empty())
		{
			return;
		}
		const std::string sheet_file = "art/" + sheet_stem + ".json";
		const auto found = inventory.sprite_frames.find(sheet_stem);
		if (found == inventory.sprite_frames.end())
		{
			add_diag_parts(out, PackDiagnosticSeverity::warning, sheet_file, sheet_stem,
						   sheet_field,
						   {"Sprite sheet '", sheet_file, "' referenced by art_sheets.",
							sheet_field, " was not found."});
#if !defined(__EMSCRIPTEN__)
			set_last_suggestion(out, closest_in_sheet_map(sheet_stem, inventory.sprite_frames));
#endif
			return;
		}

		const std::set<std::string>& available = found->second;
		for (const auto& [entity_id, frame_name] : entity_refs)
		{
			if (!available.contains(frame_name))
			{
				add_diag_parts(out, PackDiagnosticSeverity::warning, sheet_file, entity_id,
							   sheet_field,
							   {"Missing sprite frame '", frame_name, "' in '", sheet_file, "'."});
#if !defined(__EMSCRIPTEN__)
				set_last_suggestion(out, closest_in_set(frame_name, available));
#endif
			}
		}

		AggregatedSheetUsage& usage = aggregated_usage[sheet_stem];
		if (usage.first_field.empty())
		{
			usage.first_field = sheet_field;
		}
		usage.check_unused_frames = usage.check_unused_frames && check_unused_frames;
		usage.referenced_frames.insert(referenced_frames.begin(), referenced_frames.end());
	}

	void emit_unused_sprite_frame_warnings(
		std::vector<PackDiagnostic>& out, const PackAssetInventory& inventory,
		const std::map<std::string, AggregatedSheetUsage>& aggregated_usage)
	{
		for (const auto& [sheet_stem, usage] : aggregated_usage)
		{
			if (!usage.check_unused_frames)
			{
				continue;
			}
			const auto found = inventory.sprite_frames.find(sheet_stem);
			if (found == inventory.sprite_frames.end())
			{
				continue;
			}
			const std::string sheet_file = "art/" + sheet_stem + ".json";
			for (const std::string& frame_name : found->second)
			{
				if (!usage.referenced_frames.contains(frame_name))
				{
					add_diag_parts(
						out, PackDiagnosticSeverity::warning, sheet_file, frame_name,
						usage.first_field,
						{"Unused sprite frame '", frame_name, "' in '", sheet_file, "'."});
				}
			}
		}
	}

	void validate_predicate_threshold_bounds(std::vector<PackDiagnostic>& out,
											 const std::string& pack_id, const char* file,
											 const std::string& entity_id,
											 const std::string& field_prefix,
											 const ProgressionPredicate& pred)
	{
		const bool is_boolean_snapshot =
			pred.metric == PredicateMetric::all_badges_earned ||
			pred.metric == PredicateMetric::champion_defeated ||
			pred.metric == PredicateMetric::all_puzzles_solved ||
			(pred.metric == PredicateMetric::defeat_npc && !pred.npc_id.empty()) ||
			(pred.metric == PredicateMetric::defeat_club && !pred.club_id.empty());
		if (is_boolean_snapshot && pred.min_value > 1)
		{
			add_pack_err(out, pack_id, file, entity_id, field_prefix + ".min_value",
						 {"'", entity_id, "' ", field_prefix, " metric '", to_string(pred.metric),
						  "' evaluates to 0 or 1 and cannot require min_value (", pred.min_value,
						  ") > 1."});
		}
		else if (pred.metric == PredicateMetric::collection_percent && pred.min_value > 100)
		{
			add_pack_err(out, pack_id, file, entity_id, field_prefix + ".min_value",
						 {"'", entity_id, "' ", field_prefix,
						  " metric 'collection_percent' cannot require min_value (", pred.min_value,
						  ") > 100."});
		}
	}

	void
	validate_puzzle_side_slot_caps(std::vector<PackDiagnostic>& out, const std::string& pack_id,
								   const char* file, const std::string& entity_id,
								   const char* side_name, const PuzzleSideSetup& side,
								   int max_creature_slots, int max_support_slots,
								   const std::map<std::string, const rules::CardDef*>& card_map)
	{
		if (max_creature_slots < 1 || max_support_slots < 1)
		{
			return;
		}
		int creature_slots = 0;
		int support_slots = 0;
		std::set<std::string_view> seen_creature_tokens;
		std::set<std::string_view> seen_support_tokens;
		for (const PuzzlePermanentSetup& perm : side.battlefield)
		{
			const auto it = card_map.find(perm.card_id);
			if (it == card_map.end())
			{
				continue;
			}
			const rules::CardDef& def = *it->second;
			if (def.type == rules::CardType::creature)
			{
				if (!perm.is_token || seen_creature_tokens.insert(def.id).second)
				{
					++creature_slots;
				}
			}
			else if ((def.type == rules::CardType::artifact ||
					  def.type == rules::CardType::enchantment) &&
					 !(def.type == rules::CardType::artifact && def.is_equipment) &&
					 perm.attached_to_index < 0)
			{
				if (!perm.is_token || seen_support_tokens.insert(def.id).second)
				{
					++support_slots;
				}
			}
		}
		if (creature_slots > max_creature_slots)
		{
			add_pack_err(out, pack_id, file, entity_id, std::string(side_name) + ".battlefield",
						 {"'", entity_id, "' ", side_name, ".battlefield uses ", creature_slots,
						  " creature slots (max_creature_slots is ", max_creature_slots, ")."});
		}
		if (support_slots > max_support_slots)
		{
			add_pack_err(out, pack_id, file, entity_id, std::string(side_name) + ".battlefield",
						 {"'", entity_id, "' ", side_name, ".battlefield uses ", support_slots,
						  " non-equipment unattached support slots (max_support_slots is ",
						  max_support_slots, ")."});
		}
	}

	void validate_predicate_refs(std::vector<PackDiagnostic>& out, const std::string& pack_id,
								 const char* file, const std::string& entity_id,
								 const std::string& field_prefix, const ProgressionPredicate& pred,
								 const std::set<std::string>& club_ids,
								 const std::set<std::string>& npc_ids,
								 const std::set<std::string>& puzzle_ids)
	{
		if (pred.min_value < 1)
		{
			add_pack_err(out, pack_id, file, entity_id, field_prefix + ".min_value",
						 {"'", entity_id, "' ", field_prefix, ".min_value must be >= 1."});
		}
		if (!pred.club_id.empty() && !club_ids.contains(pred.club_id))
		{
			add_pack_err(out, pack_id, file, entity_id, field_prefix + ".club_id",
						 {"'", entity_id, "' references unknown club_id '", pred.club_id, "'."});
#if !defined(__EMSCRIPTEN__)
			set_last_suggestion(out, closest_in_set(pred.club_id, club_ids));
#endif
		}
		if (!pred.npc_id.empty() && !npc_ids.contains(pred.npc_id))
		{
			add_pack_err(out, pack_id, file, entity_id, field_prefix + ".npc_id",
						 {"'", entity_id, "' references unknown npc_id '", pred.npc_id, "'."});
#if !defined(__EMSCRIPTEN__)
			set_last_suggestion(out, closest_in_set(pred.npc_id, npc_ids));
#endif
		}
		if (!pred.puzzle_id.empty() && !puzzle_ids.contains(pred.puzzle_id))
		{
			add_pack_err(
				out, pack_id, file, entity_id, field_prefix + ".puzzle_id",
				{"'", entity_id, "' references unknown puzzle_id '", pred.puzzle_id, "'."});
#if !defined(__EMSCRIPTEN__)
			set_last_suggestion(out, closest_in_set(pred.puzzle_id, puzzle_ids));
#endif
		}
		if (pred.metric == PredicateMetric::win_with_color && !pred.color.has_value())
		{
			add_pack_err(
				out, pack_id, file, entity_id, field_prefix + ".color",
				{"'", entity_id, "' ", field_prefix, " metric 'win_with_color' requires 'color'."});
		}
		if (pred.metric == PredicateMetric::win_with_subtype && pred.subtype.empty())
		{
			add_pack_err(out, pack_id, file, entity_id, field_prefix + ".subtype",
						 {"'", entity_id, "' ", field_prefix,
						  " metric 'win_with_subtype' requires non-empty 'subtype'."});
		}
	}

	std::optional<RoomReachabilityGrid> validate_room_layout(std::vector<PackDiagnostic>& out,
															 const std::string& pack_id,
															 const ClubDef& club)
	{
		if (!club.room.has_value())
		{
			return std::nullopt;
		}
		const RoomLayoutDef& room = *club.room;
		const std::pair<const char*, std::string_view> room_hex_fields[] = {
			{"room.theme_hex", room.theme_hex},
			{"room.carpet_hex", room.carpet_hex},
			{"room.felt_hex", room.felt_hex},
		};
		for (const auto& [field, hex] : room_hex_fields)
		{
			if (!hex.empty() && !is_valid_hex_string(hex))
			{
				add_pack_err(out, pack_id, "clubs.json", club.id, field,
							 {"club '", club.id, "' ", field, " value '", hex,
							  "' must be RRGGBB or RRGGBBAA without '#'."});
			}
		}
		validate_asset_slug(out, pack_id, "clubs.json", club.id, "room.floor_tile_key",
							room.floor_tile_key);
		validate_asset_slug(out, pack_id, "clubs.json", club.id, "room.table_tile_key",
							room.table_tile_key);

		std::set<std::pair<int, int>> slot_positions;
		for (std::size_t si = 0; si < room.npc_slots.size(); ++si)
		{
			const RoomNpcSlotDef& slot = room.npc_slots[si];
			const std::string field = "room.npc_slots[" + std::to_string(si) + "]";
			if (slot.x < 0 || slot.x >= room_grid_width || slot.y < 0 || slot.y >= room_grid_height)
			{
				add_pack_err(out, pack_id, "clubs.json", club.id, field,
							 {"club '", club.id, "' ", field, " (", slot.x, ",", slot.y,
							  ") is out of 9x8 bounds."});
			}
			if (!slot_positions.emplace(slot.x, slot.y).second)
			{
				add_pack_err(out, pack_id, "clubs.json", club.id, field,
							 {"club '", club.id, "' ", field, " duplicates coordinate (", slot.x,
							  ",", slot.y, ")."});
			}
		}

		if (room.grid.empty())
		{
			return std::nullopt;
		}
		if (static_cast<int>(room.grid.size()) != room_grid_height)
		{
			add_pack_err(out, pack_id, "clubs.json", club.id, "room.grid",
						 {"club '", club.id, "' room.grid must have ", room_grid_height,
						  " rows (got ", room.grid.size(), ")."});
			return std::nullopt;
		}
		for (int y = 0; y < room_grid_height; ++y)
		{
			if (static_cast<int>(room.grid[static_cast<std::size_t>(y)].size()) != room_grid_width)
			{
				add_pack_err(out, pack_id, "clubs.json", club.id, "room.grid",
							 {"club '", club.id, "' room.grid row ", y, " must have ",
							  room_grid_width, " columns."});
				return std::nullopt;
			}
		}

		const auto tile_at = [&room](int x, int y) noexcept -> char
		{ return room.grid[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)]; };
		const auto is_open_walkable = [](char ch) noexcept -> bool
		{ return ch == '.' || ch == 'C' || ch == 'D' || ch == 'S'; };
		const auto is_npc_slot_tile = [](char ch) noexcept -> bool
		{ return ch == '.' || ch == 'C' || ch == 'S' || ch == 'N'; };

		std::pair<int, int> door_start{-1, -1};
		std::array<std::array<bool, room_grid_width>, room_grid_height> blocked_for_bfs{};
		for (int y = 0; y < room_grid_height; ++y)
		{
			for (int x = 0; x < room_grid_width; ++x)
			{
				const char ch = tile_at(x, y);
				if (ch != '.' && ch != 'C' && ch != '#' && ch != 'T' && ch != 'D' && ch != 'P' &&
					ch != 'S' && ch != 'N')
				{
					add_pack_err(out, pack_id, "clubs.json", club.id, "room.grid",
								 {"club '", club.id, "' room.grid contains invalid tile '",
								  std::string(1, ch), "' at (", x, ",", y, ")."});
				}
				if (ch == 'D' && door_start.first < 0)
				{
					door_start = {x, y};
				}
				if (ch == 'N')
				{
					blocked_for_bfs[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] =
						true;
				}
			}
		}

		if (door_start.first < 0)
		{
			add_pack_err(
				out, pack_id, "clubs.json", club.id, "room.grid",
				{"club '", club.id, "' room.grid must contain at least one door 'D' tile."});
			return std::nullopt;
		}

		for (const RoomNpcSlotDef& slot : room.npc_slots)
		{
			if (slot.x >= 0 && slot.x < room_grid_width && slot.y >= 0 &&
				slot.y < room_grid_height && tile_at(slot.x, slot.y) != 'D')
			{
				blocked_for_bfs[static_cast<std::size_t>(slot.y)]
							   [static_cast<std::size_t>(slot.x)] = true;
			}
		}
		for (const ClubProp& prop : club.props)
		{
			if (prop.solid && prop.x >= 0 && prop.x < room_grid_width && prop.y >= 0 &&
				prop.y < room_grid_height && tile_at(prop.x, prop.y) != 'D')
			{
				blocked_for_bfs[static_cast<std::size_t>(prop.y)]
							   [static_cast<std::size_t>(prop.x)] = true;
			}
		}

		RoomReachabilityGrid visited{};
		std::queue<std::pair<int, int>> q;
		visited[static_cast<std::size_t>(door_start.second)]
			   [static_cast<std::size_t>(door_start.first)] = true;
		q.push(door_start);
		while (!q.empty())
		{
			const auto [cx, cy] = q.front();
			q.pop();
			for (const auto [dx, dy] : k_room_dirs)
			{
				const int nx = cx + dx;
				const int ny = cy + dy;
				if (nx < 0 || nx >= room_grid_width || ny < 0 || ny >= room_grid_height)
				{
					continue;
				}
				if (visited[static_cast<std::size_t>(ny)][static_cast<std::size_t>(nx)])
				{
					continue;
				}
				if (!is_open_walkable(tile_at(nx, ny)) ||
					blocked_for_bfs[static_cast<std::size_t>(ny)][static_cast<std::size_t>(nx)])
				{
					continue;
				}
				visited[static_cast<std::size_t>(ny)][static_cast<std::size_t>(nx)] = true;
				q.push({nx, ny});
			}
		}

		for (int y = 0; y < room_grid_height; ++y)
		{
			for (int x = 0; x < room_grid_width; ++x)
			{
				const char ch = tile_at(x, y);
				if ((ch == 'D' || ch == 'P' || ch == 'N' || ch == 'S') &&
					!is_room_reachable_or_adjacent(visited, x, y))
				{
					add_pack_err(out, pack_id, "clubs.json", club.id, "room.grid",
								 {"club '", club.id, "' room.grid tile '", std::string(1, ch),
								  "' at (", x, ",", y, ") is unreachable from door 'D'."});
				}
			}
		}

		for (std::size_t si = 0; si < room.npc_slots.size(); ++si)
		{
			const RoomNpcSlotDef& slot = room.npc_slots[si];
			if (slot.x < 0 || slot.x >= room_grid_width || slot.y < 0 || slot.y >= room_grid_height)
			{
				continue;
			}
			const char ch = tile_at(slot.x, slot.y);
			if (ch == 'D')
			{
				add_pack_err(out, pack_id, "clubs.json", club.id,
							 "room.npc_slots[" + std::to_string(si) + "]",
							 {"club '", club.id, "' room.npc_slots[", si, "] at (", slot.x, ",",
							  slot.y, ") cannot occupy door tile 'D'."});
			}
			else if (!is_npc_slot_tile(ch) ||
					 !is_room_reachable_or_adjacent(visited, slot.x, slot.y))
			{
				add_pack_err(out, pack_id, "clubs.json", club.id,
							 "room.npc_slots[" + std::to_string(si) + "]",
							 {"club '", club.id, "' room.npc_slots[", si, "] at (", slot.x, ",",
							  slot.y, ") is blocked or unreachable from door 'D'."});
			}
		}

		for (std::size_t pi = 0; pi < club.props.size(); ++pi)
		{
			const ClubProp& prop = club.props[pi];
			if (!prop.solid || prop.x < 0 || prop.x >= room_grid_width || prop.y < 0 ||
				prop.y >= room_grid_height || tile_at(prop.x, prop.y) == 'D')
			{
				continue;
			}
			if (!is_room_reachable_or_adjacent(visited, prop.x, prop.y))
			{
				add_pack_err(out, pack_id, "clubs.json", club.id,
							 "props[" + std::to_string(pi) + "]",
							 {"club '", club.id, "' solid prop '", prop.id, "' at (", prop.x, ",",
							  prop.y, ") is unreachable from door 'D'."});
			}
		}

		return visited;
	}

	void collect_pack_diagnostics(const PackData& pack, const PackAssetInventory* inventory,
								  bool emit_warnings, std::vector<PackDiagnostic>& out)
	{
		if (pack.schema_version != 1)
		{
			add_pack_err(
				out, pack.id, "pack.json", pack.id, "schema_version",
				{"has unsupported schema_version ", pack.schema_version, " (expected 1)."});
		}
		if (pack.id.empty())
		{
			add_diag(out, PackDiagnosticSeverity::error, "pack.json", "", "id",
					 "Pack 'id' must not be empty.");
		}
		else if (!is_valid_slug(pack.id))
		{
			add_diag_parts(out, PackDiagnosticSeverity::error, "pack.json", pack.id, "id",
						   {"Pack 'id' value '", pack.id,
							"' must be a valid ASCII slug ([a-z0-9_-]+, 1..", max_slug_length,
							" chars; '.', '..', '/', '\\', ':' forbidden)."});
		}
		if (pack.display_name.empty())
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "display_name",
						 {"'display_name' must not be empty."});
		}
		if (pack.currency_name.empty())
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "currency_name",
						 {"'currency_name' must not be empty."});
		}
		if (pack.min_deck_size < 1)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "min_deck_size",
						 {"'min_deck_size' must be >= 1."});
		}
		else if (pack.min_deck_size > max_total_deck_cards_cap)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "min_deck_size",
						 {"'min_deck_size' (", pack.min_deck_size,
						  ") must be <= ", max_total_deck_cards_cap, "."});
		}
		if (pack.max_copies_per_card < 1)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "max_copies_per_card",
						 {"'max_copies_per_card' must be >= 1."});
		}
		if (pack.max_creature_slots < 1)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "max_creature_slots",
						 {"'max_creature_slots' must be >= 1."});
		}
		if (pack.max_support_slots < 1)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "max_support_slots",
						 {"'max_support_slots' must be >= 1."});
		}
		if (pack.duplicate_refund.common < 0 || pack.duplicate_refund.uncommon < 0 ||
			pack.duplicate_refund.rare < 0)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "duplicate_refund",
						 {"'duplicate_refund' values must be >= 0."});
		}
		if (pack.singles_pricing.common < 1 || pack.singles_pricing.uncommon < 1 ||
			pack.singles_pricing.rare < 1)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "singles_pricing",
						 {"'singles_pricing' values must be >= 1."});
		}
		{
			const std::array<std::tuple<const char*, int, int>, 3> refund_vs_singles = {{
				{"common", pack.duplicate_refund.common, pack.singles_pricing.common},
				{"uncommon", pack.duplicate_refund.uncommon, pack.singles_pricing.uncommon},
				{"rare", pack.duplicate_refund.rare, pack.singles_pricing.rare},
			}};
			for (const auto& [rarity_name, refund_val, single_val] : refund_vs_singles)
			{
				if (refund_val >= 0 && single_val >= 1 && refund_val >= single_val)
				{
					add_pack_err(out, pack.id, "pack.json", pack.id,
								 std::string("duplicate_refund.") + rarity_name,
								 {"'duplicate_refund.", rarity_name, "' (", refund_val,
								  ") must be < singles_pricing.", rarity_name, " (", single_val,
								  ")."});
				}
			}
		}
		if (pack.crafting_shards.refund_common < 0 || pack.crafting_shards.refund_uncommon < 0 ||
			pack.crafting_shards.refund_rare < 0 || pack.crafting_shards.cost_common < 0 ||
			pack.crafting_shards.cost_uncommon < 0 || pack.crafting_shards.cost_rare < 0)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "crafting_shards",
						 {"'crafting_shards' values must be >= 0."});
		}
		{
			const std::array<std::tuple<const char*, int, int>, 3> shard_pairs = {{
				{"common", pack.crafting_shards.cost_common, pack.crafting_shards.refund_common},
				{"uncommon", pack.crafting_shards.cost_uncommon,
				 pack.crafting_shards.refund_uncommon},
				{"rare", pack.crafting_shards.cost_rare, pack.crafting_shards.refund_rare},
			}};
			for (const auto& [rarity_name, cost_val, refund_val] : shard_pairs)
			{
				if (cost_val > 0 && cost_val <= refund_val)
				{
					add_pack_err(out, pack.id, "pack.json", pack.id,
								 std::string("crafting_shards.cost_") + rarity_name,
								 {"'crafting_shards.cost_", rarity_name, "' (", cost_val,
								  ") must be > refund_", rarity_name, " (", refund_val, ")."});
				}
			}
		}
		if (pack.shop_deals.deal_count < 0 || pack.shop_deals.deal_count > 8)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "shop_deals.deal_count",
						 {"'shop_deals.deal_count' must be in [0, 8]."});
		}
		if (pack.shop_deals.discount_percent < 0 || pack.shop_deals.discount_percent > 90)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "shop_deals.discount_percent",
						 {"'shop_deals.discount_percent' must be in [0, 90]."});
		}
		if (pack.shop_deals.refresh_interval_duels < 1)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "shop_deals.refresh_interval_duels",
						 {"'shop_deals.refresh_interval_duels' must be >= 1."});
		}
		if (pack.shop_deals.reroll_cost < 0)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "shop_deals.reroll_cost",
						 {"'shop_deals.reroll_cost' must be >= 0."});
		}
		else if (pack.shop_deals.deal_count > 0 && pack.shop_deals.reroll_cost == 0)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "shop_deals.reroll_cost",
						 {"'shop_deals.reroll_cost' must be >= 1 when shop_deals.deal_count > 0."});
		}
		if (pack.foil_pricing.common < 0 || pack.foil_pricing.uncommon < 0 ||
			pack.foil_pricing.rare < 0)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "foil_pricing",
						 {"'foil_pricing' values must be >= 0."});
		}
		if (pack.limited_entry_fees.keeper_draft_fee < 0 ||
			pack.limited_entry_fees.keeper_sealed_fee < 0)
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "limited_entry_fees",
						 {"'limited_entry_fees' values must be >= 0."});
		}
		else
		{
			const BoosterDef std_draft =
				make_standard_limited_pool_shape(draft_pack_count, draft_pack_size);
			const std::int64_t draft_ev = booster_max_total_coin_ev(pack, std_draft);
			if (draft_ev > 0 &&
				static_cast<std::int64_t>(pack.limited_entry_fees.keeper_draft_fee) <= draft_ev)
			{
				add_pack_warn(
					out, pack.id, "pack.json", pack.id, "limited_entry_fees.keeper_draft_fee",
					{"'limited_entry_fees.keeper_draft_fee' (",
					 pack.limited_entry_fees.keeper_draft_fee,
					 ") should exceed standard Keeper Draft full-playset liquidation EV (",
					 draft_ev, ")."});
			}
			constexpr int sealed_subpack_count = 3;
			const BoosterDef std_sealed = make_standard_limited_pool_shape(
				sealed_subpack_count, sealed_pool_size / sealed_subpack_count);
			const std::int64_t sealed_ev = booster_max_total_coin_ev(pack, std_sealed);
			if (sealed_ev > 0 &&
				static_cast<std::int64_t>(pack.limited_entry_fees.keeper_sealed_fee) <= sealed_ev)
			{
				add_pack_warn(
					out, pack.id, "pack.json", pack.id, "limited_entry_fees.keeper_sealed_fee",
					{"'limited_entry_fees.keeper_sealed_fee' (",
					 pack.limited_entry_fees.keeper_sealed_fee,
					 ") should exceed standard Keeper Sealed full-playset liquidation EV (",
					 sealed_ev, ")."});
			}
		}

		// Asset stems in pack.json must be safe ASCII slugs when specified.
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "icon", pack.icon);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.club_bgm",
							pack.audio.club_bgm);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.duel_bgm",
							pack.audio.duel_bgm);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.boss_bgm",
							pack.audio.boss_bgm);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.cup_bgm",
							pack.audio.cup_bgm);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.puzzle_bgm",
							pack.audio.puzzle_bgm);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.victory_bgm",
							pack.audio.victory_bgm);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.spire_bgm",
							pack.audio.spire_bgm);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.card_art",
							pack.art_sheets.card_art);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.portraits",
							pack.art_sheets.portraits);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.badges",
							pack.art_sheets.badges);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.overworld",
							pack.art_sheets.overworld);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.card_back",
							pack.art_sheets.card_back);
		validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.card_frames",
							pack.art_sheets.card_frames);

		if (pack.palette.name.empty())
		{
			add_pack_err(out, pack.id, "palette.json", pack.id, "name",
						 {"palette 'name' must not be empty."});
		}
		if (pack.palette.max_colors < 2 || pack.palette.max_colors > 256)
		{
			add_pack_err(out, pack.id, "palette.json", pack.id, "max_colors",
						 {"palette 'max_colors' must be in [2, 256]."});
		}
		const std::pair<const char*, std::string_view> palette_colors[] = {
			{"bg_hex", pack.palette.bg_hex},		 {"panel_hex", pack.palette.panel_hex},
			{"border_hex", pack.palette.border_hex}, {"accent_hex", pack.palette.accent_hex},
			{"text_hex", pack.palette.text_hex},
		};
		for (const auto& [field, value] : palette_colors)
		{
			if (!is_valid_hex_string(value))
			{
				add_pack_err(out, pack.id, "palette.json", pack.id, field,
							 {"palette '", field, "' value '", value,
							  "' must be RRGGBB or RRGGBBAA without '#'."});
			}
		}

		std::set<std::string> mood_ids;
		for (std::size_t mi = 0; mi < pack.palette.moods.size(); ++mi)
		{
			const MoodThemeDef& mood = pack.palette.moods[mi];
			const std::string field = "moods[" + std::to_string(mi) + "]";
			if (mood.id.empty() || !is_valid_slug(mood.id))
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".id",
							 {"palette ", field, ".id '", mood.id,
							  "' must be a non-empty ASCII slug."});
			}
			else if (!mood_ids.insert(mood.id).second)
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".id",
							 {"palette has duplicate mood id '", mood.id, "'."});
			}
			if (mood.name.empty())
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".name",
							 {"palette mood '", mood.id, "' must have a non-empty name."});
			}
			if (!std::isfinite(mood.strength) || mood.strength < 0.0f || mood.strength > 1.0f)
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".strength",
							 {"palette mood '", mood.id, "' strength must be in [0, 1]."});
			}
			if (mood.quantize_levels != 0 &&
				(mood.quantize_levels < 2 || mood.quantize_levels > 64))
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".quantize_levels",
							 {"palette mood '", mood.id,
							  "' quantize_levels must be 0 (disabled) or in [2, 64]."});
			}
			if (!std::isfinite(mood.dither_strength) || mood.dither_strength < 0.0f ||
				mood.dither_strength > 1.0f)
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".dither_strength",
							 {"palette mood '", mood.id, "' dither_strength must be in [0, 1]."});
			}
			if (!std::isfinite(mood.contrast) || mood.contrast < 0.1f || mood.contrast > 4.0f)
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".contrast",
							 {"palette mood '", mood.id, "' contrast must be in [0.1, 4.0]."});
			}
			if (!std::isfinite(mood.saturation) || mood.saturation < 0.0f || mood.saturation > 4.0f)
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".saturation",
							 {"palette mood '", mood.id, "' saturation must be in [0.0, 4.0]."});
			}
			if (!std::isfinite(mood.accent_preserve) || mood.accent_preserve < 0.0f ||
				mood.accent_preserve > 1.0f)
			{
				add_pack_err(out, pack.id, "palette.json", mood.id, field + ".accent_preserve",
							 {"palette mood '", mood.id, "' accent_preserve must be in [0, 1]."});
			}
			const std::pair<const char*, std::string_view> ramp_hexes[] = {
				{"shadow_hex", mood.shadow_hex},
				{"mid_dark_hex", mood.mid_dark_hex},
				{"mid_light_hex", mood.mid_light_hex},
				{"highlight_hex", mood.highlight_hex},
			};
			int ramp_set_count = 0;
			for (const auto& [hex_field, hex_val] : ramp_hexes)
			{
				if (!hex_val.empty())
				{
					++ramp_set_count;
					if (!is_valid_hex_string(hex_val))
					{
						add_pack_err(out, pack.id, "palette.json", mood.id, field + "." + hex_field,
									 {"palette mood '", mood.id, "' ", hex_field, " value '",
									  hex_val, "' must be RRGGBB or RRGGBBAA without '#'."});
					}
				}
			}
			if (emit_warnings && ramp_set_count > 0 && ramp_set_count < 4)
			{
				add_pack_warn(out, pack.id, "palette.json", mood.id, field,
							  {"palette mood '", mood.id, "' specifies only ", ramp_set_count,
							   " of 4 ramp hex colors (expected all 4 or none)."});
			}
		}

		// With no authored palette.moods the runtime falls back to the built-in mood presets.
		std::set<std::string> effective_mood_ids = mood_ids;
		if (effective_mood_ids.empty())
		{
			for (const char* builtin_mood : {"neutral", "dusk_warm", "crimson_tension",
											 "astral_spire", "pocket_green", "midnight_noir"})
			{
				effective_mood_ids.insert(builtin_mood);
			}
		}

		std::map<std::string, const rules::CardDef*> card_map;
		for (const rules::CardDef& card : pack.cards)
		{
			if (card.id.empty())
			{
				add_pack_err(out, pack.id, "cards.json", "", "id",
							 {"contains a card with empty id."});
			}
			else if (!is_valid_slug(card.id))
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "id",
							 {"card id '", card.id,
							  "' must be a valid ASCII slug ([a-z0-9_-]+, 1..", max_slug_length,
							  " chars)."});
			}
			if (card.name.empty())
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "name",
							 {"card '", card.id, "' has empty name."});
			}
			if (!card.id.empty() && !card_map.emplace(card.id, &card).second)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "id",
							 {"has duplicate card id '", card.id, "'."});
			}
			validate_asset_slug(out, pack.id, "cards.json", card.id, "art", card.art);
			validate_mana_cost(out, pack.id, card.id, "cost", card.cost);
			if (card.single_price < -1)
			{
				add_pack_err(
					out, pack.id, "cards.json", card.id, "single_price",
					{"card '", card.id,
					 "' 'single_price' must be >= 0 when specified (or -1 for rarity default)."});
			}
			else if (!card.is_token && !is_basic_land(card) && card.single_price > 0)
			{
				const int refund_val = duplicate_refund_unit(pack, card.rarity);
				if (refund_val >= card.single_price)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "single_price",
								 {"card '", card.id, "' 'single_price' (", card.single_price,
								  ") must be > duplicate_refund (", refund_val, ")."});
				}
			}
			if (card.is_token && !is_token_allowed_type(card))
			{
				add_pack_err(
					out, pack.id, "cards.json", card.id, "is_token",
					{"token card '", card.id,
					 "' must have type 'creature', 'artifact', or non-aura 'enchantment'."});
			}
			if (card.type == rules::CardType::land)
			{
				if (card.produces_colors.empty())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "produces_colors",
								 {"land card '", card.id,
								  "' must define 'produces' or non-empty 'produces_colors'."});
				}
				if (!card.cost.empty())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "cost",
								 {"land card '", card.id, "' cannot specify a mana cost."});
				}
				if (card.has_x_cost)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "has_x_cost",
								 {"land card '", card.id, "' cannot set 'has_x_cost=true'."});
				}
				if (card.additional_cost.kind != rules::AdditionalCostKind::none)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "additional_cost",
								 {"land card '", card.id, "' cannot specify 'additional_cost'."});
				}
			}
			else if (!card.produces_colors.empty())
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "produces_colors",
							 {"non-land card '", card.id,
							  "' cannot define 'produces' or 'produces_colors'."});
			}
			if (card.is_equipment && card.type != rules::CardType::artifact)
			{
				add_pack_err(
					out, pack.id, "cards.json", card.id, "is_equipment",
					{"card '", card.id, "' sets 'is_equipment=true' but type is not 'artifact'."});
			}
			if (card.is_aura && card.type != rules::CardType::enchantment)
			{
				add_pack_err(
					out, pack.id, "cards.json", card.id, "is_aura",
					{"card '", card.id, "' sets 'is_aura=true' but type is not 'enchantment'."});
			}
			validate_mana_cost(out, pack.id, card.id, "equip_cost", card.equip_cost);
			if (!card.equip_cost.empty() && !card.is_equipment)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "equip_cost",
							 {"card '", card.id,
							  "' cannot specify 'equip_cost' unless 'is_equipment=true'."});
			}
			if (card.grants_ward_cost < 0)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "grants_ward_cost",
							 {"card '", card.id, "' 'grants_ward_cost' must be >= 0."});
			}
			if ((card.grants_power != 0 || card.grants_toughness != 0 ||
				 !card.grants_keywords.empty() || card.grants_ward_cost > 0 ||
				 !card.grants_protection_colors.empty()) &&
				!card.is_equipment && !card.is_aura)
			{
				add_pack_err(
					out, pack.id, "cards.json", card.id, "grants",
					{"card '", card.id,
					 "' cannot specify 'grants_power', 'grants_toughness', 'grants_keywords', "
					 "'grants_ward_cost', or 'grants_protection_colors' unless 'is_equipment=true' "
					 "or 'is_aura=true'."});
			}
			if (!card.protection_colors.empty() &&
				(card.type == rules::CardType::instant || card.type == rules::CardType::sorcery))
			{
				add_pack_err(
					out, pack.id, "cards.json", card.id, "protection_colors",
					{"non-permanent card '", card.id, "' cannot specify 'protection_colors'."});
			}
			if (!card.replacements.empty() &&
				(card.type == rules::CardType::instant || card.type == rules::CardType::sorcery))
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "replacements",
							 {"non-permanent card '", card.id, "' cannot specify 'replacements'."});
			}
			for (std::size_t ri = 0; ri < card.replacements.size(); ++ri)
			{
				const rules::ReplacementDef& rep = card.replacements[ri];
				const std::string rep_field = "replacements[" + std::to_string(ri) + "]";
				if (rep.kind == rules::ReplacementKind::none)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, rep_field + ".kind",
								 {"card '", card.id, "' ", rep_field, ".kind must not be 'none'."});
				}
				else if ((rep.kind == rules::ReplacementKind::enters_with_plus_counters ||
						  rep.kind == rules::ReplacementKind::prevent_next_damage) &&
						 rep.amount < 1)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, rep_field + ".amount",
								 {"card '", card.id, "' ", rep_field, " '",
								  rules::to_string(rep.kind), "' requires amount >= 1."});
				}
				else if (rep.amount < 0)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, rep_field + ".amount",
								 {"card '", card.id, "' ", rep_field, ".amount must be >= 0."});
				}
			}
			if (card.cycling_cost.has_value())
			{
				validate_mana_cost(out, pack.id, card.id, "cycling_cost", *card.cycling_cost);
			}
			if (card.flashback_cost.has_value())
			{
				validate_mana_cost(out, pack.id, card.id, "flashback_cost", *card.flashback_cost);
				if (card.type != rules::CardType::instant && card.type != rules::CardType::sorcery)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "flashback_cost",
								 {"card '", card.id,
								  "' cannot specify 'flashback_cost' unless type is 'instant' or "
								  "'sorcery'."});
				}
			}
			if (card.additional_cost.kind != rules::AdditionalCostKind::none &&
				card.additional_cost.count < 1)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "additional_cost.count",
							 {"card '", card.id, "' 'additional_cost.count' must be >= 1."});
			}
			if (card.ward_cost < 0)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "ward_cost",
							 {"card '", card.id, "' 'ward_cost' must be >= 0."});
			}
			else if (card.ward_cost > 0 && (card.type == rules::CardType::instant ||
											card.type == rules::CardType::sorcery))
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "ward_cost",
							 {"non-permanent card '", card.id, "' cannot specify 'ward_cost'."});
			}
			if (card.type == rules::CardType::creature)
			{
				if (card.power < 0 || card.toughness < 1)
				{
					add_pack_err(
						out, pack.id, "cards.json", card.id, "power",
						{"creature card '", card.id, "' must have power >= 0 and toughness >= 1."});
				}
			}
		}

		std::set<std::string> referenced_tokens;
		for (const rules::CardDef& card : pack.cards)
		{
			const bool is_spell =
				card.type == rules::CardType::instant || card.type == rules::CardType::sorcery;
			if (!is_spell)
			{
				if (card.has_x_cost && card.type != rules::CardType::land)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "has_x_cost",
								 {"card '", card.id,
								  "' 'has_x_cost' is only valid on instant or sorcery cards."});
				}
				if (!card.effects.empty())
				{
					add_pack_err(
						out, pack.id, "cards.json", card.id, "effects",
						{"card '", card.id,
						 "' top-level 'effects' is only valid on instant or sorcery cards."});
				}
				if (!card.modal_options.empty())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "modal_options",
								 {"card '", card.id,
								  "' 'modal_options' is only valid on instant or sorcery cards."});
				}
			}
			const EffectSourceContext spell_ctx{card.has_x_cost, false, std::nullopt, true, false,
												card.type,		 false, "cards.json"};
			validate_effect_list(out, referenced_tokens, pack.id, card.id, "'effects'",
								 card.effects, spell_ctx, card_map);

			if (!card.modal_options.empty())
			{
				if (card.modal_options.size() < 2 || card.modal_options.size() > 4)
				{
					add_pack_err(
						out, pack.id, "cards.json", card.id, "modal_options",
						{"card '", card.id, "' 'modal_options' must contain 0 or 2..4 entries."});
				}
				if (!card.effects.empty())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "modal_options",
								 {"card '", card.id,
								  "' cannot specify 'modal_options' together with top-level "
								  "'effect' or 'effects'."});
				}
				for (std::size_t mi = 0; mi < card.modal_options.size(); ++mi)
				{
					const rules::ModalOption& opt = card.modal_options[mi];
					const std::string opt_field = "modal_options[" + std::to_string(mi) + "]";
					if (opt.label.empty())
					{
						add_pack_err(
							out, pack.id, "cards.json", card.id, opt_field + ".label",
							{"card '", card.id, "' ", opt_field, " requires non-empty 'label'."});
					}
					if (opt.effects.empty())
					{
						add_pack_err(
							out, pack.id, "cards.json", card.id, opt_field,
							{"card '", card.id, "' ", opt_field, " must define an effect."});
					}
					validate_effect_list(out, referenced_tokens, pack.id, card.id, opt_field,
										 opt.effects, spell_ctx, card_map);
				}
			}

			if (!card.saga_chapters.empty())
			{
				if (card.type != rules::CardType::enchantment || card.is_aura)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "saga_chapters",
								 {"card '", card.id,
								  "' 'saga_chapters' is only allowed on non-aura enchantments."});
				}
				for (std::size_t ci = 0; ci < card.saga_chapters.size(); ++ci)
				{
					const rules::SagaChapterDef& ch = card.saga_chapters[ci];
					const std::string ch_field = "saga_chapters[" + std::to_string(ci) + "]";
					const int expected_chapter = static_cast<int>(ci) + 1;
					if (ch.chapter != expected_chapter)
					{
						add_pack_err(out, pack.id, "cards.json", card.id, ch_field + ".chapter",
									 {"card '", card.id, "' ", ch_field,
									  " must have contiguous chapter ", expected_chapter, " (got ",
									  ch.chapter, ")."});
					}
					if (ch.label.empty())
					{
						add_pack_err(
							out, pack.id, "cards.json", card.id, ch_field + ".label",
							{"card '", card.id, "' ", ch_field, " requires non-empty 'label'."});
					}
					if (ch.effects.empty())
					{
						add_pack_err(
							out, pack.id, "cards.json", card.id, ch_field,
							{"card '", card.id, "' ", ch_field, " must define an effect."});
					}
					const EffectSourceContext saga_ctx{false,	  false, std::nullopt, false, false,
													   card.type, false, "cards.json"};
					validate_effect_list(out, referenced_tokens, pack.id, card.id, ch_field,
										 ch.effects, saga_ctx, card_map);
				}
			}

			if (!card.activated_abilities.empty() &&
				(card.type == rules::CardType::land || card.type == rules::CardType::instant ||
				 card.type == rules::CardType::sorcery))
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "activated_abilities",
							 {rules::to_string(card.type), " card '", card.id,
							  "' cannot define 'activated_abilities'."});
			}
			if (card.activated_abilities.size() > k_max_activated_abilities)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "activated_abilities",
							 {"card '", card.id, "' defines ", card.activated_abilities.size(),
							  " activated abilities (max ", k_max_activated_abilities, ")."});
			}
			for (std::size_t ai = 0; ai < card.activated_abilities.size(); ++ai)
			{
				const rules::ActivatedAbilityDef& ab = card.activated_abilities[ai];
				const std::string ab_field = "activated_abilities[" + std::to_string(ai) + "]";
				if (ab.label.empty())
				{
					add_pack_err(
						out, pack.id, "cards.json", card.id, ab_field + ".label",
						{"card '", card.id, "' ", ab_field, " requires non-empty 'label'."});
				}
				if (ab.mana_cost.generic < 0)
				{
					add_pack_err(
						out, pack.id, "cards.json", card.id, ab_field + ".mana_cost",
						{"card '", card.id, "' ", ab_field, " generic mana_cost must be >= 0."});
				}
				for (const int col : ab.mana_cost.colored)
				{
					if (col < 0)
					{
						add_pack_err(out, pack.id, "cards.json", card.id, ab_field + ".mana_cost",
									 {"card '", card.id, "' ", ab_field,
									  " colored mana_cost must be >= 0."});
						break;
					}
				}
				if (ab.charge_cost < 0)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, ab_field + ".charge_cost",
								 {"card '", card.id, "' ", ab_field, ".charge_cost must be >= 0."});
				}
				if (ab.effects.empty())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, ab_field,
								 {"card '", card.id, "' ", ab_field, " must define an effect."});
				}
				const EffectSourceContext ab_ctx{false, false,	   std::nullopt,	  false,
												 false, card.type, ab.sacrifice_self, "cards.json"};
				validate_effect_list(out, referenced_tokens, pack.id, card.id, ab_field, ab.effects,
									 ab_ctx, card_map);
			}

			if (!card.static_buffs.empty())
			{
				if (!is_permanent_ability_host(card))
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "static_buffs",
								 {"card '", card.id,
								  "' 'static_buffs' is only valid on creatures or "
								  "non-aura/non-equipment supports."});
				}
				for (std::size_t bi = 0; bi < card.static_buffs.size(); ++bi)
				{
					const rules::StaticBuffDef& buff = card.static_buffs[bi];
					if (buff.power_delta == 0 && buff.toughness_delta == 0 &&
						buff.keywords.empty() && buff.ward_delta == 0 &&
						buff.protection_colors.empty())
					{
						add_pack_err(out, pack.id, "cards.json", card.id,
									 "static_buffs[" + std::to_string(bi) + "]",
									 {"card '", card.id, "' static_buffs[", bi,
									  "] must modify power, toughness, keywords, ward_delta, or "
									  "protection_colors."});
					}
				}
			}

			if (!card.cost_modifiers.empty())
			{
				if (!is_permanent_ability_host(card))
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "cost_modifiers",
								 {"card '", card.id,
								  "' 'cost_modifiers' is only valid on creatures or "
								  "non-aura/non-equipment supports."});
				}
				for (std::size_t mi = 0; mi < card.cost_modifiers.size(); ++mi)
				{
					const rules::CostModifierDef& mod = card.cost_modifiers[mi];
					const std::string mod_field = "cost_modifiers[" + std::to_string(mi) + "]";
					if (mod.generic_delta == 0)
					{
						add_pack_err(out, pack.id, "cards.json", card.id,
									 mod_field + ".generic_delta",
									 {"card '", card.id, "' ", mod_field,
									  ".generic_delta must be non-zero."});
					}
					if (!mod.scale_per_matching_permanent &&
						(mod.scale_card_type.has_value() || !mod.scale_subtype.empty()))
					{
						add_pack_err(out, pack.id, "cards.json", card.id, mod_field,
									 {"card '", card.id, "' ", mod_field,
									  " cannot set scale filters unless "
									  "scale_per_matching_permanent=true."});
					}
				}
			}

			if (!card.static_rules.empty())
			{
				if (!is_permanent_ability_host(card))
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "static_rules",
								 {"card '", card.id,
								  "' 'static_rules' is only valid on creatures or "
								  "non-aura/non-equipment supports."});
				}
				for (std::size_t ri = 0; ri < card.static_rules.size(); ++ri)
				{
					const rules::StaticRuleDef& sr = card.static_rules[ri];
					if (sr.enters_tapped_scope == rules::PermanentScope::none &&
						!sr.prevent_opponent_lifegain)
					{
						add_pack_err(
							out, pack.id, "cards.json", card.id,
							"static_rules[" + std::to_string(ri) + "]",
							{"card '", card.id, "' static_rules[", ri,
							 "] must specify enters_tapped_scope or prevent_opponent_lifegain."});
					}
				}
			}

			for (std::size_t ti = 0; ti < card.triggers.size(); ++ti)
			{
				const rules::TriggerDef& trigger = card.triggers[ti];
				const std::string trig_field = "triggers[" + std::to_string(ti) + "]";
				if (trigger.event == rules::TriggerEvent::when_cast_self &&
					card.type == rules::CardType::land)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, trig_field + ".event",
								 {"land card '", card.id, "' ", trig_field,
								  " cannot use 'when_cast_self'."});
				}
				else if ((card.type == rules::CardType::instant ||
						  card.type == rules::CardType::sorcery) &&
						 trigger.event != rules::TriggerEvent::when_cast_self)
				{
					add_pack_err(
						out, pack.id, "cards.json", card.id, trig_field + ".event",
						{"spell card '", card.id, "' ", trig_field,
						 " cannot use permanent trigger '", rules::to_string(trigger.event),
						 "' (only 'when_cast_self' is reachable on instant/sorcery cards)."});
				}
				else if (card.type != rules::CardType::creature &&
						 is_creature_only_trigger_event(trigger.event))
				{
					add_pack_err(
						out, pack.id, "cards.json", card.id, trig_field + ".event",
						{"non-creature card '", card.id, "' ", trig_field,
						 " cannot use creature-only trigger '", rules::to_string(trigger.event),
						 "'",
						 (trigger.event == rules::TriggerEvent::when_dies
							  ? " (use 'when_leaves_battlefield' for non-creature permanents)."
							  : ".")});
				}
				if (trigger.effects.empty())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, trig_field,
								 {"card '", card.id, "' ", trig_field, " must define an effect."});
				}
				const EffectSourceContext trig_ctx{false, true,		 trigger.event, false,
												   false, card.type, false,			"cards.json"};
				validate_effect_list(out, referenced_tokens, pack.id, card.id, trig_field,
									 trigger.effects, trig_ctx, card_map);
			}

			// M13 v5 card mechanics validation.
			if (card.escape_cost.has_value())
			{
				validate_mana_cost(out, pack.id, card.id, "escape_cost", *card.escape_cost);
				if (card.type == rules::CardType::land)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "escape_cost",
								 {"land card '", card.id, "' cannot specify 'escape_cost'."});
				}
				if (card.escape_exile_count < 0)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "escape_exile_count",
								 {"card '", card.id, "' 'escape_exile_count' must be >= 0."});
				}
			}
			else if (card.escape_exile_count != 0)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "escape_exile_count",
							 {"card '", card.id,
							  "' cannot set 'escape_exile_count' without 'escape_cost'."});
			}
			if (card.has_delve && card.type == rules::CardType::land)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "has_delve",
							 {"land card '", card.id, "' cannot set 'has_delve=true'."});
			}
			if (card.has_convoke && card.type == rules::CardType::land)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "has_convoke",
							 {"land card '", card.id, "' cannot set 'has_convoke=true'."});
			}
			if (card.kicker_cost.has_value())
			{
				validate_mana_cost(out, pack.id, card.id, "kicker_cost", *card.kicker_cost);
				if (card.type == rules::CardType::land)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "kicker_cost",
								 {"land card '", card.id, "' cannot specify 'kicker_cost'."});
				}
				if (card.kicked_plus_counters < 0)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "kicked_plus_counters",
								 {"card '", card.id, "' 'kicked_plus_counters' must be >= 0."});
				}
				if (!card.kicked_effects.empty())
				{
					const EffectSourceContext kick_ctx{card.has_x_cost, false, std::nullopt,
													   is_spell,		false, card.type,
													   false,			"cards.json"};
					validate_effect_list(out, referenced_tokens, pack.id, card.id, "kicked_effects",
										 card.kicked_effects, kick_ctx, card_map);
				}
			}
			else if (!card.kicked_effects.empty() || card.kicked_plus_counters != 0)
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "kicker_cost",
							 {"card '", card.id,
							  "' cannot set 'kicked_effects' or 'kicked_plus_counters' without "
							  "'kicker_cost'."});
			}
			if (card.type == rules::CardType::ally)
			{
				if (card.starting_loyalty <= 0)
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "starting_loyalty",
								 {"ally card '", card.id, "' must have starting_loyalty >= 1."});
				}
				if (card.loyalty_abilities.empty())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "loyalty_abilities",
								 {"ally card '", card.id,
								  "' must define at least one loyalty ability."});
				}
				validate_loyalty_abilities(out, referenced_tokens, pack.id, card.id, "", card.type,
										   card.loyalty_abilities, card_map);
			}
			else if (card.starting_loyalty != 0 || !card.loyalty_abilities.empty())
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "starting_loyalty",
							 {"non-ally card '", card.id,
							  "' cannot define 'starting_loyalty' or 'loyalty_abilities'."});
			}
			if (card.multi_face_kind != rules::MultiFaceKind::none)
			{
				if (!card.back_face.has_value())
				{
					add_pack_err(out, pack.id, "cards.json", card.id, "back_face",
								 {"multi-face card '", card.id, "' must define 'back_face'."});
				}
				else
				{
					const rules::CardFaceDef& back = *card.back_face;
					const bool back_is_spell = back.type == rules::CardType::instant ||
											   back.type == rules::CardType::sorcery;
					const bool back_is_permanent_host =
						back.type == rules::CardType::creature ||
						back.type == rules::CardType::artifact ||
						back.type == rules::CardType::enchantment;
					if (back.name.empty())
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.name",
									 {"multi-face card '", card.id,
									  "' back_face must have a non-empty name."});
					}
					validate_asset_slug(out, pack.id, "cards.json", card.id, "back_face.art",
										back.art);
					validate_mana_cost(out, pack.id, card.id, "back_face.cost", back.cost);
					if (card.multi_face_kind == rules::MultiFaceKind::adventure &&
						back.type != rules::CardType::instant &&
						back.type != rules::CardType::sorcery)
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.type",
									 {"adventure card '", card.id,
									  "' back_face must be 'instant' or 'sorcery'."});
					}
					if (card.multi_face_kind == rules::MultiFaceKind::transform_dfc &&
						back_is_spell)
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.type",
									 {"transform_dfc card '", card.id,
									  "' back_face must be a permanent, not 'instant' or "
									  "'sorcery'."});
					}
					if (back.type == rules::CardType::land && back.produces_colors.empty())
					{
						add_pack_err(out, pack.id, "cards.json", card.id,
									 "back_face.produces_colors",
									 {"multi-face card '", card.id,
									  "' land back_face must define produces_colors."});
					}
					if (back.type == rules::CardType::creature &&
						(back.power < 0 || back.toughness < 1))
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.power",
									 {"multi-face card '", card.id,
									  "' creature back_face must have power >= 0 and "
									  "toughness >= 1."});
					}
					if (back.ward_cost < 0)
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.ward_cost",
									 {"multi-face card '", card.id,
									  "' back_face 'ward_cost' must be >= 0."});
					}
					else if (back.ward_cost > 0 && back_is_spell)
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.ward_cost",
									 {"multi-face card '", card.id,
									  "' non-permanent back_face cannot specify 'ward_cost'."});
					}
					if (back_is_spell && back.effects.empty() && back.triggers.empty())
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.effects",
									 {"multi-face card '", card.id,
									  "' spell back_face must define effects."});
					}
					if (!back_is_spell && !back.effects.empty())
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.effects",
									 {"multi-face card '", card.id,
									  "' back_face 'effects' is only valid on instant or sorcery "
									  "faces."});
					}
					if (!back.effects.empty())
					{
						const EffectSourceContext back_ctx{
							false, false, std::nullopt, back_is_spell, false, back.type, false,
							"cards.json"};
						validate_effect_list(out, referenced_tokens, pack.id, card.id,
											 "back_face.effects", back.effects, back_ctx, card_map);
					}
					if (!back.activated_abilities.empty() &&
						(back.type == rules::CardType::land || back_is_spell))
					{
						add_pack_err(out, pack.id, "cards.json", card.id,
									 "back_face.activated_abilities",
									 {rules::to_string(back.type), " back_face of card '", card.id,
									  "' cannot define 'activated_abilities'."});
					}
					if (back.activated_abilities.size() > k_max_activated_abilities)
					{
						add_pack_err(out, pack.id, "cards.json", card.id,
									 "back_face.activated_abilities",
									 {"card '", card.id, "' back_face defines ",
									  back.activated_abilities.size(),
									  " activated abilities (max ", k_max_activated_abilities,
									  ")."});
					}
					for (std::size_t ai = 0; ai < back.activated_abilities.size(); ++ai)
					{
						const rules::ActivatedAbilityDef& ab = back.activated_abilities[ai];
						const std::string ab_field =
							"back_face.activated_abilities[" + std::to_string(ai) + "]";
						if (ab.label.empty())
						{
							add_pack_err(out, pack.id, "cards.json", card.id, ab_field + ".label",
										 {"card '", card.id, "' ", ab_field,
										  " requires non-empty 'label'."});
						}
						validate_mana_cost(out, pack.id, card.id, ab_field + ".mana_cost",
										   ab.mana_cost);
						if (ab.charge_cost < 0)
						{
							add_pack_err(out, pack.id, "cards.json", card.id,
										 ab_field + ".charge_cost",
										 {"card '", card.id, "' ", ab_field,
										  ".charge_cost must be >= 0."});
						}
						if (ab.effects.empty())
						{
							add_pack_err(out, pack.id, "cards.json", card.id, ab_field,
										 {"card '", card.id, "' ", ab_field,
										  " must define an effect."});
						}
						const EffectSourceContext ab_ctx{false,	 false, std::nullopt,
														 false,	 false, back.type,
														 ab.sacrifice_self, "cards.json"};
						validate_effect_list(out, referenced_tokens, pack.id, card.id, ab_field,
											 ab.effects, ab_ctx, card_map);
					}
					if (!back.static_buffs.empty() && !back_is_permanent_host)
					{
						add_pack_err(out, pack.id, "cards.json", card.id, "back_face.static_buffs",
									 {"card '", card.id,
									  "' back_face 'static_buffs' is only valid on creature, "
									  "artifact, or enchantment faces."});
					}
					for (std::size_t bi = 0; bi < back.static_buffs.size(); ++bi)
					{
						const rules::StaticBuffDef& buff = back.static_buffs[bi];
						if (buff.power_delta == 0 && buff.toughness_delta == 0 &&
							buff.keywords.empty() && buff.ward_delta == 0 &&
							buff.protection_colors.empty())
						{
							add_pack_err(out, pack.id, "cards.json", card.id,
										 "back_face.static_buffs[" + std::to_string(bi) + "]",
										 {"card '", card.id, "' back_face.static_buffs[", bi,
										  "] must modify power, toughness, keywords, "
										  "ward_delta, or protection_colors."});
						}
					}
					for (std::size_t ti = 0; ti < back.triggers.size(); ++ti)
					{
						const rules::TriggerDef& trigger = back.triggers[ti];
						const std::string trig_field =
							"back_face.triggers[" + std::to_string(ti) + "]";
						if (back.type == rules::CardType::land &&
							trigger.event == rules::TriggerEvent::when_cast_self)
						{
							add_pack_err(out, pack.id, "cards.json", card.id,
										 trig_field + ".event",
										 {"land back_face of card '", card.id, "' ", trig_field,
										  " cannot use 'when_cast_self'."});
						}
						else if (back_is_spell &&
								 trigger.event != rules::TriggerEvent::when_cast_self)
						{
							add_pack_err(out, pack.id, "cards.json", card.id,
										 trig_field + ".event",
										 {"spell back_face of card '", card.id, "' ", trig_field,
										  " cannot use permanent trigger '",
										  rules::to_string(trigger.event),
										  "' (only 'when_cast_self' is reachable on "
										  "instant/sorcery faces)."});
						}
						else if (back.type != rules::CardType::creature &&
								 is_creature_only_trigger_event(trigger.event))
						{
							add_pack_err(out, pack.id, "cards.json", card.id,
										 trig_field + ".event",
										 {"non-creature back_face of card '", card.id, "' ",
										  trig_field, " cannot use creature-only trigger '",
										  rules::to_string(trigger.event), "'."});
						}
						if (trigger.effects.empty())
						{
							add_pack_err(out, pack.id, "cards.json", card.id, trig_field,
										 {"card '", card.id, "' ", trig_field,
										  " must define an effect."});
						}
						const EffectSourceContext trig_ctx{false, true,	 trigger.event,
														   false, false, back.type,
														   false, "cards.json"};
						validate_effect_list(out, referenced_tokens, pack.id, card.id, trig_field,
											 trigger.effects, trig_ctx, card_map);
					}
					if (back.type == rules::CardType::ally)
					{
						if (back.starting_loyalty <= 0)
						{
							add_pack_err(out, pack.id, "cards.json", card.id,
										 "back_face.starting_loyalty",
										 {"ally back_face of card '", card.id,
										  "' must have starting_loyalty >= 1."});
						}
						if (back.loyalty_abilities.empty())
						{
							add_pack_err(out, pack.id, "cards.json", card.id,
										 "back_face.loyalty_abilities",
										 {"ally back_face of card '", card.id,
										  "' must define at least one loyalty ability."});
						}
						validate_loyalty_abilities(out, referenced_tokens, pack.id, card.id,
												   "back_face.", back.type,
												   back.loyalty_abilities, card_map);
					}
					else if (back.starting_loyalty != 0 || !back.loyalty_abilities.empty())
					{
						add_pack_err(out, pack.id, "cards.json", card.id,
									 "back_face.starting_loyalty",
									 {"non-ally back_face of card '", card.id,
									  "' cannot define 'starting_loyalty' or "
									  "'loyalty_abilities'."});
					}
				}
			}
			else if (card.back_face.has_value())
			{
				add_pack_err(out, pack.id, "cards.json", card.id, "back_face",
							 {"card '", card.id,
							  "' cannot define 'back_face' when multi_face_kind is 'none'."});
			}
		}

		std::set<std::string> deck_ids;
		for (const DeckDef& deck : pack.decks)
		{
			if (deck.id.empty())
			{
				add_pack_err(out, pack.id, "decks.json", "", "id",
							 {"contains a deck with empty id."});
			}
			if (deck.name.empty())
			{
				add_pack_err(out, pack.id, "decks.json", deck.id, "name",
							 {"deck '", deck.id, "' has empty name."});
			}
			if (!deck.id.empty() && !deck_ids.insert(deck.id).second)
			{
				add_pack_err(out, pack.id, "decks.json", deck.id, "id",
							 {"has duplicate deck id '", deck.id, "'."});
			}

			std::map<std::string, std::int64_t> counts;
			std::int64_t total_cards = 0;
			for (const DeckEntry& entry : deck.entries)
			{
				if (entry.count < 1)
				{
					add_pack_err(
						out, pack.id, "decks.json", deck.id, "entries",
						{"deck '", deck.id, "' card '", entry.card_id, "' count must be >= 1."});
					continue;
				}
				const auto found = card_map.find(entry.card_id);
				if (found == card_map.end())
				{
					add_pack_err(
						out, pack.id, "decks.json", deck.id, "entries",
						{"deck '", deck.id, "' references unknown card '", entry.card_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_card_map(entry.card_id, card_map,
																 CardMatchFilter::non_token));
#endif
					continue;
				}
				if (found->second->is_token)
				{
					add_pack_err(
						out, pack.id, "decks.json", deck.id, "entries",
						{"deck '", deck.id, "' cannot contain token card '", entry.card_id, "'."});
				}
				const bool basic_land = is_basic_land(*found->second);
				const std::int64_t new_count = (counts[entry.card_id] += entry.count);
				if (!basic_land && new_count > pack.max_copies_per_card)
				{
					add_pack_err(out, pack.id, "decks.json", deck.id, "entries",
								 {"deck '", deck.id, "' has ", new_count, " copies of '",
								  entry.card_id, "' (max ", pack.max_copies_per_card, ")."});
				}
				total_cards += entry.count;
			}
			if (total_cards < pack.min_deck_size)
			{
				add_pack_err(out, pack.id, "decks.json", deck.id, "entries",
							 {"deck '", deck.id, "' has ", total_cards, " cards (minimum ",
							  pack.min_deck_size, ")."});
			}
			const int max_cards = max_total_deck_cards(pack);
			if (total_cards > max_cards)
			{
				add_pack_err(out, pack.id, "decks.json", deck.id, "entries",
							 {"deck '", deck.id, "' has ", total_cards, " cards (maximum ",
							  max_cards, ")."});
			}
		}

		std::set<std::string> referenced_decks;
		if (pack.starter_deck_ids.empty())
		{
			add_pack_err(out, pack.id, "pack.json", pack.id, "starter_decks",
						 {"'starter_decks' must not be empty."});
		}
		for (const std::string& starter_id : pack.starter_deck_ids)
		{
			referenced_decks.insert(starter_id);
			if (!deck_ids.contains(starter_id))
			{
				add_pack_err(out, pack.id, "pack.json", pack.id, "starter_decks",
							 {"starter_decks references unknown deck '", starter_id, "'."});
#if !defined(__EMSCRIPTEN__)
				set_last_suggestion(out, closest_in_set(starter_id, deck_ids));
#endif
			}
		}

		std::set<std::string> booster_ids;
		for (const BoosterDef& booster : pack.boosters)
		{
			if (booster.id.empty())
			{
				add_pack_err(out, pack.id, "boosters.json", "", "id",
							 {"contains a booster with empty id."});
			}
			if (booster.name.empty())
			{
				add_pack_err(out, pack.id, "boosters.json", booster.id, "name",
							 {"booster '", booster.id, "' has empty name."});
			}
			if (booster.price < 1)
			{
				add_pack_err(out, pack.id, "boosters.json", booster.id, "price",
							 {"booster '", booster.id, "' price must be >= 1."});
			}
			if (booster.required_badges < 0)
			{
				add_pack_err(out, pack.id, "boosters.json", booster.id, "required_badges",
							 {"booster '", booster.id, "' required_badges must be >= 0."});
			}
			if (booster.slots.empty())
			{
				add_pack_err(out, pack.id, "boosters.json", booster.id, "slots",
							 {"booster '", booster.id, "' must define at least one slot."});
			}
			if (!booster.id.empty() && !booster_ids.insert(booster.id).second)
			{
				add_pack_err(out, pack.id, "boosters.json", booster.id, "id",
							 {"has duplicate booster id '", booster.id, "'."});
			}

			if (booster.slots.size() > k_max_booster_slots)
			{
				add_pack_err(out, pack.id, "boosters.json", booster.id, "slots",
							 {"booster '", booster.id, "' defines ", booster.slots.size(),
							  " slots (max ", k_max_booster_slots, ")."});
			}
			std::int64_t total_slot_cards = 0;
			for (std::size_t i = 0; i < booster.slots.size(); ++i)
			{
				const BoosterSlot& slot = booster.slots[i];
				if (slot.count < 1)
				{
					add_pack_err(out, pack.id, "boosters.json", booster.id,
								 "slots[" + std::to_string(i) + "].count",
								 {"booster '", booster.id, "' slot ", i, " count must be >= 1."});
				}
				else
				{
					if (slot.count > k_max_booster_slot_count)
					{
						add_pack_err(out, pack.id, "boosters.json", booster.id,
									 "slots[" + std::to_string(i) + "].count",
									 {"booster '", booster.id, "' slot ", i, " count (", slot.count,
									  ") exceeds max (", k_max_booster_slot_count, ")."});
					}
					total_slot_cards =
						saturating_add_i64(total_slot_cards, static_cast<std::int64_t>(slot.count));
				}
				int match_count = 0;
				for (const rules::CardDef& card : pack.cards)
				{
					if (card_matches_booster_slot(card, slot))
					{
						++match_count;
					}
				}
				if (match_count < 1)
				{
					add_pack_err(out, pack.id, "boosters.json", booster.id,
								 "slots[" + std::to_string(i) + "]",
								 {"booster '", booster.id, "' slot ", i, " rarity '",
								  rules::to_string(slot.rarity), "' matches no eligible cards."});
				}
			}
			if (total_slot_cards > static_cast<std::int64_t>(k_max_booster_total_cards))
			{
				add_pack_err(out, pack.id, "boosters.json", booster.id, "slots",
							 {"booster '", booster.id, "' total card count (", total_slot_cards,
							  ") exceeds max (", k_max_booster_total_cards, ")."});
			}
			if (booster.price >= 1 && !booster.slots.empty())
			{
				const std::int64_t max_dup_refund = booster_max_duplicate_refund(pack, booster);
				const std::int64_t max_total_ev = booster_max_total_coin_ev(pack, booster);
				const std::int64_t single_price = static_cast<std::int64_t>(booster.price);
				const std::int64_t bulk_total = static_cast<std::int64_t>(
					booster_bulk_price(booster, bulk_booster_discount_count));
				const std::int64_t bulk_refund = saturating_mul_i64(
					max_dup_refund, static_cast<std::int64_t>(bulk_booster_discount_count));
				const std::int64_t bulk_total_ev = saturating_mul_i64(
					max_total_ev, static_cast<std::int64_t>(bulk_booster_discount_count));
				if (max_dup_refund >= single_price)
				{
					add_pack_err(out, pack.id, "boosters.json", booster.id, "price",
								 {"booster '", booster.id, "' price (", single_price,
								  ") must be > max duplicate refund (", max_dup_refund, ")."});
				}
				else if (bulk_refund >= bulk_total)
				{
					add_pack_err(out, pack.id, "boosters.json", booster.id, "price",
								 {"booster '", booster.id, "' ", bulk_booster_discount_count,
								  "x bulk price (", bulk_total, ") must be > ",
								  bulk_booster_discount_count, "x max duplicate refund (",
								  bulk_refund, ")."});
				}
				else if (max_total_ev >= single_price)
				{
					add_pack_warn(out, pack.id, "boosters.json", booster.id, "price",
								  {"booster '", booster.id, "' price (", single_price,
								   ") should be > full-playset Coin + shard liquidation EV (",
								   max_total_ev, ")."});
				}
				else if (bulk_total_ev >= bulk_total)
				{
					add_pack_warn(out, pack.id, "boosters.json", booster.id, "price",
								  {"booster '", booster.id, "' ", bulk_booster_discount_count,
								   "x bulk price (", bulk_total, ") should be > ",
								   bulk_booster_discount_count,
								   "x full-playset Coin + shard liquidation EV (", bulk_total_ev,
								   ")."});
				}
			}
		}

		std::set<std::string> club_ids;
		std::set<std::string> npc_ids;
		for (const ClubDef& club : pack.clubs)
		{
			if (club.id.empty())
			{
				add_pack_err(out, pack.id, "clubs.json", "", "id",
							 {"contains a club with empty id."});
			}
			if (club.name.empty())
			{
				add_pack_err(out, pack.id, "clubs.json", club.id, "name",
							 {"club '", club.id, "' has empty name."});
			}
			if (club.badge_name.empty())
			{
				add_pack_err(out, pack.id, "clubs.json", club.id, "badge_name",
							 {"club '", club.id, "' has empty badge_name."});
			}
			if (club.required_badges < 0)
			{
				add_pack_err(out, pack.id, "clubs.json", club.id, "required_badges",
							 {"club '", club.id, "' required_badges must be >= 0."});
			}
			if (!club.id.empty() && !club_ids.insert(club.id).second)
			{
				add_pack_err(out, pack.id, "clubs.json", club.id, "id",
							 {"has duplicate club id '", club.id, "'."});
			}
			validate_asset_slug(out, pack.id, "clubs.json", club.id, "badge_art", club.badge_art);
			validate_asset_slug(out, pack.id, "clubs.json", club.id, "room_bgm", club.room_bgm);
			validate_asset_slug(out, pack.id, "clubs.json", club.id, "duel_bgm", club.duel_bgm);
			if (!club.mood_id.empty())
			{
				validate_asset_slug(out, pack.id, "clubs.json", club.id, "mood_id", club.mood_id);
				if (is_valid_slug(club.mood_id) && !effective_mood_ids.contains(club.mood_id))
				{
					add_pack_err(out, pack.id, "clubs.json", club.id, "mood_id",
								 {"club '", club.id, "' references unknown mood_id '", club.mood_id,
								  "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(club.mood_id, effective_mood_ids));
#endif
				}
			}
			{
				std::string mod_conflict;
				if (modifiers_conflict(club.effective_modifiers(), &mod_conflict))
				{
					add_pack_err(out, pack.id, "clubs.json", club.id, "modifiers",
								 {"club '", club.id, "' modifiers conflict: ", mod_conflict});
				}
				mod_conflict.clear();
				if (modifiers_conflict(club.effective_master_modifiers(), &mod_conflict))
				{
					add_pack_err(
						out, pack.id, "clubs.json", club.id, "master_modifiers",
						{"club '", club.id, "' master_modifiers conflict: ", mod_conflict});
				}
			}
			const std::optional<RoomReachabilityGrid> room_visited =
				validate_room_layout(out, pack.id, club);
			{
				std::set<std::string> prop_ids;
				std::set<std::pair<int, int>> prop_coords;
				for (std::size_t pi = 0; pi < club.props.size(); ++pi)
				{
					const ClubProp& prop = club.props[pi];
					const std::string pfield = "props[" + std::to_string(pi) + "]";
					if (prop.id.empty() || !is_valid_slug(prop.id))
					{
						add_pack_err(out, pack.id, "clubs.json", club.id, pfield + ".id",
									 {"club '", club.id, "' ", pfield, ".id '", prop.id,
									  "' must be a non-empty ASCII slug."});
					}
					else if (!prop_ids.insert(prop.id).second)
					{
						add_pack_err(
							out, pack.id, "clubs.json", club.id, pfield + ".id",
							{"club '", club.id, "' has duplicate prop id '", prop.id, "'."});
					}
					validate_asset_slug(out, pack.id, "clubs.json", club.id, "props.sprite_key",
										prop.sprite_key);
					if (prop.x < 0 || prop.x >= room_grid_width || prop.y < 0 ||
						prop.y >= room_grid_height)
					{
						add_pack_err(out, pack.id, "clubs.json", club.id, pfield,
									 {"club '", club.id, "' ", pfield, " (", prop.x, ",", prop.y,
									  ") is out of 9x8 bounds."});
					}
					else
					{
						if (!prop_coords.emplace(prop.x, prop.y).second)
						{
							add_pack_err(out, pack.id, "clubs.json", club.id, pfield,
										 {"club '", club.id, "' ", pfield,
										  " duplicates coordinate (", prop.x, ",", prop.y, ")."});
						}
						if (club.room.has_value() &&
							static_cast<int>(club.room->grid.size()) == room_grid_height &&
							static_cast<int>(
								club.room->grid[static_cast<std::size_t>(prop.y)].size()) ==
								room_grid_width &&
							club.room->grid[static_cast<std::size_t>(prop.y)]
										   [static_cast<std::size_t>(prop.x)] == 'D')
						{
							add_pack_err(out, pack.id, "clubs.json", club.id, pfield,
										 {"club '", club.id, "' ", pfield,
										  " cannot block door tile 'D' at (", prop.x, ",", prop.y,
										  ")."});
						}
						if (club.room.has_value())
						{
							for (std::size_t si = 0; si < club.room->npc_slots.size(); ++si)
							{
								const RoomNpcSlotDef& slot = club.room->npc_slots[si];
								if (slot.x == prop.x && slot.y == prop.y)
								{
									add_pack_err(out, pack.id, "clubs.json", club.id, pfield,
												 {"club '", club.id, "' ", pfield,
												  " prop cannot overlap npc_slots[", si, "] at (",
												  prop.x, ",", prop.y, ")."});
								}
							}
						}
						for (const NpcDef& npc : club.npcs)
						{
							if (npc.secret_slot.has_value() && npc.secret_slot->x == prop.x &&
								npc.secret_slot->y == prop.y)
							{
								add_pack_err(out, pack.id, "clubs.json", club.id, pfield,
											 {"club '", club.id, "' ", pfield,
											  " prop cannot overlap secret_slot for NPC '", npc.id,
											  "' at (", prop.x, ",", prop.y, ")."});
							}
						}
					}
				}
			}

			std::set<std::pair<int, int>> secret_slot_coords;
			for (const NpcDef& npc : club.npcs)
			{
				if (npc.id.empty())
				{
					add_pack_err(out, pack.id, "clubs.json", club.id, "npcs",
								 {"club '", club.id, "' contains an NPC with empty id."});
				}
				if (npc.name.empty())
				{
					add_pack_err(out, pack.id, "clubs.json", npc.id, "name",
								 {"NPC '", npc.id, "' has empty name."});
				}
				if (npc.title.empty())
				{
					add_pack_err(out, pack.id, "clubs.json", npc.id, "title",
								 {"NPC '", npc.id, "' has empty title."});
				}
				if (npc.greeting.empty())
				{
					add_pack_err(out, pack.id, "clubs.json", npc.id, "greeting",
								 {"NPC '", npc.id, "' has empty greeting."});
				}
				if (npc.reward_currency < 0)
				{
					add_pack_err(out, pack.id, "clubs.json", npc.id, "reward_currency",
								 {"NPC '", npc.id, "' reward_currency must be >= 0."});
				}
				if (!npc.id.empty() && !npc_ids.insert(npc.id).second)
				{
					add_pack_err(out, pack.id, "clubs.json", npc.id, "id",
								 {"has duplicate NPC id '", npc.id, "'."});
				}
				validate_asset_slug(out, pack.id, "clubs.json", npc.id, "portrait", npc.portrait);
				validate_asset_slug(out, pack.id, "clubs.json", npc.id, "duel_bgm", npc.duel_bgm);
				for (std::size_t di = 0; di < npc.dialogue_variants.size(); ++di)
				{
					if (npc.dialogue_variants[di].line.empty())
					{
						add_pack_err(out, pack.id, "clubs.json", npc.id,
									 "dialogue_variants[" + std::to_string(di) + "].line",
									 {"NPC '", npc.id, "' dialogue_variants[", di,
									  "].line must not be empty."});
					}
				}
				referenced_decks.insert(npc.deck_id);
				if (!deck_ids.contains(npc.deck_id))
				{
					add_pack_err(
						out, pack.id, "clubs.json", npc.id, "deck_id",
						{"NPC '", npc.id, "' references unknown deck '", npc.deck_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(npc.deck_id, deck_ids));
#endif
				}
				if (!npc.reward_booster_id.empty() && !booster_ids.contains(npc.reward_booster_id))
				{
					add_pack_err(out, pack.id, "clubs.json", npc.id, "reward_booster_id",
								 {"NPC '", npc.id, "' references unknown reward_booster_id '",
								  npc.reward_booster_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(npc.reward_booster_id, booster_ids));
#endif
				}
				if (!npc.rematch_deck_id.empty())
				{
					referenced_decks.insert(npc.rematch_deck_id);
					if (!deck_ids.contains(npc.rematch_deck_id))
					{
						add_pack_err(out, pack.id, "clubs.json", npc.id, "rematch_deck_id",
									 {"NPC '", npc.id, "' references unknown rematch_deck_id '",
									  npc.rematch_deck_id, "'."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out, closest_in_set(npc.rematch_deck_id, deck_ids));
#endif
					}
				}
				if (!npc.master_deck_id.empty())
				{
					referenced_decks.insert(npc.master_deck_id);
					if (!deck_ids.contains(npc.master_deck_id))
					{
						add_pack_err(out, pack.id, "clubs.json", npc.id, "master_deck_id",
									 {"NPC '", npc.id, "' references unknown master_deck_id '",
									  npc.master_deck_id, "'."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out, closest_in_set(npc.master_deck_id, deck_ids));
#endif
					}
				}
				for (std::size_t ai = 0; ai < npc.ambient_lines.size(); ++ai)
				{
					if (npc.ambient_lines[ai].empty())
					{
						add_pack_err(
							out, pack.id, "clubs.json", npc.id,
							"ambient_lines[" + std::to_string(ai) + "]",
							{"NPC '", npc.id, "' ambient_lines[", ai, "] must not be empty."});
					}
				}
				if (npc.unlock_condition.has_value())
				{
					const NpcUnlockCondition& cond = *npc.unlock_condition;
					if (cond.min_badges < 0 || cond.min_tournaments_won < 0 ||
						cond.min_win_streak < 0 || cond.min_collection_pct < 0 ||
						cond.min_collection_pct > 100)
					{
						add_pack_err(out, pack.id, "clubs.json", npc.id, "unlock_condition",
									 {"NPC '", npc.id,
									  "' unlock_condition requires non-negative counts and "
									  "min_collection_pct in [0, 100]."});
					}
				}
				if (npc.secret_slot.has_value())
				{
					const RoomNpcSlotDef& slot = *npc.secret_slot;
					if (slot.x < 0 || slot.x >= room_grid_width || slot.y < 0 ||
						slot.y >= room_grid_height)
					{
						add_pack_err(out, pack.id, "clubs.json", npc.id, "secret_slot",
									 {"NPC '", npc.id, "' secret_slot (", slot.x, ",", slot.y,
									  ") is out of 9x8 bounds."});
					}
					else
					{
						if (!secret_slot_coords.emplace(slot.x, slot.y).second)
						{
							add_pack_err(out, pack.id, "clubs.json", npc.id, "secret_slot",
										 {"NPC '", npc.id, "' secret_slot (", slot.x, ",", slot.y,
										  ") duplicates another NPC secret_slot."});
						}
						if (club.room.has_value())
						{
							for (std::size_t si = 0; si < club.room->npc_slots.size(); ++si)
							{
								const RoomNpcSlotDef& npc_slot = club.room->npc_slots[si];
								if (npc_slot.x == slot.x && npc_slot.y == slot.y)
								{
									add_pack_err(out, pack.id, "clubs.json", npc.id, "secret_slot",
												 {"NPC '", npc.id, "' secret_slot (", slot.x, ",",
												  slot.y, ") overlaps room.npc_slots[", si, "]."});
								}
							}
							if (static_cast<int>(club.room->grid.size()) == room_grid_height &&
								static_cast<int>(
									club.room->grid[static_cast<std::size_t>(slot.y)].size()) ==
									room_grid_width)
							{
								const char ch = club.room->grid[static_cast<std::size_t>(slot.y)]
															   [static_cast<std::size_t>(slot.x)];
								if (ch == 'D')
								{
									add_pack_err(out, pack.id, "clubs.json", npc.id, "secret_slot",
												 {"NPC '", npc.id, "' secret_slot (", slot.x, ",",
												  slot.y, ") cannot occupy door tile 'D'."});
								}
								else if (ch == '#' || ch == 'T' || ch == 'P')
								{
									add_pack_err(out, pack.id, "clubs.json", npc.id, "secret_slot",
												 {"NPC '", npc.id, "' secret_slot (", slot.x, ",",
												  slot.y, ") lands on non-walkable tile '",
												  std::string(1, ch), "'."});
								}
								else if (room_visited.has_value() &&
										 !is_room_reachable_or_adjacent(*room_visited, slot.x,
																		slot.y))
								{
									add_pack_err(out, pack.id, "clubs.json", npc.id, "secret_slot",
												 {"NPC '", npc.id, "' secret_slot (", slot.x, ",",
												  slot.y, ") is unreachable from door 'D'."});
								}
							}
						}
					}
				}
				for (std::size_t side = 0; side < 2; ++side)
				{
					const rules::MatchSideOverrides& ov = npc.rule_overrides.sides[side];
					const std::string side_prefix =
						"rule_overrides.sides[" + std::to_string(side) + "]";
					if (ov.starting_life.has_value() && *ov.starting_life < 1)
					{
						add_pack_err(
							out, pack.id, "clubs.json", npc.id, side_prefix + ".starting_life",
							{"NPC '", npc.id, "' ", side_prefix, ".starting_life must be >= 1."});
					}
					if (ov.starting_hand_size.has_value() &&
						(*ov.starting_hand_size < 0 || *ov.starting_hand_size > 20))
					{
						add_pack_err(out, pack.id, "clubs.json", npc.id,
									 side_prefix + ".starting_hand_size",
									 {"NPC '", npc.id, "' ", side_prefix,
									  ".starting_hand_size must be in [0, 20]."});
					}
					for (std::size_t ei = 0; ei < ov.emblems.size(); ++ei)
					{
						const rules::EmblemDef& emb = ov.emblems[ei];
						const std::string emb_prefix =
							side_prefix + ".emblems[" + std::to_string(ei) + "]";
						validate_asset_slug(out, pack.id, "clubs.json", npc.id,
											"rule_overrides.emblem.id", emb.id);
						for (std::size_t bi = 0; bi < emb.static_buffs.size(); ++bi)
						{
							const rules::StaticBuffDef& b = emb.static_buffs[bi];
							if (b.power_delta == 0 && b.toughness_delta == 0 &&
								b.keywords.empty() && b.ward_delta == 0 &&
								b.protection_colors.empty())
							{
								add_pack_err(
									out, pack.id, "clubs.json", npc.id,
									emb_prefix + ".static_buffs[" + std::to_string(bi) + "]",
									{"NPC '", npc.id, "' ", emb_prefix, ".static_buffs[", bi,
									 "] must modify power, toughness, keywords, ward_delta, or "
									 "protection_colors."});
							}
						}
						for (std::size_t ti = 0; ti < emb.triggers.size(); ++ti)
						{
							const rules::TriggerDef& tr = emb.triggers[ti];
							const std::string tf =
								emb_prefix + ".triggers[" + std::to_string(ti) + "]";
							if (!rules::is_supported_emblem_trigger_event(tr.event))
							{
								add_pack_err(out, pack.id, "clubs.json", npc.id, tf + ".event",
											 {"NPC '", npc.id, "' ", tf,
											  " emblem trigger does not support event '",
											  rules::to_string(tr.event), "'."});
							}
							if (tr.effects.empty())
							{
								add_pack_err(
									out, pack.id, "clubs.json", npc.id, tf,
									{"NPC '", npc.id, "' ", tf, " must define an effect."});
							}
							for (std::size_t efi = 0; efi < tr.effects.size(); ++efi)
							{
								if (tr.effects[efi].target == rules::EffectTarget::self)
								{
									add_pack_err(out, pack.id, "clubs.json", npc.id,
												 tf + "[" + std::to_string(efi) + "].target",
												 {"NPC '", npc.id, "' ", tf,
												  " emblem trigger cannot target 'self'."});
								}
							}
							const EffectSourceContext emb_ctx{false, true,		  tr.event,
															  false, true,		  std::nullopt,
															  false, "clubs.json"};
							validate_effect_list(out, referenced_tokens, pack.id, npc.id, tf,
												 tr.effects, emb_ctx, card_map);
						}
					}
				}
			}
		}

		std::set<std::string> puzzle_ids;
		for (const PuzzleDef& puzzle : pack.puzzles)
		{
			for (const PuzzlePermanentSetup& perm : puzzle.player.battlefield)
			{
				referenced_tokens.insert(perm.card_id);
			}
			for (const PuzzlePermanentSetup& perm : puzzle.opponent.battlefield)
			{
				referenced_tokens.insert(perm.card_id);
			}
			for (const rules::MatchSideOverrides& side_ov : puzzle.overrides.sides)
			{
				for (const rules::EmblemDef& emb : side_ov.emblems)
				{
					for (const rules::TriggerDef& tr : emb.triggers)
					{
						for (const rules::SpellEffect& eff : tr.effects)
						{
							if (eff.kind == rules::EffectKind::create_tokens &&
								!eff.token_card_id.empty())
							{
								referenced_tokens.insert(eff.token_card_id);
							}
						}
					}
				}
			}
			try
			{
				validate_puzzle(puzzle, pack.cards);
			}
			catch (const std::exception& ex)
			{
				add_diag(out, PackDiagnosticSeverity::error, "puzzles.json", puzzle.id, "",
						 ex.what());
			}
			validate_puzzle_side_slot_caps(out, pack.id, "puzzles.json", puzzle.id, "player",
										   puzzle.player, pack.max_creature_slots,
										   pack.max_support_slots, card_map);
			validate_puzzle_side_slot_caps(out, pack.id, "puzzles.json", puzzle.id, "opponent",
										   puzzle.opponent, pack.max_creature_slots,
										   pack.max_support_slots, card_map);
			if (!puzzle.id.empty() && !puzzle_ids.insert(puzzle.id).second)
			{
				add_pack_err(out, pack.id, "puzzles.json", puzzle.id, "id",
							 {"has duplicate puzzle id '", puzzle.id, "'."});
			}
		}

		// Wave 2A catalogs: cosmetics, limited_cubes, pack_achievements,
		// pack_bounties, quests, rival_arcs.
		std::set<std::string> cosmetic_ids;
		for (const CosmeticDef& cosmetic : pack.cosmetics)
		{
			if (cosmetic.id.empty() || !is_valid_slug(cosmetic.id))
			{
				add_pack_err(out, pack.id, "pack.json", cosmetic.id, "cosmetics.id",
							 {"cosmetic id '", cosmetic.id, "' must be a non-empty ASCII slug."});
			}
			else if (!cosmetic_ids.insert(cosmetic.id).second)
			{
				add_pack_err(out, pack.id, "pack.json", cosmetic.id, "cosmetics.id",
							 {"has duplicate cosmetic id '", cosmetic.id, "'."});
			}
			if (cosmetic.name.empty())
			{
				add_pack_err(out, pack.id, "pack.json", cosmetic.id, "cosmetics.name",
							 {"cosmetic '", cosmetic.id, "' has empty name."});
			}
			if (cosmetic.price < 0 || cosmetic.required_badges < 0)
			{
				add_pack_err(
					out, pack.id, "pack.json", cosmetic.id, "cosmetics.price",
					{"cosmetic '", cosmetic.id, "' price and required_badges must be >= 0."});
			}
			validate_asset_slug(out, pack.id, "pack.json", cosmetic.id, "cosmetics.art_key",
								cosmetic.art_key);
			const std::pair<const char*, std::string_view> cos_hex[] = {
				{"cosmetics.primary_hex", cosmetic.primary_hex},
				{"cosmetics.secondary_hex", cosmetic.secondary_hex},
				{"cosmetics.accent_hex", cosmetic.accent_hex},
			};
			for (const auto& [field, hex] : cos_hex)
			{
				if (!hex.empty() && !is_valid_hex_string(hex))
				{
					add_pack_err(out, pack.id, "pack.json", cosmetic.id, field,
								 {"cosmetic '", cosmetic.id, "' ", field, " value '", hex,
								  "' must be RRGGBB or RRGGBBAA without '#'."});
				}
			}
			if (!cosmetic.target_card_id.empty())
			{
				if (cosmetic.kind != CosmeticKind::foil_upgrade)
				{
					add_pack_err(out, pack.id, "pack.json", cosmetic.id, "cosmetics.target_card_id",
								 {"cosmetic '", cosmetic.id,
								  "' cannot set target_card_id unless kind is 'foil_upgrade'."});
				}
				else
				{
					const auto found = card_map.find(cosmetic.target_card_id);
					if (found == card_map.end())
					{
						add_pack_err(
							out, pack.id, "pack.json", cosmetic.id, "cosmetics.target_card_id",
							{"cosmetic '", cosmetic.id, "' references unknown target_card_id '",
							 cosmetic.target_card_id, "'."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(
							out, closest_in_card_map(cosmetic.target_card_id, card_map,
													 CardMatchFilter::non_token_non_basic));
#endif
					}
					else if (found->second->is_token || is_basic_land(*found->second))
					{
						add_pack_err(
							out, pack.id, "pack.json", cosmetic.id, "cosmetics.target_card_id",
							{"cosmetic '", cosmetic.id, "' cannot target token or basic land '",
							 cosmetic.target_card_id, "'."});
					}
				}
			}
		}

		std::set<std::string> cube_ids;
		for (const LimitedCubeDef& cube : pack.limited_cubes)
		{
			if (cube.id.empty() || !is_valid_slug(cube.id))
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.id",
							 {"limited cube id '", cube.id, "' must be a non-empty ASCII slug."});
			}
			else if (!cube_ids.insert(cube.id).second)
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.id",
							 {"has duplicate limited cube id '", cube.id, "'."});
			}
			if (cube.name.empty())
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.name",
							 {"limited cube '", cube.id, "' has empty name."});
			}
			if (cube.pack_count < 1 || cube.pack_size < 1 || cube.sealed_pool_size < 1)
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes",
							 {"limited cube '", cube.id,
							  "' pack_count, pack_size, and sealed_pool_size must be >= 1."});
			}
			if (cube.pack_count > k_max_cube_pack_count)
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.pack_count",
							 {"limited cube '", cube.id, "' pack_count (", cube.pack_count,
							  ") exceeds max (", k_max_cube_pack_count, ")."});
			}
			if (cube.pack_size > k_max_cube_pack_size)
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.pack_size",
							 {"limited cube '", cube.id, "' pack_size (", cube.pack_size,
							  ") exceeds max (", k_max_cube_pack_size, ")."});
			}
			if (cube.pack_count >= 1 && cube.pack_size >= 1)
			{
				const std::int64_t draft_total_cards =
					saturating_mul_i64(static_cast<std::int64_t>(cube.pack_count),
									   static_cast<std::int64_t>(cube.pack_size));
				if (draft_total_cards > static_cast<std::int64_t>(k_max_cube_total_draft_cards))
				{
					add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes",
								 {"limited cube '", cube.id, "' total draft cards (",
								  draft_total_cards, ") exceeds max (",
								  k_max_cube_total_draft_cards, ")."});
				}
			}
			if (cube.sealed_pool_size > k_max_cube_sealed_pool_size)
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.sealed_pool_size",
							 {"limited cube '", cube.id, "' sealed_pool_size (",
							  cube.sealed_pool_size, ") exceeds max (", k_max_cube_sealed_pool_size,
							  ")."});
			}
			if (cube.card_ids.empty())
			{
				add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.card_ids",
							 {"limited cube '", cube.id, "' must contain at least one card_id."});
			}
			std::set<std::string> seen_cube_cards;
			for (const std::string& cid : cube.card_ids)
			{
				const auto found = card_map.find(cid);
				if (found == card_map.end())
				{
					add_pack_err(
						out, pack.id, "pack.json", cube.id, "limited_cubes.card_ids",
						{"limited cube '", cube.id, "' references unknown card '", cid, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(
						out, closest_in_card_map(cid, card_map, CardMatchFilter::non_token));
#endif
				}
				else if (found->second->is_token)
				{
					add_pack_err(
						out, pack.id, "pack.json", cube.id, "limited_cubes.card_ids",
						{"limited cube '", cube.id, "' cannot include token card '", cid, "'."});
				}
				if (cube.singleton && !seen_cube_cards.insert(cid).second)
				{
					add_pack_err(out, pack.id, "pack.json", cube.id, "limited_cubes.card_ids",
								 {"singleton limited cube '", cube.id,
								  "' contains duplicate card '", cid, "'."});
				}
			}
			if (pack.limited_entry_fees.keeper_draft_fee >= 0 &&
				pack.limited_entry_fees.keeper_sealed_fee >= 0 && cube.pack_count >= 1 &&
				cube.pack_size >= 1 && cube.sealed_pool_size >= 1)
			{
				std::int64_t cube_cards = 0;
				std::int64_t cube_dup_sum = 0;
				std::int64_t cube_shard_sum = 0;
				for (const std::string& cid : cube.card_ids)
				{
					const auto found = card_map.find(cid);
					if (found == card_map.end() || found->second->is_token)
					{
						continue;
					}
					++cube_cards;
					if (!is_unlimited_land(*found->second))
					{
						cube_dup_sum = saturating_add_i64(
							cube_dup_sum, duplicate_refund_unit(pack, found->second->rarity));
						cube_shard_sum = saturating_add_i64(
							cube_shard_sum, shard_refund_unit(pack, found->second->rarity));
					}
				}
				if (cube_cards > 0)
				{
					const std::int64_t cube_total_ev = saturating_add_i64(
						cube_dup_sum, shard_total_to_coin_ev(pack, cube_shard_sum));
					const std::int64_t cube_draft_cards =
						saturating_mul_i64(static_cast<std::int64_t>(cube.pack_count),
										   static_cast<std::int64_t>(cube.pack_size));
					const std::int64_t cube_draft_ev =
						ceil_mul_div_i64(cube_total_ev, cube_draft_cards, cube_cards);
					if (cube_draft_ev > 0 &&
						static_cast<std::int64_t>(pack.limited_entry_fees.keeper_draft_fee) <=
							cube_draft_ev)
					{
						add_pack_warn(out, pack.id, "pack.json", cube.id,
									  "limited_entry_fees.keeper_draft_fee",
									  {"'limited_entry_fees.keeper_draft_fee' (",
									   pack.limited_entry_fees.keeper_draft_fee,
									   ") should exceed cube '", cube.id,
									   "' average Keeper Draft liquidation EV (", cube_draft_ev,
									   ")."});
					}
					const std::int64_t cube_sealed_ev = ceil_mul_div_i64(
						cube_total_ev, static_cast<std::int64_t>(cube.sealed_pool_size),
						cube_cards);
					if (cube_sealed_ev > 0 &&
						static_cast<std::int64_t>(pack.limited_entry_fees.keeper_sealed_fee) <=
							cube_sealed_ev)
					{
						add_pack_warn(out, pack.id, "pack.json", cube.id,
									  "limited_entry_fees.keeper_sealed_fee",
									  {"'limited_entry_fees.keeper_sealed_fee' (",
									   pack.limited_entry_fees.keeper_sealed_fee,
									   ") should exceed cube '", cube.id,
									   "' average Keeper Sealed liquidation EV (", cube_sealed_ev,
									   ")."});
					}
				}
			}
		}

		std::set<std::string> pack_ach_ids;
		for (const AchievementDef& ach : pack.pack_achievements)
		{
			if (ach.id.empty() || !is_valid_slug(ach.id))
			{
				add_pack_err(out, pack.id, "achievements.json", ach.id, "id",
							 {"achievement id '", ach.id, "' must be a non-empty ASCII slug."});
			}
			else if (find_achievement(ach.id) != nullptr)
			{
				add_pack_err(
					out, pack.id, "achievements.json", ach.id, "id",
					{"achievement id '", ach.id, "' collides with a built-in achievement ID."});
			}
			else if (!pack_ach_ids.insert(ach.id).second)
			{
				add_pack_err(out, pack.id, "achievements.json", ach.id, "id",
							 {"has duplicate achievement id '", ach.id, "'."});
			}
			if (ach.name.empty())
			{
				add_pack_err(out, pack.id, "achievements.json", ach.id, "name",
							 {"achievement '", ach.id, "' has empty name."});
			}
			if (ach.reward_currency < 0)
			{
				add_pack_err(out, pack.id, "achievements.json", ach.id, "reward_currency",
							 {"achievement '", ach.id, "' reward_currency must be >= 0."});
			}
			if (!ach.predicate.has_value())
			{
				add_pack_err(out, pack.id, "achievements.json", ach.id, "predicate",
							 {"achievement '", ach.id, "' must define a predicate."});
			}
			else
			{
				validate_predicate_refs(out, pack.id, "achievements.json", ach.id, "predicate",
										*ach.predicate, club_ids, npc_ids, puzzle_ids);
				validate_predicate_threshold_bounds(out, pack.id, "achievements.json", ach.id,
													"predicate", *ach.predicate);
				if (is_boolean_per_duel_metric(ach.predicate->metric) &&
					ach.predicate->min_value > 1)
				{
					add_pack_err(
						out, pack.id, "achievements.json", ach.id, "predicate.min_value",
						{"achievement '", ach.id, "' uses boolean per-duel metric '",
						 to_string(ach.predicate->metric), "' with min_value (",
						 ach.predicate->min_value,
						 ") > 1; pack achievements have no cross-duel progress counters."});
				}
			}
		}

		std::set<std::string> pack_bounty_ids;
		for (const BountyTemplateDef& tpl : pack.pack_bounties)
		{
			if (tpl.id.empty() || !is_valid_slug(tpl.id))
			{
				add_pack_err(out, pack.id, "bounties.json", tpl.id, "id",
							 {"bounty template id '", tpl.id, "' must be a non-empty ASCII slug."});
			}
			else if (!pack_bounty_ids.insert(tpl.id).second)
			{
				add_pack_err(out, pack.id, "bounties.json", tpl.id, "id",
							 {"has duplicate bounty template id '", tpl.id, "'."});
			}
			if (tpl.target_value < 1 || tpl.reward_currency < 0)
			{
				add_pack_err(out, pack.id, "bounties.json", tpl.id, "target_value",
							 {"bounty template '", tpl.id,
							  "' requires target_value >= 1 and reward_currency >= 0."});
			}
			if (tpl.predicate.has_value())
			{
				validate_predicate_refs(out, pack.id, "bounties.json", tpl.id, "predicate",
										*tpl.predicate, club_ids, npc_ids, puzzle_ids);
				if (!is_allowed_bounty_metric(tpl.predicate->metric))
				{
					add_pack_err(out, pack.id, "bounties.json", tpl.id, "predicate.metric",
								 {"bounty template '", tpl.id, "' metric '",
								  to_string(tpl.predicate->metric),
								  "' is not supported for per-duel bounty evaluation."});
				}
				if (tpl.predicate->min_value != tpl.target_value)
				{
					add_pack_err(out, pack.id, "bounties.json", tpl.id, "predicate.min_value",
								 {"bounty template '", tpl.id, "' predicate.min_value (",
								  tpl.predicate->min_value, ") must match target_value (",
								  tpl.target_value, ")."});
				}
			}
		}

		std::set<std::string> quest_ids;
		std::map<std::string, const QuestDef*> quest_map;
		for (const QuestDef& quest : pack.quests)
		{
			if (!quest.id.empty() && is_valid_slug(quest.id))
			{
				if (quest_ids.insert(quest.id).second)
				{
					quest_map.emplace(quest.id, &quest);
				}
			}
		}

		std::set<std::string> seen_quest_ids;
		for (const QuestDef& quest : pack.quests)
		{
			if (quest.id.empty() || !is_valid_slug(quest.id))
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "id",
							 {"quest id '", quest.id, "' must be a non-empty ASCII slug."});
			}
			else if (!seen_quest_ids.insert(quest.id).second)
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "id",
							 {"has duplicate quest id '", quest.id, "'."});
			}
			if (quest.title.empty())
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "title",
							 {"quest '", quest.id, "' has empty title."});
			}
			if (quest.required_badges < 0 || quest.reward_currency < 0)
			{
				add_pack_err(
					out, pack.id, "quests.json", quest.id, "reward_currency",
					{"quest '", quest.id, "' required_badges and reward_currency must be >= 0."});
			}
			if (!quest.club_id.empty() && !club_ids.contains(quest.club_id))
			{
				add_pack_err(
					out, pack.id, "quests.json", quest.id, "club_id",
					{"quest '", quest.id, "' references unknown club_id '", quest.club_id, "'."});
#if !defined(__EMSCRIPTEN__)
				set_last_suggestion(out, closest_in_set(quest.club_id, club_ids));
#endif
			}
			if (!quest.reward_booster_id.empty() && !booster_ids.contains(quest.reward_booster_id))
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "reward_booster_id",
							 {"quest '", quest.id, "' references unknown reward_booster_id '",
							  quest.reward_booster_id, "'."});
#if !defined(__EMSCRIPTEN__)
				set_last_suggestion(out, closest_in_set(quest.reward_booster_id, booster_ids));
#endif
			}
			if (!quest.reward_cosmetic_id.empty() &&
				!cosmetic_ids.contains(quest.reward_cosmetic_id))
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "reward_cosmetic_id",
							 {"quest '", quest.id, "' references unknown reward_cosmetic_id '",
							  quest.reward_cosmetic_id, "'."});
#if !defined(__EMSCRIPTEN__)
				set_last_suggestion(out, closest_in_set(quest.reward_cosmetic_id, cosmetic_ids));
#endif
			}
			if (!quest.unlocks_npc_id.empty() && !npc_ids.contains(quest.unlocks_npc_id))
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "unlocks_npc_id",
							 {"quest '", quest.id, "' references unknown unlocks_npc_id '",
							  quest.unlocks_npc_id, "'."});
#if !defined(__EMSCRIPTEN__)
				set_last_suggestion(out, closest_in_set(quest.unlocks_npc_id, npc_ids));
#endif
			}
			if (!quest.prerequisite_quest_id.empty())
			{
				if (quest.prerequisite_quest_id == quest.id)
				{
					add_pack_err(out, pack.id, "quests.json", quest.id, "prerequisite_quest_id",
								 {"quest '", quest.id, "' cannot list itself as prerequisite."});
				}
				else if (!quest_ids.contains(quest.prerequisite_quest_id))
				{
					add_pack_err(out, pack.id, "quests.json", quest.id, "prerequisite_quest_id",
								 {"quest '", quest.id, "' references unknown prerequisite_quest_id '",
								  quest.prerequisite_quest_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(quest.prerequisite_quest_id, quest_ids));
#endif
				}
				else if (!quest.exclusive_group_id.empty())
				{
					const auto prereq_it = quest_map.find(quest.prerequisite_quest_id);
					if (prereq_it != quest_map.end() &&
						prereq_it->second->exclusive_group_id == quest.exclusive_group_id)
					{
						add_pack_err(out, pack.id, "quests.json", quest.id, "prerequisite_quest_id",
									 {"quest '", quest.id, "' requires prerequisite '",
									  quest.prerequisite_quest_id,
									  "' in the same exclusive_group_id '", quest.exclusive_group_id,
									  "'."});
					}
				}
			}
			if (!quest.exclusive_group_id.empty() && !is_valid_slug(quest.exclusive_group_id))
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "exclusive_group_id",
							 {"quest '", quest.id, "' exclusive_group_id '",
							  quest.exclusive_group_id, "' must be a valid ASCII slug."});
			}
			if (!quest.requires_story_flag.empty() && !is_valid_slug(quest.requires_story_flag))
			{
				add_pack_err(out, pack.id, "quests.json", quest.id, "requires_story_flag",
							 {"quest '", quest.id, "' requires_story_flag '",
							  quest.requires_story_flag, "' must be a valid ASCII slug."});
			}
			validate_predicate_refs(out, pack.id, "quests.json", quest.id, "objective",
									quest.objective, club_ids, npc_ids, puzzle_ids);
			validate_predicate_threshold_bounds(out, pack.id, "quests.json", quest.id, "objective",
												quest.objective);
			std::set<std::string> choice_ids;
			for (std::size_t ci = 0; ci < quest.choices.size(); ++ci)
			{
				const QuestChoiceDef& choice = quest.choices[ci];
				const std::string cfield = "choices[" + std::to_string(ci) + "]";
				if (choice.id.empty() || !is_valid_slug(choice.id))
				{
					add_pack_err(out, pack.id, "quests.json", quest.id, cfield + ".id",
								 {"quest '", quest.id, "' ", cfield, ".id '", choice.id,
								  "' must be a valid ASCII slug."});
				}
				else if (!choice_ids.insert(choice.id).second)
				{
					add_pack_err(out, pack.id, "quests.json", quest.id, cfield + ".id",
								 {"quest '", quest.id, "' has duplicate choice id '", choice.id,
								  "'."});
				}
				if (choice.label.empty())
				{
					add_pack_err(out, pack.id, "quests.json", quest.id, cfield + ".label",
								 {"quest '", quest.id, "' ", cfield,
								  " must have a non-empty label."});
				}
				if (!choice.sets_story_flag.empty() && !is_valid_slug(choice.sets_story_flag))
				{
					add_pack_err(out, pack.id, "quests.json", quest.id,
								 cfield + ".sets_story_flag",
								 {"quest '", quest.id, "' ", cfield, ".sets_story_flag '",
								  choice.sets_story_flag, "' must be a valid ASCII slug."});
				}
				if (!choice.next_quest_id.empty() && !quest_map.contains(choice.next_quest_id))
				{
					add_pack_err(out, pack.id, "quests.json", quest.id, cfield + ".next_quest_id",
								 {"quest '", quest.id, "' ", cfield,
								  " references unknown next_quest_id '", choice.next_quest_id,
								  "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(choice.next_quest_id, quest_ids));
#endif
				}
				if (choice.reward_currency < 0)
				{
					add_pack_err(out, pack.id, "quests.json", quest.id,
								 cfield + ".reward_currency",
								 {"quest '", quest.id, "' ", cfield,
								  " reward_currency must be >= 0."});
				}
				if (!choice.reward_booster_id.empty() &&
					!booster_ids.contains(choice.reward_booster_id))
				{
					add_pack_err(out, pack.id, "quests.json", quest.id,
								 cfield + ".reward_booster_id",
								 {"quest '", quest.id, "' ", cfield,
								  " references unknown booster '", choice.reward_booster_id,
								  "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(choice.reward_booster_id, booster_ids));
#endif
				}
				if (!choice.reward_cosmetic_id.empty() &&
					!cosmetic_ids.contains(choice.reward_cosmetic_id))
				{
					add_pack_err(out, pack.id, "quests.json", quest.id,
								 cfield + ".reward_cosmetic_id",
								 {"quest '", quest.id, "' ", cfield,
								  " references unknown cosmetic '", choice.reward_cosmetic_id,
								  "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out,
										closest_in_set(choice.reward_cosmetic_id, cosmetic_ids));
#endif
				}
			}
		}

		// Detect cycles in the quest unlock graph (3-color iterative DFS). Edges follow unlock
		// flow: prerequisite -> dependent quest, and quest -> choices[*].next_quest_id.
		{
			struct QuestEdge
			{
				std::string to;
				std::string owner;
				std::string field;
			};
			std::map<std::string, std::vector<QuestEdge>> edges;
			for (const auto& entry : quest_map)
			{
				const std::string& qid = entry.first;
				const QuestDef& quest = *entry.second;
				if (!quest.prerequisite_quest_id.empty() && quest.prerequisite_quest_id != qid &&
					quest_map.contains(quest.prerequisite_quest_id))
				{
					edges[quest.prerequisite_quest_id].push_back(
						{qid, qid, "prerequisite_quest_id"});
				}
				for (std::size_t ci = 0; ci < quest.choices.size(); ++ci)
				{
					const std::string& next = quest.choices[ci].next_quest_id;
					if (!next.empty() && quest_map.contains(next))
					{
						edges[qid].push_back(
							{next, qid, "choices[" + std::to_string(ci) + "].next_quest_id"});
					}
				}
			}
			std::map<std::string, int> visit_state; // 0=unvisited, 1=visiting, 2=done
			std::set<std::string> cycle_reported;
			for (const auto& entry : quest_map)
			{
				if (visit_state[entry.first] != 0)
				{
					continue;
				}
				std::vector<std::pair<std::string, std::size_t>> stack;
				stack.emplace_back(entry.first, 0);
				visit_state[entry.first] = 1;
				while (!stack.empty())
				{
					const std::string node = stack.back().first;
					const std::size_t edge_index = stack.back().second;
					const auto edge_it = edges.find(node);
					if (edge_it == edges.end() || edge_index >= edge_it->second.size())
					{
						visit_state[node] = 2;
						stack.pop_back();
						continue;
					}
					++stack.back().second;
					const QuestEdge edge = edge_it->second[edge_index];
					const int next_state = visit_state[edge.to];
					if (next_state == 1)
					{
						if (cycle_reported.insert(edge.owner + "|" + edge.field).second)
						{
							add_pack_err(out, pack.id, "quests.json", edge.owner, edge.field,
										 {"quest '", edge.owner, "' ", edge.field,
										  " forms a dependency cycle."});
						}
					}
					else if (next_state == 0)
					{
						visit_state[edge.to] = 1;
						stack.emplace_back(edge.to, 0);
					}
				}
			}
		}

		std::set<std::string> rival_ids;
		std::set<std::string> rival_stage_ids;
		for (const RivalArcDef& arc : pack.rival_arcs)
		{
			if (arc.id.empty() || !is_valid_slug(arc.id))
			{
				add_pack_err(out, pack.id, "rivals.json", arc.id, "id",
							 {"rival arc id '", arc.id, "' must be a non-empty ASCII slug."});
			}
			else
			{
				if (!rival_ids.insert(arc.id).second)
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, "id",
								 {"has duplicate rival arc id '", arc.id, "'."});
				}
				if (npc_ids.contains(arc.id))
				{
					add_pack_err(
						out, pack.id, "rivals.json", arc.id, "id",
						{"rival arc id '", arc.id, "' collides with an NPC id in clubs.json."});
				}
			}
			if (arc.name.empty() || arc.title.empty())
			{
				add_pack_err(out, pack.id, "rivals.json", arc.id, "name",
							 {"rival arc '", arc.id, "' requires non-empty name and title."});
			}
			validate_asset_slug(out, pack.id, "rivals.json", arc.id, "portrait", arc.portrait);
			if (arc.stages.empty())
			{
				add_pack_err(out, pack.id, "rivals.json", arc.id, "stages",
							 {"rival arc '", arc.id, "' must define at least one stage."});
			}
			for (std::size_t si = 0; si < arc.stages.size(); ++si)
			{
				const RivalStageDef& stage = arc.stages[si];
				const std::string field = "stages[" + std::to_string(si) + "]";
				if (stage.id.empty() || !is_valid_slug(stage.id))
				{
					add_pack_err(
						out, pack.id, "rivals.json", arc.id, field + ".id",
						{"rival '", arc.id, "' ", field, ".id must be a non-empty ASCII slug."});
				}
				else if (!rival_stage_ids.insert(stage.id).second)
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, field + ".id",
								 {"has duplicate rival stage id '", stage.id, "'."});
				}
				if (stage.stage_index != static_cast<int>(si))
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, field + ".stage_index",
								 {"rival '", arc.id, "' ", field,
								  " must have contiguous stage_index ", si, " (got ",
								  stage.stage_index, ")."});
				}
				if (stage.min_badges < 0 || stage.reward_currency < 0)
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, field,
								 {"rival stage '", stage.id,
								  "' min_badges and reward_currency must be >= 0."});
				}
				if (!club_ids.contains(stage.club_id))
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, field + ".club_id",
								 {"rival stage '", stage.id, "' references unknown club_id '",
								  stage.club_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(stage.club_id, club_ids));
#endif
				}
				referenced_decks.insert(stage.deck_id);
				if (!deck_ids.contains(stage.deck_id))
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, field + ".deck_id",
								 {"rival stage '", stage.id, "' references unknown deck_id '",
								  stage.deck_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(stage.deck_id, deck_ids));
#endif
				}
				if (!stage.reward_booster_id.empty() &&
					!booster_ids.contains(stage.reward_booster_id))
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, field + ".reward_booster_id",
								 {"rival stage '", stage.id,
								  "' references unknown reward_booster_id '",
								  stage.reward_booster_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(stage.reward_booster_id, booster_ids));
#endif
				}
				if (stage.greeting.empty())
				{
					add_pack_err(out, pack.id, "rivals.json", arc.id, field + ".greeting",
								 {"rival stage '", stage.id, "' requires non-empty greeting."});
				}
				validate_asset_slug(out, pack.id, "rivals.json", arc.id, "duel_bgm",
									stage.duel_bgm);
				for (std::size_t di = 0; di < stage.dialogue_variants.size(); ++di)
				{
					if (stage.dialogue_variants[di].line.empty())
					{
						add_pack_err(out, pack.id, "rivals.json", arc.id,
									 field + ".dialogue_variants[" + std::to_string(di) + "].line",
									 {"rival stage '", stage.id, "' dialogue_variants[", di,
									  "].line must not be empty."});
					}
				}
			}
		}

		if (pack.has_tutorial)
		{
			const TutorialDef& tut = pack.tutorial;
			for (const PuzzlePermanentSetup& perm : tut.player.battlefield)
			{
				referenced_tokens.insert(perm.card_id);
			}
			for (const PuzzlePermanentSetup& perm : tut.opponent.battlefield)
			{
				referenced_tokens.insert(perm.card_id);
			}

			if (tut.tutor_npc.id.empty() || !is_valid_slug(tut.tutor_npc.id))
			{
				add_pack_err(out, pack.id, "tutorial.json", "tutorial", "tutor_npc.id",
							 {"tutorial.json field 'tutor_npc.id' value '", tut.tutor_npc.id,
							  "' must be a valid ASCII slug ([a-z0-9_-]+, 1..", max_slug_length,
							  " chars)."});
			}
			if (tut.tutor_npc.name.empty())
			{
				add_pack_err(out, pack.id, "tutorial.json", "tutorial", "tutor_npc.name",
							 {"tutorial.json field 'tutor_npc.name' must not be empty."});
			}
			validate_asset_slug(out, pack.id, "tutorial.json", "tutorial", "tutor_npc.portrait",
								tut.tutor_npc.portrait);
			validate_asset_slug(out, pack.id, "tutorial.json", "tutorial", "tutor_npc.duel_bgm",
								tut.tutor_npc.duel_bgm);

			PuzzleDef synth_puzzle;
			synth_puzzle.id = "tutorial";
			synth_puzzle.title = !tut.tutor_npc.name.empty() ? tut.tutor_npc.name : "Tutorial";
			synth_puzzle.starting_phase = rules::Phase::main_1;
			synth_puzzle.player = tut.player;
			synth_puzzle.opponent = tut.opponent;
			try
			{
				validate_puzzle(synth_puzzle, pack.cards);
			}
			catch (const std::exception& ex)
			{
				add_pack_err(out, pack.id, "tutorial.json", "tutorial", "",
							 {"tutorial.json: ", ex.what()});
			}
			validate_puzzle_side_slot_caps(out, pack.id, "tutorial.json", "tutorial", "player",
										   tut.player, pack.max_creature_slots,
										   pack.max_support_slots, card_map);
			validate_puzzle_side_slot_caps(out, pack.id, "tutorial.json", "tutorial", "opponent",
										   tut.opponent, pack.max_creature_slots,
										   pack.max_support_slots, card_map);

			for (std::size_t i = 0; i < tut.hints.size(); ++i)
			{
				const TutorialHintRule& rule = tut.hints[i];
				const std::string field = "hints[" + std::to_string(i) + "]";
				if (rule.text.empty())
				{
					add_pack_err(out, pack.id, "tutorial.json", "tutorial", field + ".text",
								 {"tutorial.json field '", field, ".text' must not be empty."});
				}
				else if (rule.text.size() > max_tutorial_hint_length)
				{
					add_pack_err(out, pack.id, "tutorial.json", "tutorial", field + ".text",
								 {"tutorial.json field '", field, ".text' length (",
								  rule.text.size(), ") exceeds max portrait hint length (",
								  max_tutorial_hint_length, ")."});
				}
				if (rule.min_turn.has_value() && *rule.min_turn < 1)
				{
					add_pack_err(out, pack.id, "tutorial.json", "tutorial", field + ".min_turn",
								 {"tutorial.json field '", field, ".min_turn' must be >= 1 (got ",
								  *rule.min_turn, ")."});
				}
				if (rule.max_turn.has_value() && *rule.max_turn < 1)
				{
					add_pack_err(out, pack.id, "tutorial.json", "tutorial", field + ".max_turn",
								 {"tutorial.json field '", field, ".max_turn' must be >= 1 (got ",
								  *rule.max_turn, ")."});
				}
				if (rule.min_turn.has_value() && rule.max_turn.has_value() &&
					*rule.min_turn > *rule.max_turn)
				{
					add_pack_err(out, pack.id, "tutorial.json", "tutorial", field + ".min_turn",
								 {"tutorial.json field '", field, ".min_turn' (", *rule.min_turn,
								  ") must be <= max_turn (", *rule.max_turn, ")."});
				}
			}
		}

		// Validate adaptive BGM layers (always check slugs; warn on unused base tracks/empty).
		if (!pack.audio.adaptive_layers.empty())
		{
			std::set<std::string> known_base_stems;
			const auto add_base = [&](const std::string& stem)
			{
				if (!stem.empty())
				{
					known_base_stems.insert(stem);
				}
			};
			add_base(pack.audio.club_bgm);
			add_base(pack.audio.duel_bgm);
			add_base(pack.audio.boss_bgm);
			add_base(pack.audio.cup_bgm);
			add_base(pack.audio.puzzle_bgm);
			add_base(pack.audio.victory_bgm);
			add_base(pack.audio.spire_bgm);
			for (const ClubDef& club : pack.clubs)
			{
				add_base(club.room_bgm);
				add_base(club.duel_bgm);
				for (const NpcDef& npc : club.npcs)
				{
					add_base(npc.duel_bgm);
				}
			}
			for (const RivalArcDef& arc : pack.rival_arcs)
			{
				for (const RivalStageDef& stage : arc.stages)
				{
					add_base(stage.duel_bgm);
				}
			}
			if (pack.has_tutorial)
			{
				add_base(pack.tutorial.tutor_npc.duel_bgm);
			}

			for (const auto& [base_stem, layer] : pack.audio.adaptive_layers)
			{
				if (base_stem.empty() || !is_valid_slug(base_stem))
				{
					add_pack_err(out, pack.id, "pack.json", base_stem, "audio.adaptive_layers",
								 {"audio.adaptive_layers key '", base_stem,
								  "' must be a non-empty ASCII slug."});
				}
				else if (emit_warnings && !known_base_stems.contains(base_stem))
				{
					add_pack_warn(out, pack.id, "pack.json", base_stem,
								  "audio.adaptive_layers." + base_stem,
								  {"audio.adaptive_layers key '", base_stem,
								   "' does not match any configured base BGM track."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(base_stem, known_base_stems));
#endif
				}
				if (!layer.tension_stem.empty() && !is_valid_slug(layer.tension_stem))
				{
					add_pack_err(
						out, pack.id, "pack.json", base_stem,
						"audio.adaptive_layers." + base_stem + ".tension_stem",
						{"audio.adaptive_layers '", base_stem, "' tension_stem '",
						 layer.tension_stem, "' must be a valid ASCII slug."});
				}
				if (!layer.low_life_stem.empty() && !is_valid_slug(layer.low_life_stem))
				{
					add_pack_err(
						out, pack.id, "pack.json", base_stem,
						"audio.adaptive_layers." + base_stem + ".low_life_stem",
						{"audio.adaptive_layers '", base_stem, "' low_life_stem '",
						 layer.low_life_stem, "' must be a valid ASCII slug."});
				}
				if (emit_warnings && layer.tension_stem.empty() && layer.low_life_stem.empty())
				{
					add_pack_warn(out, pack.id, "pack.json", base_stem,
								  "audio.adaptive_layers." + base_stem,
								  {"audio.adaptive_layers '", base_stem,
								   "' specifies neither tension_stem nor low_life_stem."});
				}
			}
		}

		// Validate M13 Spire relics & encounters.
		{
			std::set<std::string> relic_ids;
			for (std::size_t ri = 0; ri < pack.spire_relics.size(); ++ri)
			{
				const SpireRelicDef& relic = pack.spire_relics[ri];
				const std::string field = "relics[" + std::to_string(ri) + "]";
				if (relic.id.empty() || !is_valid_slug(relic.id))
				{
					add_pack_err(out, pack.id, "spire.json", relic.id, field + ".id",
								 {"spire ", field, ".id '", relic.id,
								  "' must be a valid ASCII slug."});
				}
				else if (!relic_ids.insert(relic.id).second)
				{
					add_pack_err(out, pack.id, "spire.json", relic.id, field + ".id",
								 {"spire has duplicate relic id '", relic.id, "'."});
				}
				if (relic.name.empty())
				{
					add_pack_err(out, pack.id, "spire.json", relic.id, field + ".name",
								 {"spire relic '", relic.id, "' must have a non-empty name."});
				}
				if (relic.shop_price < 0)
				{
					add_pack_err(out, pack.id, "spire.json", relic.id, field + ".shop_price",
								 {"spire relic '", relic.id, "' shop_price must be >= 0."});
				}
				validate_asset_slug(out, pack.id, "spire.json", relic.id, "icon_key",
									relic.icon_key);
				const bool relic_has_emblem = !relic.emblem.id.empty() ||
											  !relic.emblem.label.empty() ||
											  !relic.emblem.static_buffs.empty() ||
											  !relic.emblem.triggers.empty();
				if (relic_has_emblem)
				{
					validate_emblem_def(out, referenced_tokens, pack.id, "spire.json", relic.id,
										field + ".emblem", relic.emblem, true, card_map);
				}
				else if (emit_warnings && relic.life_bonus == 0 && relic.starting_hand_bonus == 0)
				{
					add_pack_warn(out, pack.id, "spire.json", relic.id, field,
								  {"spire relic '", relic.id,
								   "' has no emblem, life_bonus, or starting_hand_bonus (no effect)."});
				}
			}

			std::set<std::string> enc_ids;
			for (std::size_t ei = 0; ei < pack.spire_encounters.size(); ++ei)
			{
				const SpireEncounterDef& enc = pack.spire_encounters[ei];
				const std::string field = "encounters[" + std::to_string(ei) + "]";
				if (enc.id.empty() || !is_valid_slug(enc.id))
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".id",
								 {"spire ", field, ".id '", enc.id,
								  "' must be a valid ASCII slug."});
				}
				else if (!enc_ids.insert(enc.id).second)
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".id",
								 {"spire has duplicate encounter id '", enc.id, "'."});
				}
				if (enc.name.empty())
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".name",
								 {"spire encounter '", enc.id, "' must have a non-empty name."});
				}
				if (enc.floor_min < 0 || enc.floor_max < enc.floor_min)
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".floor_min",
								 {"spire encounter '", enc.id,
								  "' requires 0 <= floor_min <= floor_max."});
				}
				if (enc.tier != "standard" && enc.tier != "elite" && enc.tier != "boss")
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".tier",
								 {"spire encounter '", enc.id, "' tier '", enc.tier,
								  "' must be 'standard', 'elite', or 'boss'."});
				}
				if (!enc.deck_id.empty())
				{
					referenced_decks.insert(enc.deck_id);
				}
				if (!enc.deck_id.empty() && !deck_ids.contains(enc.deck_id))
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".deck_id",
								 {"spire encounter '", enc.id, "' references unknown deck '",
								  enc.deck_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(enc.deck_id, deck_ids));
#endif
				}
				if (enc.reward_currency < 0)
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".reward_currency",
								 {"spire encounter '", enc.id, "' reward_currency must be >= 0."});
				}
				validate_asset_slug(out, pack.id, "spire.json", enc.id, "portrait", enc.portrait);
				{
					std::string enc_conflict;
					if (modifiers_conflict(enc.modifiers, &enc_conflict))
					{
						add_pack_err(out, pack.id, "spire.json", enc.id, field + ".modifiers",
									 {"spire encounter '", enc.id,
									  "' modifiers conflict: ", enc_conflict});
					}
				}
				for (std::size_t emi = 0; emi < enc.enemy_emblems.size(); ++emi)
				{
					validate_emblem_def(out, referenced_tokens, pack.id, "spire.json", enc.id,
										field + ".enemy_emblems[" + std::to_string(emi) + "]",
										enc.enemy_emblems[emi], true, card_map);
				}
				validate_asset_slug(out, pack.id, "spire.json", enc.id, "mood_id", enc.mood_id);
				if (!enc.mood_id.empty() && !effective_mood_ids.contains(enc.mood_id))
				{
					add_pack_err(out, pack.id, "spire.json", enc.id, field + ".mood_id",
								 {"spire encounter '", enc.id, "' references unknown mood '",
								  enc.mood_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(enc.mood_id, effective_mood_ids));
#endif
				}
			}
		}

		// Validate M13 narrative beat sheets.
		{
			std::set<std::string> beat_ids;
			for (std::size_t bi = 0; bi < pack.beat_sheets.size(); ++bi)
			{
				const BeatSheetDef& beat = pack.beat_sheets[bi];
				const std::string field = "beats[" + std::to_string(bi) + "]";
				if (beat.id.empty() || !is_valid_slug(beat.id))
				{
					add_pack_err(out, pack.id, "beats.json", beat.id, field + ".id",
								 {"beat sheet ", field, ".id '", beat.id,
								  "' must be a valid ASCII slug."});
				}
				else if (!beat_ids.insert(beat.id).second)
				{
					add_pack_err(out, pack.id, "beats.json", beat.id, field + ".id",
								 {"beats.json has duplicate beat id '", beat.id, "'."});
				}
				if (!beat.club_id.empty() && !club_ids.contains(beat.club_id))
				{
					add_pack_err(out, pack.id, "beats.json", beat.id, field + ".club_id",
								 {"beat sheet '", beat.id, "' references unknown club '",
								  beat.club_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(beat.club_id, club_ids));
#endif
				}
				if (beat.condition.min_badges < 0 ||
					beat.condition.max_badges < beat.condition.min_badges)
				{
					add_pack_err(out, pack.id, "beats.json", beat.id,
								 field + ".condition.min_badges",
								 {"beat sheet '", beat.id,
								  "' requires 0 <= min_badges <= max_badges."});
				}
				if (beat.condition.min_spire_clears < 0)
				{
					add_pack_err(out, pack.id, "beats.json", beat.id,
								 field + ".condition.min_spire_clears",
								 {"beat sheet '", beat.id,
								  "' condition.min_spire_clears must be >= 0."});
				}
				if (!beat.condition.requires_completed_quest_id.empty() &&
					!quest_map.contains(beat.condition.requires_completed_quest_id))
				{
					add_pack_err(out, pack.id, "beats.json", beat.id,
								 field + ".condition.requires_completed_quest_id",
								 {"beat sheet '", beat.id, "' references unknown quest '",
								  beat.condition.requires_completed_quest_id, "'."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(
						out, closest_in_set(beat.condition.requires_completed_quest_id, quest_ids));
#endif
				}
				const std::pair<const char*, const std::string*> beat_flags[] = {
					{"requires_story_flag", &beat.condition.requires_story_flag},
					{"forbids_story_flag", &beat.condition.forbids_story_flag}};
				for (const auto& [flag_field, flag_ptr] : beat_flags)
				{
					const std::string& flag_value = *flag_ptr;
					if (!flag_value.empty() && !is_valid_slug(flag_value))
					{
						add_pack_err(out, pack.id, "beats.json", beat.id,
									 field + ".condition." + flag_field,
									 {"beat sheet '", beat.id, "' condition.", flag_field, " '",
									  flag_value, "' must be a valid ASCII slug."});
					}
				}
				if (!beat.condition.requires_story_flag.empty() &&
					beat.condition.requires_story_flag == beat.condition.forbids_story_flag)
				{
					add_pack_err(out, pack.id, "beats.json", beat.id,
								 field + ".condition.requires_story_flag",
								 {"beat sheet '", beat.id,
								  "' requires and forbids the same story flag '",
								  beat.condition.requires_story_flag,
								  "' (it can never trigger)."});
				}
				if (emit_warnings && beat.steps.empty())
				{
					add_pack_warn(out, pack.id, "beats.json", beat.id, field + ".steps",
								  {"beat sheet '", beat.id, "' has no steps."});
				}
				for (std::size_t si = 0; si < beat.steps.size(); ++si)
				{
					const BeatStepDef& step = beat.steps[si];
					const std::string sfield = field + ".steps[" + std::to_string(si) + "]";
					if (!step.speaker_npc_id.empty() && !npc_ids.contains(step.speaker_npc_id))
					{
						add_pack_err(out, pack.id, "beats.json", beat.id,
									 sfield + ".speaker_npc_id",
									 {"beat sheet '", beat.id, "' ", sfield,
									  " references unknown npc '", step.speaker_npc_id, "'."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out, closest_in_set(step.speaker_npc_id, npc_ids));
#endif
					}
					if (!step.mood_id.empty() && !effective_mood_ids.contains(step.mood_id))
					{
						add_pack_err(out, pack.id, "beats.json", beat.id, sfield + ".mood_id",
									 {"beat sheet '", beat.id, "' ", sfield,
									  " references unknown mood '", step.mood_id, "'."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out, closest_in_set(step.mood_id, effective_mood_ids));
#endif
					}
					validate_asset_slug(out, pack.id, "beats.json", beat.id,
										"speaker_portrait", step.speaker_portrait);
					if (step.line.empty())
					{
						add_pack_err(out, pack.id, "beats.json", beat.id, sfield + ".line",
									 {"beat sheet '", beat.id, "' ", sfield,
									  " must have a non-empty line."});
					}
					std::set<std::string> beat_choice_ids;
					for (std::size_t ci = 0; ci < step.choices.size(); ++ci)
					{
						const BeatChoiceDef& ch = step.choices[ci];
						const std::string cfield = sfield + ".choices[" + std::to_string(ci) + "]";
						if (ch.id.empty() || !is_valid_slug(ch.id))
						{
							add_pack_err(out, pack.id, "beats.json", beat.id, cfield + ".id",
										 {"beat sheet '", beat.id, "' ", cfield, ".id '", ch.id,
										  "' must be a valid ASCII slug."});
						}
						else if (!beat_choice_ids.insert(ch.id).second)
						{
							add_pack_err(out, pack.id, "beats.json", beat.id, cfield + ".id",
										 {"beat sheet '", beat.id, "' ", sfield,
										  " has duplicate choice id '", ch.id, "'."});
						}
						if (ch.label.empty())
						{
							add_pack_err(out, pack.id, "beats.json", beat.id, cfield + ".label",
										 {"beat sheet '", beat.id, "' ", cfield,
										  " must have a non-empty label."});
						}
						if (!ch.sets_story_flag.empty() && !is_valid_slug(ch.sets_story_flag))
						{
							add_pack_err(out, pack.id, "beats.json", beat.id,
										 cfield + ".sets_story_flag",
										 {"beat sheet '", beat.id, "' ", cfield,
										  ".sets_story_flag '", ch.sets_story_flag,
										  "' must be a valid ASCII slug."});
						}
						if (ch.reward_currency < 0)
						{
							add_pack_err(out, pack.id, "beats.json", beat.id,
										 cfield + ".reward_currency",
										 {"beat sheet '", beat.id, "' ", cfield,
										  " reward_currency must be >= 0."});
						}
						if (!ch.unlocks_quest_id.empty() &&
							!quest_map.contains(ch.unlocks_quest_id))
						{
							add_pack_err(out, pack.id, "beats.json", beat.id,
										 cfield + ".unlocks_quest_id",
										 {"beat sheet '", beat.id, "' ", cfield,
										  " references unknown quest '", ch.unlocks_quest_id,
										  "'."});
#if !defined(__EMSCRIPTEN__)
							set_last_suggestion(out,
												closest_in_set(ch.unlocks_quest_id, quest_ids));
#endif
						}
					}
				}
			}
		}

		// Validate M13 localization manifest entries & tables.
		{
			std::set<std::string> locale_codes;
			for (std::size_t li = 0; li < pack.locale_entries.size(); ++li)
			{
				const LocaleManifestEntry& entry = pack.locale_entries[li];
				const std::string field = "locales[" + std::to_string(li) + "]";
				if (entry.code.empty() || !is_valid_slug(entry.code))
				{
					add_pack_err(out, pack.id, "locales/manifest.json", entry.code, field + ".code",
								 {"locale manifest ", field, ".code '", entry.code,
								  "' must be a valid ASCII slug."});
				}
				else if (!locale_codes.insert(entry.code).second)
				{
					add_pack_err(out, pack.id, "locales/manifest.json", entry.code, field + ".code",
								 {"locale manifest has duplicate code '", entry.code, "'."});
				}
				if (entry.display_name.empty())
				{
					add_pack_err(out, pack.id, "locales/manifest.json", entry.code,
								 field + ".display_name",
								 {"locale entry '", entry.code,
								  "' must have a non-empty display_name."});
				}
				if (entry.file.empty())
				{
					add_pack_err(out, pack.id, "locales/manifest.json", entry.code, field + ".file",
								 {"locale entry '", entry.code, "' must have a non-empty file."});
				}
			}
			for (const auto& [code, table] : pack.locales)
			{
				if (code.empty() || !is_valid_slug(code))
				{
					add_pack_err(out, pack.id, "locales/" + code + ".json", code, "code",
								 {"locale table code '", code, "' must be a valid ASCII slug."});
				}
				if (!table.code.empty() && table.code != code)
				{
					add_pack_err(out, pack.id, "locales/" + code + ".json", code, "code",
								 {"locale table key '", code, "' does not match table.code '",
								  table.code, "'."});
				}
				if (!emit_warnings)
				{
					continue;
				}
				const std::string locale_file = "locales/" + code + ".json";
				const auto check_locale_map =
					[&](const char* map_name, const char* kind,
						const std::map<std::string, std::string, std::less<>>& entries,
						const auto& is_known)
				{
					for (const auto& [key, value] : entries)
					{
						if (!is_known(key))
						{
							add_pack_warn(out, pack.id, locale_file, key,
										  std::string(map_name) + "." + key,
										  {"locale '", code, "' ", map_name,
										   " references unknown ", kind, " '", key, "'."});
						}
						if (value.empty())
						{
							add_pack_warn(out, pack.id, locale_file, key,
										  std::string(map_name) + "." + key,
										  {"locale '", code, "' ", map_name, " entry '", key,
										   "' has an empty translation."});
						}
					}
				};
				const auto is_card = [&](const std::string& id) { return card_map.contains(id); };
				const auto is_club = [&](const std::string& id) { return club_ids.contains(id); };
				const auto is_npc = [&](const std::string& id) { return npc_ids.contains(id); };
				const auto is_quest = [&](const std::string& id)
				{ return quest_ids.contains(id); };
				const auto is_beat_key = [&](const std::string& key)
				{
					for (const BeatSheetDef& beat : pack.beat_sheets)
					{
						if (!beat.id.empty() && key.starts_with(beat.id))
						{
							return true;
						}
					}
					return false;
				};
				check_locale_map("ui_strings", "ui key", table.ui_strings,
								 [](const std::string&) { return true; });
				check_locale_map("card_names", "card", table.card_names, is_card);
				check_locale_map("card_rules", "card", table.card_rules, is_card);
				check_locale_map("card_flavors", "card", table.card_flavors, is_card);
				check_locale_map("club_names", "club", table.club_names, is_club);
				check_locale_map("npc_names", "npc", table.npc_names, is_npc);
				check_locale_map("npc_greetings", "npc", table.npc_greetings, is_npc);
				check_locale_map("quest_titles", "quest", table.quest_titles, is_quest);
				check_locale_map("quest_descriptions", "quest", table.quest_descriptions,
								 is_quest);
				check_locale_map("beat_lines", "beat", table.beat_lines, is_beat_key);
			}
		}

		if (!emit_warnings)
		{
			return;
		}

		// Soft-lint pass: authoring issues that do not crash runtime loading.
		if (pack.has_tutorial)
		{
			if (pack.tutorial.hints.empty())
			{
				add_diag(
					out, PackDiagnosticSeverity::warning, "tutorial.json", "tutorial", "hints",
					"Tutorial defines no declarative hint rules; built-in hints will be used.");
			}
			if (pack.tutorial.player.hand.empty() && pack.tutorial.player.library.empty())
			{
				add_diag(out, PackDiagnosticSeverity::warning, "tutorial.json", "tutorial",
						 "player", "Tutorial player setup has empty hand and library.");
			}
		}
		int max_reachable_regular_badges = 0;
		{
			std::vector<bool> club_badge_earned(pack.clubs.size(), false);
			bool progressed = true;
			while (progressed)
			{
				progressed = false;
				for (std::size_t ci = 0; ci < pack.clubs.size(); ++ci)
				{
					if (club_badge_earned[ci])
					{
						continue;
					}
					const ClubDef& club = pack.clubs[ci];
					if (!club.is_champion && !club.npcs.empty() &&
						club.required_badges <= max_reachable_regular_badges)
					{
						club_badge_earned[ci] = true;
						++max_reachable_regular_badges;
						progressed = true;
					}
				}
			}
		}

		for (const ClubDef& club : pack.clubs)
		{
			if (club.npcs.empty())
			{
				add_diag_parts(out, PackDiagnosticSeverity::warning, "clubs.json", club.id, "npcs",
							   {"Club '", club.id, "' has no NPCs."});
			}
			if (club.required_badges > max_reachable_regular_badges)
			{
				add_diag_parts(
					out, PackDiagnosticSeverity::warning, "clubs.json", club.id, "required_badges",
					{"Club '", club.id, "' requires ", club.required_badges, " badges, but only ",
					 max_reachable_regular_badges, " regular badges are reachable."});
			}
			for (const NpcDef& npc : club.npcs)
			{
				if (npc.unlock_condition.has_value() &&
					npc.unlock_condition->min_badges > max_reachable_regular_badges)
				{
					add_diag_parts(out, PackDiagnosticSeverity::warning, "clubs.json", npc.id,
								   "unlock_condition.min_badges",
								   {"NPC '", npc.id, "' unlock_condition requires ",
									npc.unlock_condition->min_badges, " badges, but only ",
									max_reachable_regular_badges,
									" regular badges are reachable."});
				}
			}
		}

		for (const BoosterDef& booster : pack.boosters)
		{
			if (booster.required_badges > max_reachable_regular_badges)
			{
				add_diag_parts(out, PackDiagnosticSeverity::warning, "boosters.json", booster.id,
							   "required_badges",
							   {"Booster '", booster.id, "' requires ", booster.required_badges,
								" badges, but only ", max_reachable_regular_badges,
								" regular badges are reachable."});
			}
		}

		std::set<std::string> quest_granted_cosmetics;
		for (const QuestDef& quest : pack.quests)
		{
			if (!quest.reward_cosmetic_id.empty())
			{
				quest_granted_cosmetics.insert(quest.reward_cosmetic_id);
			}
			if (quest.required_badges > max_reachable_regular_badges)
			{
				add_diag_parts(out, PackDiagnosticSeverity::warning, "quests.json", quest.id,
							   "required_badges",
							   {"Quest '", quest.id, "' requires ", quest.required_badges,
								" badges, but only ", max_reachable_regular_badges,
								" regular badges are reachable."});
			}
		}

		for (const CosmeticDef& cosmetic : pack.cosmetics)
		{
			if (!cosmetic.default_unlocked && !cosmetic.quest_only &&
				cosmetic.required_badges > max_reachable_regular_badges)
			{
				const bool quest_granted = quest_granted_cosmetics.contains(cosmetic.id);
				add_diag_parts(out, PackDiagnosticSeverity::warning, "pack.json", cosmetic.id,
							   "cosmetics.required_badges",
							   {"Cosmetic '", cosmetic.id, "' requires ", cosmetic.required_badges,
								" badges, but only ", max_reachable_regular_badges,
								" regular badges are reachable",
								(quest_granted ? " (only obtainable via quest reward)." : ".")});
			}
		}

		for (const RivalArcDef& arc : pack.rival_arcs)
		{
			for (std::size_t si = 0; si < arc.stages.size(); ++si)
			{
				const RivalStageDef& stage = arc.stages[si];
				if (stage.min_badges > max_reachable_regular_badges)
				{
					add_diag_parts(out, PackDiagnosticSeverity::warning, "rivals.json", arc.id,
								   "stages[" + std::to_string(si) + "].min_badges",
								   {"Rival stage '", stage.id, "' requires ", stage.min_badges,
									" badges, but only ", max_reachable_regular_badges,
									" regular badges are reachable."});
				}
			}
		}

		for (const DeckDef& deck : pack.decks)
		{
			if (!deck.id.empty() && !referenced_decks.contains(deck.id))
			{
				add_diag_parts(
					out, PackDiagnosticSeverity::warning, "decks.json", deck.id, "id",
					{"Deck '", deck.id, "' is orphaned (not a starter deck or NPC deck)."});
			}
		}

		for (const rules::CardDef& card : pack.cards)
		{
			// Dead tribal lord check (non-empty subtype matching zero creatures in pack).
			for (std::size_t bi = 0; bi < card.static_buffs.size(); ++bi)
			{
				const rules::StaticBuffDef& buff = card.static_buffs[bi];
				if (buff.subtype.empty())
				{
					continue;
				}
				bool any_match = false;
				for (const rules::CardDef& candidate : pack.cards)
				{
					if (candidate.type == rules::CardType::creature &&
						rules::card_has_subtype(candidate, buff.subtype))
					{
						any_match = true;
						break;
					}
				}
				if (!any_match)
				{
					add_diag_parts(out, PackDiagnosticSeverity::warning, "cards.json", card.id,
								   "static_buffs[" + std::to_string(bi) + "].subtype",
								   {"Card '", card.id, "' static_buffs subtype '", buff.subtype,
									"' matches no creature cards in the pack."});
				}
			}

			for (std::size_t mi = 0; mi < card.cost_modifiers.size(); ++mi)
			{
				const rules::CostModifierDef& mod = card.cost_modifiers[mi];
				if (!mod.subtype.empty())
				{
					bool any_match = false;
					for (const rules::CardDef& candidate : pack.cards)
					{
						if (rules::card_has_subtype(candidate, mod.subtype))
						{
							any_match = true;
							break;
						}
					}
					if (!any_match)
					{
						add_diag_parts(out, PackDiagnosticSeverity::warning, "cards.json", card.id,
									   "cost_modifiers[" + std::to_string(mi) + "].subtype",
									   {"Card '", card.id, "' cost_modifiers subtype '",
										mod.subtype, "' matches no cards in the pack."});
					}
				}
				if (!mod.scale_subtype.empty())
				{
					bool any_match = false;
					for (const rules::CardDef& candidate : pack.cards)
					{
						if (rules::card_has_subtype(candidate, mod.scale_subtype))
						{
							any_match = true;
							break;
						}
					}
					if (!any_match)
					{
						add_diag_parts(out, PackDiagnosticSeverity::warning, "cards.json", card.id,
									   "cost_modifiers[" + std::to_string(mi) + "].scale_subtype",
									   {"Card '", card.id, "' cost_modifiers scale_subtype '",
										mod.scale_subtype, "' matches no cards in the pack."});
					}
				}
			}

			if (card.is_token && !referenced_tokens.contains(card.id))
			{
				add_diag_parts(out, PackDiagnosticSeverity::warning, "cards.json", card.id,
							   "is_token",
							   {"Token card '", card.id,
								"' is never referenced by create_tokens or puzzles."});
			}

			if (is_non_vanilla_card(card) && card.rules_text.empty())
			{
				add_diag_parts(out, PackDiagnosticSeverity::warning, "cards.json", card.id,
							   "rules_text",
							   {"Non-vanilla card '", card.id, "' has empty rules_text."});
			}

			if (!pack.boosters.empty() && !card.is_token && !is_basic_land(card))
			{
				bool pullable = false;
				for (const BoosterDef& booster : pack.boosters)
				{
					for (const BoosterSlot& slot : booster.slots)
					{
						if (card_matches_booster_slot(card, slot))
						{
							pullable = true;
							break;
						}
					}
					if (pullable)
					{
						break;
					}
				}
				if (!pullable)
				{
					add_diag_parts(
						out, PackDiagnosticSeverity::warning, "cards.json", card.id, "boosters",
						{"Collectible card '", card.id, "' does not match any booster slot."});
				}
			}
		}

		// Dead-subtype lint for predicates (non-token cards) and emblem static_buffs (creatures).
		{
			const auto has_subtype_match = [&](std::string_view subtype, bool creature_only,
											   bool exclude_tokens) -> bool
			{
				for (const rules::CardDef& candidate : pack.cards)
				{
					if (creature_only && candidate.type != rules::CardType::creature)
					{
						continue;
					}
					if (exclude_tokens && candidate.is_token)
					{
						continue;
					}
					if (rules::card_has_subtype(candidate, subtype))
					{
						return true;
					}
				}
				return false;
			};
			const auto warn_dead_predicate_subtype =
				[&](const char* file, const std::string& entity_id, const std::string& field,
					const ProgressionPredicate& pred)
			{
				if (!pred.subtype.empty() && !has_subtype_match(pred.subtype, false, true))
				{
					add_diag_parts(out, PackDiagnosticSeverity::warning, file, entity_id, field,
								   {"Predicate subtype '", pred.subtype,
									"' matches no non-token cards in the pack."});
				}
			};
			const auto warn_dead_emblem_buff_subtypes =
				[&](const char* file, const std::string& entity_id,
					const rules::MatchRuleOverrides& overrides)
			{
				for (std::size_t side = 0; side < 2; ++side)
				{
					const rules::MatchSideOverrides& ov = overrides.sides[side];
					const std::string side_prefix = "sides[" + std::to_string(side) + "]";
					for (std::size_t ei = 0; ei < ov.emblems.size(); ++ei)
					{
						const rules::EmblemDef& emb = ov.emblems[ei];
						for (std::size_t bi = 0; bi < emb.static_buffs.size(); ++bi)
						{
							const std::string& subtype = emb.static_buffs[bi].subtype;
							if (!subtype.empty() && !has_subtype_match(subtype, true, false))
							{
								add_diag_parts(
									out, PackDiagnosticSeverity::warning, file, entity_id,
									side_prefix + ".emblems[" + std::to_string(ei) +
										"].static_buffs[" + std::to_string(bi) + "].subtype",
									{"Emblem static_buffs subtype '", subtype,
									 "' matches no creature cards in the pack."});
							}
						}
					}
				}
			};

			for (const AchievementDef& ach : pack.pack_achievements)
			{
				if (ach.predicate.has_value())
				{
					warn_dead_predicate_subtype("achievements.json", ach.id, "predicate.subtype",
												*ach.predicate);
				}
			}
			for (const BountyTemplateDef& tpl : pack.pack_bounties)
			{
				if (tpl.predicate.has_value())
				{
					warn_dead_predicate_subtype("bounties.json", tpl.id, "predicate.subtype",
												*tpl.predicate);
				}
			}
			for (const QuestDef& quest : pack.quests)
			{
				warn_dead_predicate_subtype("quests.json", quest.id, "objective.subtype",
											quest.objective);
			}
			for (const ClubDef& club : pack.clubs)
			{
				for (const NpcDef& npc : club.npcs)
				{
					warn_dead_emblem_buff_subtypes("clubs.json", npc.id, npc.rule_overrides);
				}
			}
			for (const PuzzleDef& puzzle : pack.puzzles)
			{
				warn_dead_emblem_buff_subtypes("puzzles.json", puzzle.id, puzzle.overrides);
			}
		}

		if (inventory == nullptr)
		{
			return;
		}

		// Optional on-disk asset inventory checks.
		if (inventory->populated || !inventory->sprite_frames.empty())
		{
			std::map<std::string, AggregatedSheetUsage> aggregated_sheet_usage;

			std::set<std::string> card_art_refs;
			std::vector<std::pair<std::string, std::string>> card_entity_refs;
			for (const rules::CardDef& card : pack.cards)
			{
				const std::string& key = !card.art.empty() ? card.art : card.id;
				if (!key.empty())
				{
					card_art_refs.insert(key);
					card_entity_refs.emplace_back(card.id, key);
				}
				if (card.back_face.has_value() && !card.back_face->art.empty())
				{
					card_art_refs.insert(card.back_face->art);
					card_entity_refs.emplace_back(card.id, card.back_face->art);
				}
			}
			check_sprite_sheet_role(out, *inventory, aggregated_sheet_usage,
									pack.art_sheets.card_art, "card_art", card_art_refs,
									card_entity_refs, true);

			std::set<std::string> portrait_refs;
			std::vector<std::pair<std::string, std::string>> npc_entity_refs;
			std::set<std::string> badge_refs;
			std::vector<std::pair<std::string, std::string>> club_entity_refs;
			for (const ClubDef& club : pack.clubs)
			{
				const std::string& badge_key = !club.badge_art.empty() ? club.badge_art : club.id;
				if (!badge_key.empty())
				{
					badge_refs.insert(badge_key);
					club_entity_refs.emplace_back(club.id, badge_key);
				}
				for (const NpcDef& npc : club.npcs)
				{
					const std::string& portrait_key = !npc.portrait.empty() ? npc.portrait : npc.id;
					if (!portrait_key.empty())
					{
						portrait_refs.insert(portrait_key);
						npc_entity_refs.emplace_back(npc.id, portrait_key);
					}
				}
			}
			if (pack.has_tutorial)
			{
				const std::string& tutor_portrait = !pack.tutorial.tutor_npc.portrait.empty()
														? pack.tutorial.tutor_npc.portrait
														: pack.tutorial.tutor_npc.id;
				if (!tutor_portrait.empty())
				{
					portrait_refs.insert(tutor_portrait);
					npc_entity_refs.emplace_back(pack.tutorial.tutor_npc.id, tutor_portrait);
				}
			}
			for (const RivalArcDef& arc : pack.rival_arcs)
			{
				const std::string& rival_portrait = !arc.portrait.empty() ? arc.portrait : arc.id;
				if (!rival_portrait.empty())
				{
					portrait_refs.insert(rival_portrait);
					npc_entity_refs.emplace_back(arc.id, rival_portrait);
				}
			}
			for (const SpireEncounterDef& enc : pack.spire_encounters)
			{
				if (!enc.portrait.empty())
				{
					portrait_refs.insert(enc.portrait);
					npc_entity_refs.emplace_back(enc.id, enc.portrait);
				}
			}
			for (const BeatSheetDef& beat : pack.beat_sheets)
			{
				for (const BeatStepDef& step : beat.steps)
				{
					if (!step.speaker_portrait.empty())
					{
						portrait_refs.insert(step.speaker_portrait);
						npc_entity_refs.emplace_back(beat.id, step.speaker_portrait);
					}
				}
			}
			for (const CosmeticDef& cosmetic : pack.cosmetics)
			{
				if (cosmetic.kind == CosmeticKind::avatar && !cosmetic.art_key.empty())
				{
					portrait_refs.insert(cosmetic.art_key);
					npc_entity_refs.emplace_back(cosmetic.id, cosmetic.art_key);
				}
			}
			if (!pack.icon.empty())
			{
				badge_refs.insert(pack.icon);
			}
			check_sprite_sheet_role(out, *inventory, aggregated_sheet_usage,
									pack.art_sheets.portraits, "portraits", portrait_refs,
									npc_entity_refs, true);
			check_sprite_sheet_role(out, *inventory, aggregated_sheet_usage, pack.art_sheets.badges,
									"badges", badge_refs, club_entity_refs, true);

			std::set<std::string> overworld_refs;
			std::vector<std::pair<std::string, std::string>> overworld_entity_refs;
			if (!pack.art_sheets.overworld.empty())
			{
				constexpr const char* archetypes[] = {"player", "npc_member", "npc_leader",
													  "npc_champion"};
				constexpr const char* dirs[] = {"down", "up", "left", "right"};
				for (const char* arch : archetypes)
				{
					for (const char* dir : dirs)
					{
						for (int step = 0; step < 2; ++step)
						{
							std::string key =
								std::string(arch) + "_" + dir + "_" + std::to_string(step);
							overworld_refs.insert(key);
							overworld_entity_refs.emplace_back(arch, std::move(key));
						}
					}
				}
				// Optional rival walk frames (fallback to standard NPC frames if absent).
				for (const char* dir : dirs)
				{
					for (int step = 0; step < 2; ++step)
					{
						overworld_refs.insert(std::string("npc_rival_") + dir + "_" +
											  std::to_string(step));
					}
				}
				constexpr const char* stations[] = {
					"station_shop",	   "station_deck",		"station_tournament",
					"station_trophy",  "station_directory", "station_limited",
					"station_puzzles", "station_bounties",	"station_skirmish",
					"station_spire"};
				for (const char* st : stations)
				{
					overworld_refs.insert(st);
					overworld_entity_refs.emplace_back(st, st);
				}
				// Optional Hub visitor frames (fallback to NPC frames if absent).
				constexpr const char* visitor_frames[] = {"visitor_club_scout",
														  "visitor_card_trader"};
				for (const char* vis : visitor_frames)
				{
					overworld_refs.insert(vis);
				}
				for (const ClubDef& club : pack.clubs)
				{
					if (club.room.has_value())
					{
						if (!club.room->floor_tile_key.empty())
						{
							overworld_refs.insert(club.room->floor_tile_key);
							overworld_entity_refs.emplace_back(club.id, club.room->floor_tile_key);
						}
						if (!club.room->table_tile_key.empty())
						{
							overworld_refs.insert(club.room->table_tile_key);
							overworld_entity_refs.emplace_back(club.id, club.room->table_tile_key);
						}
					}
					for (const ClubProp& prop : club.props)
					{
						if (!prop.sprite_key.empty())
						{
							overworld_refs.insert(prop.sprite_key);
							overworld_entity_refs.emplace_back(prop.id, prop.sprite_key);
						}
					}
				}
				for (const CosmeticDef& cosmetic : pack.cosmetics)
				{
					if (cosmetic.kind == CosmeticKind::playmat && !cosmetic.art_key.empty())
					{
						overworld_refs.insert(cosmetic.art_key);
						overworld_entity_refs.emplace_back(cosmetic.id, cosmetic.art_key);
					}
				}
				if (!pack.icon.empty())
				{
					overworld_refs.insert(pack.icon);
				}
			}
			check_sprite_sheet_role(out, *inventory, aggregated_sheet_usage,
									pack.art_sheets.overworld, "overworld", overworld_refs,
									overworld_entity_refs, true);

			if (!pack.icon.empty())
			{
				const auto badges_it = !pack.art_sheets.badges.empty()
										   ? inventory->sprite_frames.find(pack.art_sheets.badges)
										   : inventory->sprite_frames.end();
				const auto overworld_it =
					!pack.art_sheets.overworld.empty()
						? inventory->sprite_frames.find(pack.art_sheets.overworld)
						: inventory->sprite_frames.end();
				const bool has_badges_sheet = badges_it != inventory->sprite_frames.end();
				const bool has_overworld_sheet = overworld_it != inventory->sprite_frames.end();
				if (has_badges_sheet || has_overworld_sheet)
				{
					const bool found_in_badges =
						has_badges_sheet && badges_it->second.contains(pack.icon);
					const bool found_in_overworld =
						has_overworld_sheet && overworld_it->second.contains(pack.icon);
					if (!found_in_badges && !found_in_overworld)
					{
						if (has_badges_sheet)
						{
							const std::string badges_file =
								"art/" + pack.art_sheets.badges + ".json";
							std::string msg =
								"Missing sprite frame '" + pack.icon + "' in '" + badges_file + "'";
							if (has_overworld_sheet)
							{
								msg += " or 'art/" + pack.art_sheets.overworld + ".json'";
							}
							msg += ".";
							add_diag(out, PackDiagnosticSeverity::warning, badges_file, pack.id,
									 "badges", std::move(msg));
						}
						else
						{
							const std::string overworld_file =
								"art/" + pack.art_sheets.overworld + ".json";
							add_diag_parts(out, PackDiagnosticSeverity::warning, overworld_file,
										   pack.id, "overworld",
										   {"Missing sprite frame '", pack.icon, "' in '",
											overworld_file, "'."});
						}
#if !defined(__EMSCRIPTEN__)
						{
							std::set<std::string> icon_candidates;
							if (has_badges_sheet)
							{
								icon_candidates.insert(badges_it->second.begin(),
													   badges_it->second.end());
							}
							if (has_overworld_sheet)
							{
								icon_candidates.insert(overworld_it->second.begin(),
													   overworld_it->second.end());
							}
							set_last_suggestion(out, closest_in_set(pack.icon, icon_candidates));
						}
#endif
					}
				}
			}

			if (!pack.art_sheets.card_back.empty())
			{
				std::set<std::string> cb_refs = {"default"};
				std::vector<std::pair<std::string, std::string>> cb_entity_refs = {
					{pack.id, "default"}};
				for (const CosmeticDef& cosmetic : pack.cosmetics)
				{
					if (cosmetic.kind == CosmeticKind::card_back)
					{
						if (!cosmetic.art_key.empty())
						{
							cb_refs.insert(cosmetic.art_key);
							cb_entity_refs.emplace_back(cosmetic.id, cosmetic.art_key);
						}
						if (!cosmetic.id.empty())
						{
							cb_refs.insert(cosmetic.id);
						}
					}
				}
				check_sprite_sheet_role(out, *inventory, aggregated_sheet_usage,
										pack.art_sheets.card_back, "card_back", cb_refs,
										cb_entity_refs, false);
			}
			if (!pack.art_sheets.card_frames.empty())
			{
				check_sprite_sheet_role(out, *inventory, aggregated_sheet_usage,
										pack.art_sheets.card_frames, "card_frames", {}, {}, false);
			}

			emit_unused_sprite_frame_warnings(out, *inventory, aggregated_sheet_usage);
		}

		if (inventory->populated || !inventory->audio_stems.empty())
		{
			std::set<std::string> referenced_audio_stems;
			const std::tuple<const char*, std::string_view, bool> audio_fields[] = {
				{"club_bgm", pack.audio.club_bgm, true},
				{"duel_bgm", pack.audio.duel_bgm, true},
				{"boss_bgm", pack.audio.boss_bgm, false},
				{"cup_bgm", pack.audio.cup_bgm, false},
				{"puzzle_bgm", pack.audio.puzzle_bgm, false},
				{"victory_bgm", pack.audio.victory_bgm, false},
				{"spire_bgm", pack.audio.spire_bgm, false},
			};
			for (const auto& [audio_field, stem, fatal_if_missing] : audio_fields)
			{
				if (stem.empty())
				{
					continue;
				}
				referenced_audio_stems.emplace(stem);
				if (!inventory->audio_stems.contains(std::string(stem)))
				{
					add_diag_parts(out,
								   fatal_if_missing ? PackDiagnosticSeverity::error
													: PackDiagnosticSeverity::warning,
								   "audio/" + std::string(stem) + ".ogg", pack.id,
								   std::string("audio.") + audio_field,
								   {"Missing audio file 'audio/", stem,
									".ogg' referenced by audio.", audio_field, "."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(stem, inventory->audio_stems));
#endif
				}
			}
			for (const ClubDef& club : pack.clubs)
			{
				if (!club.room_bgm.empty())
				{
					referenced_audio_stems.insert(club.room_bgm);
					if (!inventory->audio_stems.contains(club.room_bgm))
					{
						add_diag_parts(out, PackDiagnosticSeverity::warning,
									   "audio/" + club.room_bgm + ".ogg", club.id, "room_bgm",
									   {"Missing audio file 'audio/", club.room_bgm,
										".ogg' referenced by club '", club.id, "'.room_bgm."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out,
											closest_in_set(club.room_bgm, inventory->audio_stems));
#endif
					}
				}
				if (!club.duel_bgm.empty())
				{
					referenced_audio_stems.insert(club.duel_bgm);
					if (!inventory->audio_stems.contains(club.duel_bgm))
					{
						add_diag_parts(out, PackDiagnosticSeverity::warning,
									   "audio/" + club.duel_bgm + ".ogg", club.id, "duel_bgm",
									   {"Missing audio file 'audio/", club.duel_bgm,
										".ogg' referenced by club '", club.id, "'.duel_bgm."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out,
											closest_in_set(club.duel_bgm, inventory->audio_stems));
#endif
					}
				}
				for (const NpcDef& npc : club.npcs)
				{
					if (!npc.duel_bgm.empty())
					{
						referenced_audio_stems.insert(npc.duel_bgm);
						if (!inventory->audio_stems.contains(npc.duel_bgm))
						{
							add_diag_parts(out, PackDiagnosticSeverity::warning,
										   "audio/" + npc.duel_bgm + ".ogg", npc.id, "duel_bgm",
										   {"Missing audio file 'audio/", npc.duel_bgm,
											".ogg' referenced by NPC '", npc.id, "'.duel_bgm."});
#if !defined(__EMSCRIPTEN__)
							set_last_suggestion(
								out, closest_in_set(npc.duel_bgm, inventory->audio_stems));
#endif
						}
					}
				}
			}
			for (const RivalArcDef& arc : pack.rival_arcs)
			{
				for (const RivalStageDef& stage : arc.stages)
				{
					if (!stage.duel_bgm.empty())
					{
						referenced_audio_stems.insert(stage.duel_bgm);
						if (!inventory->audio_stems.contains(stage.duel_bgm))
						{
							add_diag_parts(out, PackDiagnosticSeverity::warning,
										   "audio/" + stage.duel_bgm + ".ogg", stage.id, "duel_bgm",
										   {"Missing audio file 'audio/", stage.duel_bgm,
											".ogg' referenced by rival stage '", stage.id,
											"'.duel_bgm."});
#if !defined(__EMSCRIPTEN__)
							set_last_suggestion(
								out, closest_in_set(stage.duel_bgm, inventory->audio_stems));
#endif
						}
					}
				}
			}
			if (pack.has_tutorial && !pack.tutorial.tutor_npc.duel_bgm.empty())
			{
				referenced_audio_stems.insert(pack.tutorial.tutor_npc.duel_bgm);
				if (!inventory->audio_stems.contains(pack.tutorial.tutor_npc.duel_bgm))
				{
					add_diag_parts(out, PackDiagnosticSeverity::warning,
								   "audio/" + pack.tutorial.tutor_npc.duel_bgm + ".ogg",
								   pack.tutorial.tutor_npc.id, "tutor_npc.duel_bgm",
								   {"Missing audio file 'audio/", pack.tutorial.tutor_npc.duel_bgm,
									".ogg' referenced by tutorial tutor_npc.duel_bgm."});
#if !defined(__EMSCRIPTEN__)
					set_last_suggestion(out, closest_in_set(pack.tutorial.tutor_npc.duel_bgm,
															inventory->audio_stems));
#endif
				}
			}
			for (const auto& [base_stem, layer] : pack.audio.adaptive_layers)
			{
				if (!layer.tension_stem.empty())
				{
					referenced_audio_stems.insert(layer.tension_stem);
					if (!inventory->audio_stems.contains(layer.tension_stem))
					{
						add_diag_parts(out, PackDiagnosticSeverity::warning,
									   "audio/" + layer.tension_stem + ".ogg", base_stem,
									   "audio.adaptive_layers." + base_stem + ".tension_stem",
									   {"Missing audio file 'audio/", layer.tension_stem,
										".ogg' referenced by adaptive_layers '", base_stem,
										"'.tension_stem."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out,
											closest_in_set(layer.tension_stem,
														   inventory->audio_stems));
#endif
					}
				}
				if (!layer.low_life_stem.empty())
				{
					referenced_audio_stems.insert(layer.low_life_stem);
					if (!inventory->audio_stems.contains(layer.low_life_stem))
					{
						add_diag_parts(out, PackDiagnosticSeverity::warning,
									   "audio/" + layer.low_life_stem + ".ogg", base_stem,
									   "audio.adaptive_layers." + base_stem + ".low_life_stem",
									   {"Missing audio file 'audio/", layer.low_life_stem,
										".ogg' referenced by adaptive_layers '", base_stem,
										"'.low_life_stem."});
#if !defined(__EMSCRIPTEN__)
						set_last_suggestion(out,
											closest_in_set(layer.low_life_stem,
														   inventory->audio_stems));
#endif
					}
				}
			}
			for (const std::string& stem : inventory->audio_stems)
			{
				if (!referenced_audio_stems.contains(stem))
				{
					add_diag_parts(out, PackDiagnosticSeverity::warning, "audio/" + stem + ".ogg",
								   stem, "audio",
								   {"Unused audio file 'audio/", stem,
									".ogg' is not referenced by pack, clubs, NPCs, rival stages, "
									"or tutorial."});
				}
			}
		}

		for (const PackPngInfo& png : inventory->png_files)
		{
			const std::string png_file = "art/" + png.stem + ".png";
			if (png.exceeds_256_colors || png.color_count > 256)
			{
				add_diag_parts(
					out, PackDiagnosticSeverity::error, png_file, png.stem, "colors",
					{"PNG '", png_file, "' exceeds the 256-color limit",
					 (png.color_count > 0 ? (" (" + std::to_string(png.color_count) + " colors).")
										  : ".")});
			}
			else if (pack.palette.max_colors >= 2 && png.color_count > pack.palette.max_colors)
			{
				add_diag_parts(out, PackDiagnosticSeverity::warning, png_file, png.stem, "colors",
							   {"PNG '", png_file, "' has ", png.color_count,
								" colors (palette max_colors is ", pack.palette.max_colors, ")."});
			}
		}
	}
} // namespace

std::string_view to_string(PackDiagnosticSeverity severity) noexcept
{
	switch (severity)
	{
	case PackDiagnosticSeverity::warning:
		return "warning";
	case PackDiagnosticSeverity::error:
		return "error";
	}
	return "error";
}

std::string_view to_string(CosmeticKind kind) noexcept
{
	switch (kind)
	{
	case CosmeticKind::playmat:
		return "playmat";
	case CosmeticKind::card_back:
		return "card_back";
	case CosmeticKind::avatar:
		return "avatar";
	case CosmeticKind::foil_upgrade:
		return "foil_upgrade";
	}
	return "playmat";
}

CosmeticKind parse_cosmetic_kind(std::string_view text)
{
	if (text == "playmat")
		return CosmeticKind::playmat;
	if (text == "card_back")
		return CosmeticKind::card_back;
	if (text == "avatar")
		return CosmeticKind::avatar;
	if (text == "foil_upgrade")
		return CosmeticKind::foil_upgrade;
	throw std::invalid_argument("Unknown cosmetic kind '" + std::string(text) + "'.");
}

bool is_valid_slug(std::string_view slug) noexcept
{
	if (slug.empty() || slug.size() > max_slug_length)
	{
		return false;
	}
	for (const char ch : slug)
	{
		const bool lower = (ch >= 'a' && ch <= 'z');
		const bool digit = (ch >= '0' && ch <= '9');
		if (!lower && !digit && ch != '_' && ch != '-')
		{
			return false;
		}
	}
	return true;
}

bool is_basic_land(const rules::CardDef& card) noexcept
{
	if (card.type != rules::CardType::land || card.is_token || card.enters_tapped)
	{
		return false;
	}
	if (rules::card_has_subtype(card, "Nonbasic"))
	{
		return false;
	}
	return rules::card_mana_colors(card).size() == 1;
}

int max_total_deck_cards(const PackData& pack) noexcept
{
	const std::int64_t scaled = static_cast<std::int64_t>(std::max(0, pack.min_deck_size)) * 4;
	return static_cast<int>(std::clamp<std::int64_t>(scaled, 250, max_total_deck_cards_cap));
}

const rules::CardDef* find_card(const PackData& pack, std::string_view card_id) noexcept
{
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.id == card_id)
		{
			return &card;
		}
	}
	return nullptr;
}

const DeckDef* find_deck(const PackData& pack, std::string_view deck_id) noexcept
{
	for (const DeckDef& deck : pack.decks)
	{
		if (deck.id == deck_id)
		{
			return &deck;
		}
	}
	return nullptr;
}

const ClubDef* find_club(const PackData& pack, std::string_view club_id) noexcept
{
	for (const ClubDef& club : pack.clubs)
	{
		if (club.id == club_id)
		{
			return &club;
		}
	}
	return nullptr;
}

const BoosterDef* find_booster(const PackData& pack, std::string_view booster_id) noexcept
{
	for (const BoosterDef& booster : pack.boosters)
	{
		if (booster.id == booster_id)
		{
			return &booster;
		}
	}
	return nullptr;
}

const PuzzleDef* find_puzzle(const PackData& pack, std::string_view puzzle_id) noexcept
{
	for (const PuzzleDef& puzzle : pack.puzzles)
	{
		if (puzzle.id == puzzle_id)
		{
			return &puzzle;
		}
	}
	return nullptr;
}

const CosmeticDef* find_cosmetic(const PackData& pack, std::string_view cosmetic_id) noexcept
{
	for (const CosmeticDef& cosmetic : pack.cosmetics)
	{
		if (cosmetic.id == cosmetic_id)
		{
			return &cosmetic;
		}
	}
	return nullptr;
}

const LimitedCubeDef* find_limited_cube(const PackData& pack, std::string_view cube_id) noexcept
{
	for (const LimitedCubeDef& cube : pack.limited_cubes)
	{
		if (cube.id == cube_id)
		{
			return &cube;
		}
	}
	return nullptr;
}

const QuestDef* find_quest(const PackData& pack, std::string_view quest_id) noexcept
{
	for (const QuestDef& quest : pack.quests)
	{
		if (quest.id == quest_id)
		{
			return &quest;
		}
	}
	return nullptr;
}

const RivalArcDef* find_rival_arc(const PackData& pack, std::string_view rival_id) noexcept
{
	for (const RivalArcDef& arc : pack.rival_arcs)
	{
		if (arc.id == rival_id)
		{
			return &arc;
		}
	}
	return nullptr;
}

const MoodThemeDef* find_mood(const PackData& pack, std::string_view mood_id) noexcept
{
	for (const MoodThemeDef& mood : pack.palette.moods)
	{
		if (mood.id == mood_id)
		{
			return &mood;
		}
	}
	return nullptr;
}

std::optional<std::string_view> match_tutorial_hint(const TutorialDef& tutorial, rules::Phase phase,
													int turn_number, bool targeting,
													bool has_selected_hand, bool stack_nonempty,
													bool has_playable_land, bool has_castable_spell,
													bool has_attackers) noexcept
{
	for (const TutorialHintRule& rule : tutorial.hints)
	{
		if (rule.text.empty())
			continue;
		if (rule.phase.has_value() && *rule.phase != phase)
			continue;
		if (rule.min_turn.has_value() && turn_number < *rule.min_turn)
			continue;
		if (rule.max_turn.has_value() && turn_number > *rule.max_turn)
			continue;
		if (rule.targeting.has_value() && *rule.targeting != targeting)
			continue;
		if (rule.has_selected_hand.has_value() && *rule.has_selected_hand != has_selected_hand)
			continue;
		if (rule.stack_nonempty.has_value() && *rule.stack_nonempty != stack_nonempty)
			continue;
		if (rule.has_playable_land.has_value() && *rule.has_playable_land != has_playable_land)
			continue;
		if (rule.has_castable_spell.has_value() && *rule.has_castable_spell != has_castable_spell)
			continue;
		if (rule.has_attackers.has_value() && *rule.has_attackers != has_attackers)
			continue;
		return rule.text;
	}
	return std::nullopt;
}

bool card_matches_booster_slot(const rules::CardDef& card, const BoosterSlot& slot) noexcept
{
	if (card.is_token || card.rarity != slot.rarity)
	{
		return false;
	}
	if (card.type == rules::CardType::land)
	{
		if (!slot.allow_dual_lands || is_basic_land(card))
		{
			return false;
		}
		if (slot.colors.empty())
		{
			return true;
		}
		const rules::ManaColorList produced_colors = rules::card_mana_colors(card);
		for (const rules::ManaColor slot_color : slot.colors)
		{
			for (const rules::ManaColor produced : produced_colors)
			{
				if (produced == slot_color)
				{
					return true;
				}
			}
		}
		return false;
	}
	if (slot.colors.empty())
	{
		return true;
	}
	bool is_colorless = true;
	for (const int pip : card.cost.colored)
	{
		if (pip > 0)
		{
			is_colorless = false;
			break;
		}
	}
	if (is_colorless)
	{
		return slot.allow_colorless;
	}
	for (const rules::ManaColor color : slot.colors)
	{
		if (card.cost.colored[rules::color_index(color)] > 0)
		{
			return true;
		}
	}
	return false;
}

std::int64_t booster_max_duplicate_refund(const PackData& pack, const BoosterDef& booster) noexcept
{
	std::int64_t total = 0;
	for (const BoosterSlot& slot : booster.slots)
	{
		if (slot.count <= 0)
		{
			continue;
		}
		const std::int64_t unit = duplicate_refund_unit(pack, slot.rarity);
		total = saturating_add_i64(total, saturating_mul_i64(unit, slot.count));
	}
	return total;
}

std::int64_t booster_max_shard_coin_ev(const PackData& pack, const BoosterDef& booster) noexcept
{
	std::int64_t total_shards = 0;
	for (const BoosterSlot& slot : booster.slots)
	{
		if (slot.count <= 0)
		{
			continue;
		}
		const std::int64_t unit = shard_refund_unit(pack, slot.rarity);
		total_shards = saturating_add_i64(total_shards, saturating_mul_i64(unit, slot.count));
	}
	return shard_total_to_coin_ev(pack, total_shards);
}

std::int64_t booster_max_total_coin_ev(const PackData& pack, const BoosterDef& booster) noexcept
{
	return saturating_add_i64(booster_max_duplicate_refund(pack, booster),
							  booster_max_shard_coin_ev(pack, booster));
}

std::vector<std::string> expand_deck(const DeckDef& deck)
{
	std::vector<std::string> expanded;
	for (const DeckEntry& entry : deck.entries)
	{
		if (entry.count <= 0 || expanded.size() >= k_max_expanded_deck_cards)
		{
			continue;
		}
		const std::size_t remaining = k_max_expanded_deck_cards - expanded.size();
		const std::size_t take = std::min(static_cast<std::size_t>(entry.count), remaining);
		expanded.insert(expanded.end(), take, entry.card_id);
	}
	return expanded;
}

void synthesize_default_boosters(PackData& pack)
{
	if (!pack.boosters.empty())
	{
		return;
	}

	bool has_common = false;
	bool has_uncommon = false;
	bool has_rare = false;
	for (const rules::CardDef& card : pack.cards)
	{
		if (card.type == rules::CardType::land || card.is_token)
		{
			continue;
		}
		switch (card.rarity)
		{
		case rules::CardRarity::common:
			has_common = true;
			break;
		case rules::CardRarity::uncommon:
			has_uncommon = true;
			break;
		case rules::CardRarity::rare:
			has_rare = true;
			break;
		}
	}

	if (!has_common && !has_uncommon && !has_rare)
	{
		return;
	}

	BoosterDef booster;
	booster.id = "core_booster";
	booster.name = "Core Booster";
	booster.price = 100;
	booster.required_badges = 0;
	if (has_common)
	{
		const int common_count = (has_uncommon || has_rare) ? 3 : 5;
		booster.slots.push_back({rules::CardRarity::common, common_count, {}});
	}
	if (has_uncommon)
	{
		booster.slots.push_back({rules::CardRarity::uncommon, 1, {}});
	}
	if (has_rare)
	{
		booster.slots.push_back({rules::CardRarity::rare, 1, {}});
	}

	// Ensure the synthesized booster cannot yield positive Coin EV on full-playset
	// duplicates (including shard liquidation via craft->salvage) at single or 5x bulk price.
	const std::int64_t min_ev = booster_max_total_coin_ev(pack, booster);
	const std::int64_t bulk_count = static_cast<std::int64_t>(bulk_booster_discount_count);
	const std::int64_t bulk_ev = saturating_mul_i64(min_ev, bulk_count);
	constexpr std::int64_t max_int_price =
		static_cast<std::int64_t>(std::numeric_limits<int>::max());

	std::int64_t price = 100;
	if (min_ev >= price)
	{
		price = saturating_mul_i64((min_ev / 10) + 1, 10);
	}
	if (price > max_int_price)
	{
		price = max_int_price;
	}
	booster.price = static_cast<int>(price);
	while (price < max_int_price &&
		   (price <= min_ev || static_cast<std::int64_t>(booster_bulk_price(
								   booster, bulk_booster_discount_count)) <= bulk_ev))
	{
		price = std::min(max_int_price, saturating_add_i64(price, 10));
		booster.price = static_cast<int>(price);
	}

	pack.boosters.push_back(std::move(booster));
}

std::string_view closest_match(std::string_view input,
							   std::span<const std::string_view> candidates) noexcept
{
#if defined(__EMSCRIPTEN__)
	(void)input;
	(void)candidates;
	return {};
#else
	constexpr std::size_t k_max_len = 256u;
	if (input.empty() || input.size() > k_max_len || candidates.empty())
	{
		return {};
	}
	const std::size_t n = input.size();
	const std::size_t max_dist = std::clamp<std::size_t>((n / 3u) + 1u, 1u, 3u);

	std::array<std::size_t, k_max_len + 1u> row_a{};
	std::array<std::size_t, k_max_len + 1u> row_b{};
	std::array<std::size_t, k_max_len + 1u> row_c{};

	std::size_t best_dist = max_dist + 1u;
	std::string_view best{};

	for (const std::string_view cand : candidates)
	{
		if (cand.empty() || cand.size() > k_max_len)
		{
			continue;
		}
		const std::size_t m = cand.size();
		const std::size_t len_diff = (n > m) ? (n - m) : (m - n);
		if (len_diff > max_dist || len_diff >= best_dist)
		{
			continue;
		}

		std::size_t* prev2 = row_a.data();
		std::size_t* prev = row_b.data();
		std::size_t* curr = row_c.data();
		for (std::size_t j = 0u; j <= m; ++j)
		{
			prev[j] = j;
		}

		bool aborted = false;
		for (std::size_t i = 1u; i <= n; ++i)
		{
			curr[0] = i;
			std::size_t row_min = curr[0];
			const char ca = lower_ascii_char(input[i - 1u]);
			const char ca_prev = (i > 1u) ? lower_ascii_char(input[i - 2u]) : '\0';
			for (std::size_t j = 1u; j <= m; ++j)
			{
				const char cb = lower_ascii_char(cand[j - 1u]);
				const std::size_t cost = (ca == cb) ? 0u : 1u;
				std::size_t d = std::min({prev[j] + 1u, curr[j - 1u] + 1u, prev[j - 1u] + cost});
				if (i > 1u && j > 1u && ca == lower_ascii_char(cand[j - 2u]) && ca_prev == cb)
				{
					d = std::min(d, prev2[j - 2u] + 1u);
				}
				curr[j] = d;
				if (d < row_min)
				{
					row_min = d;
				}
			}
			if (row_min >= best_dist)
			{
				aborted = true;
				break;
			}
			std::size_t* tmp = prev2;
			prev2 = prev;
			prev = curr;
			curr = tmp;
		}
		if (aborted)
		{
			continue;
		}
		const std::size_t dist = prev[m];
		if (dist <= max_dist && dist < best_dist)
		{
			best_dist = dist;
			best = cand;
			if (best_dist == 0u)
			{
				return best;
			}
		}
	}
	return best;
#endif
}

std::vector<PackDiagnostic> lint_pack(const PackData& pack, const PackAssetInventory& inventory)
{
	std::vector<PackDiagnostic> diagnostics;
	collect_pack_diagnostics(pack, &inventory, true, diagnostics);
	return diagnostics;
}

void validate_pack(const PackData& pack)
{
	std::vector<PackDiagnostic> diagnostics;
	collect_pack_diagnostics(pack, nullptr, false, diagnostics);
	for (const PackDiagnostic& diag : diagnostics)
	{
		if (diag.severity == PackDiagnosticSeverity::error)
		{
			throw std::runtime_error(diag.message);
		}
	}
}
} // namespace manaclub::world
