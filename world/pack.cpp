#include "world/pack.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::world
{
	namespace
	{
		constexpr std::size_t k_max_expanded_deck_cards = 4096;

		void add_diag(
			std::vector<PackDiagnostic>& out,
			PackDiagnosticSeverity severity,
			std::string file,
			std::string entity_id,
			std::string field,
			std::string message)
		{
			out.push_back(PackDiagnostic{
				severity,
				std::move(file),
				std::move(entity_id),
				std::move(field),
				std::move(message),
			});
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

		bool is_basic_land(const rules::CardDef& card) noexcept
		{
			return card.type == rules::CardType::land && card.produces_colors.size() <= 1;
		}

		bool is_targeted_effect(rules::EffectKind kind) noexcept
		{
			switch (kind)
			{
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::tap_creature:
			case rules::EffectKind::buff_until_eot:
			case rules::EffectKind::add_plus_counters:
			case rules::EffectKind::exile_creature:
			case rules::EffectKind::counter_spell:
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::destroy_support:
			case rules::EffectKind::reanimate_creature:
			case rules::EffectKind::return_from_graveyard:
			case rules::EffectKind::fight:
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
			return !card.keywords.empty() ||
				card.effect.kind != rules::EffectKind::none ||
				!card.effects.empty() ||
				card.has_x_cost ||
				card.cycling_cost.has_value() ||
				card.flashback_cost.has_value() ||
				!card.modal_options.empty() ||
				card.additional_cost.kind != rules::AdditionalCostKind::none ||
				!card.saga_chapters.empty() ||
				!card.activated_abilities.empty() ||
				!card.static_buffs.empty() ||
				!card.triggers.empty() ||
				card.ward_cost > 0 ||
				card.is_equipment ||
				card.is_aura;
		}

		void validate_mana_cost(
			std::vector<PackDiagnostic>& out,
			const std::string& pack_id,
			const std::string& card_id,
			const std::string& field_name,
			const rules::ManaCost& cost)
		{
			if (cost.generic < 0)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"cards.json",
					card_id,
					field_name,
					"Pack '" + pack_id + "' card '" + card_id + "' '" + field_name +
						"' generic cost must be >= 0.");
			}
			for (const int colored_cost : cost.colored)
			{
				if (colored_cost < 0)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card_id,
						field_name,
						"Pack '" + pack_id + "' card '" + card_id + "' '" + field_name +
							"' colored costs must be >= 0.");
					break;
				}
			}
		}

		void validate_asset_slug(
			std::vector<PackDiagnostic>& out,
			const std::string& pack_id,
			const char* file,
			const std::string& entity_id,
			const char* field,
			std::string_view stem)
		{
			if (!stem.empty() && !is_valid_slug(stem))
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					file,
					entity_id,
					field,
					"Pack '" + pack_id + "' " + std::string(field) + " value '" +
						std::string(stem) + "' must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
						std::to_string(max_slug_length) + " chars).");
			}
		}

		void collect_effect_diagnostics(
			std::vector<PackDiagnostic>& out,
			std::set<std::string>& referenced_tokens,
			const std::string& pack_id,
			const std::string& card_id,
			const std::string& field,
			const rules::SpellEffect& effect,
			bool is_trigger,
			std::optional<rules::TriggerEvent> trigger_event,
			const std::map<std::string, const rules::CardDef*>& card_map,
			bool allow_use_x = false)
		{
			const std::string context = is_trigger
				? "Pack '" + pack_id + "' card '" + card_id + "' trigger '" +
					std::string(rules::to_string(*trigger_event)) + "'"
				: "Pack '" + pack_id + "' card '" + card_id + "'";

			const auto err = [&](std::string sub_field, std::string msg)
			{
				add_diag(out, PackDiagnosticSeverity::error, "cards.json", card_id, std::move(sub_field), std::move(msg));
			};

			if (effect.use_x && !allow_use_x)
			{
				err(
					field + ".use_x",
					context + " cannot set 'use_x=true' unless card has 'has_x_cost=true' on a cast spell effect.");
			}

			if (!is_trigger && effect.target == rules::EffectTarget::self)
			{
				err(field + ".target", context + " non-trigger spell cannot use target 'self'.");
			}
			if (is_trigger && trigger_event == rules::TriggerEvent::when_dies &&
				effect.target == rules::EffectTarget::self)
			{
				err(field + ".target", context + " cannot use target 'self'.");
			}

			if (effect.kind != rules::EffectKind::create_tokens &&
				!effect.token_card_id.empty())
			{
				err(
					field + ".token_id",
					context + " cannot specify 'token_id' unless kind is 'create_tokens'.");
			}

			if (effect.kind != rules::EffectKind::add_mana &&
				effect.mana_color.has_value())
			{
				err(
					field + ".mana_color",
					context + " cannot specify 'mana_color' unless kind is 'add_mana'.");
			}

			switch (effect.kind)
			{
			case rules::EffectKind::add_plus_counters:
				if (!effect.use_x && effect.amount < 1)
				{
					err(field + ".amount", context + " 'add_plus_counters' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					err(field + ".amount", context + " 'add_plus_counters' requires amount >= 0.");
				}
				if (effect.target == rules::EffectTarget::any)
				{
					err(field + ".target", context + " 'add_plus_counters' cannot use target 'any'.");
				}
				break;
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::deal_damage_all:
			case rules::EffectKind::draw_cards:
			case rules::EffectKind::gain_life:
			case rules::EffectKind::mill:
			case rules::EffectKind::discard_opponent:
				if (!effect.use_x && effect.amount < 1)
				{
					err(
						field + ".amount",
						context + " '" + std::string(rules::to_string(effect.kind)) +
							"' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					err(
						field + ".amount",
						context + " '" + std::string(rules::to_string(effect.kind)) +
							"' requires amount >= 0.");
				}
				break;
			case rules::EffectKind::scry:
				if (!effect.use_x && (effect.amount < 1 || effect.amount > 5))
				{
					err(field + ".amount", context + " 'scry' requires amount in [1, 5].");
				}
				if (effect.use_x && effect.amount < 0)
				{
					err(field + ".amount", context + " 'scry' requires amount >= 0.");
				}
				break;
			case rules::EffectKind::add_mana:
				if (effect.amount < 1)
				{
					err(field + ".amount", context + " 'add_mana' requires amount >= 1.");
				}
				if (!effect.mana_color.has_value())
				{
					err(field + ".mana_color", context + " 'add_mana' requires 'mana_color'.");
				}
				break;
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::destroy_support:
				if (effect.target == rules::EffectTarget::any ||
					effect.target == rules::EffectTarget::self)
				{
					err(
						field + ".target",
						context + " '" + std::string(rules::to_string(effect.kind)) +
							"' cannot use target '" +
							std::string(rules::to_string(effect.target)) + "'.");
				}
				break;
			case rules::EffectKind::reanimate_creature:
			case rules::EffectKind::return_from_graveyard:
				if (effect.target != rules::EffectTarget::default_target)
				{
					err(
						field + ".target",
						context + " '" + std::string(rules::to_string(effect.kind)) +
							"' must use default target.");
				}
				break;
			case rules::EffectKind::create_tokens:
			{
				if (!effect.use_x && effect.amount < 1)
				{
					err(field + ".amount", context + " 'create_tokens' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					err(field + ".amount", context + " 'create_tokens' requires amount >= 0.");
				}
				if (effect.amount > max_tokens_per_effect)
				{
					err(
						field + ".amount",
						context + " 'create_tokens' amount " + std::to_string(effect.amount) +
							" exceeds max_tokens_per_effect (" + std::to_string(max_tokens_per_effect) + ").");
				}
				if (effect.target != rules::EffectTarget::default_target)
				{
					err(field + ".target", context + " 'create_tokens' must use default target.");
				}
				if (effect.token_card_id.empty())
				{
					err(field + ".token_id", context + " 'create_tokens' requires non-empty 'token_id'.");
				}
				else
				{
					referenced_tokens.insert(effect.token_card_id);
					const auto found = card_map.find(effect.token_card_id);
					if (found == card_map.end())
					{
						err(
							field + ".token_id",
							context + " 'create_tokens' references unknown token_id '" +
								effect.token_card_id + "'.");
					}
					else if (!found->second->is_token || found->second->type != rules::CardType::creature)
					{
						err(
							field + ".token_id",
							context + " 'create_tokens' token_id '" +
								effect.token_card_id + "' must reference a creature card with is_token=true.");
					}
				}
				break;
			}
			case rules::EffectKind::exile_creature:
				if (effect.target == rules::EffectTarget::any ||
					effect.target == rules::EffectTarget::self)
				{
					err(
						field + ".target",
						context + " 'exile_creature' cannot use target '" +
							std::string(rules::to_string(effect.target)) + "'.");
				}
				break;
			case rules::EffectKind::counter_spell:
			case rules::EffectKind::destroy_all_creatures:
				if (effect.target != rules::EffectTarget::default_target)
				{
					err(
						field + ".target",
						context + " '" + std::string(rules::to_string(effect.kind)) +
							"' must use default target.");
				}
				break;
			case rules::EffectKind::drain_life:
				if (!effect.use_x && effect.amount < 1)
				{
					err(field + ".amount", context + " 'drain_life' requires amount >= 1.");
				}
				if (effect.use_x && effect.amount < 0)
				{
					err(field + ".amount", context + " 'drain_life' requires amount >= 0.");
				}
				break;
			case rules::EffectKind::fight:
				if (effect.target == rules::EffectTarget::any ||
					effect.target == rules::EffectTarget::self)
				{
					err(
						field + ".target",
						context + " 'fight' cannot use target '" +
							std::string(rules::to_string(effect.target)) + "'.");
				}
				break;
			case rules::EffectKind::opponent_sacrifices:
				if (effect.amount < 0)
				{
					err(field + ".amount", context + " 'opponent_sacrifices' requires amount >= 0.");
				}
				if (effect.target != rules::EffectTarget::default_target)
				{
					err(field + ".target", context + " 'opponent_sacrifices' must use default target.");
				}
				break;
			case rules::EffectKind::fetch_basic_land:
				if (effect.target != rules::EffectTarget::default_target)
				{
					err(field + ".target", context + " 'fetch_basic_land' must use default target.");
				}
				break;
			case rules::EffectKind::none:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::tap_creature:
			case rules::EffectKind::buff_until_eot:
				break;
			}
		}

		void validate_effect_list(
			std::vector<PackDiagnostic>& out,
			std::set<std::string>& referenced_tokens,
			const std::string& pack_id,
			const std::string& card_id,
			const std::string& field_label,
			const std::vector<rules::SpellEffect>& effects,
			const std::map<std::string, const rules::CardDef*>& card_map,
			bool allow_use_x)
		{
			int targeted_count = 0;
			for (std::size_t i = 0; i < effects.size(); ++i)
			{
				const rules::SpellEffect& eff = effects[i];
				collect_effect_diagnostics(
					out,
					referenced_tokens,
					pack_id,
					card_id,
					field_label + "[" + std::to_string(i) + "]",
					eff,
					false,
					std::nullopt,
					card_map,
					allow_use_x);
				if (is_targeted_effect(eff.kind))
				{
					++targeted_count;
				}
			}
			if (targeted_count > 1)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"cards.json",
					card_id,
					field_label,
					"Pack '" + pack_id + "' card '" + card_id + "' " + field_label +
						" allows at most one targeted sub-effect.");
			}
		}

		void check_sprite_sheet_usage(
			std::vector<PackDiagnostic>& out,
			const PackAssetInventory& inventory,
			const std::string& sheet_stem,
			const std::string& sheet_field,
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
				add_diag(
					out,
					PackDiagnosticSeverity::warning,
					sheet_file,
					sheet_stem,
					sheet_field,
					"Sprite sheet '" + sheet_file + "' referenced by art_sheets." +
						sheet_field + " was not found.");
				return;
			}

			const std::set<std::string>& available = found->second;
			for (const auto& [entity_id, frame_name] : entity_refs)
			{
				if (!available.contains(frame_name))
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						sheet_file,
						entity_id,
						sheet_field,
						"Missing sprite frame '" + frame_name + "' in '" + sheet_file + "'.");
				}
			}

			if (check_unused_frames)
			{
				for (const std::string& frame_name : available)
				{
					if (!referenced_frames.contains(frame_name))
					{
						add_diag(
							out,
							PackDiagnosticSeverity::warning,
							sheet_file,
							frame_name,
							sheet_field,
							"Unused sprite frame '" + frame_name + "' in '" + sheet_file + "'.");
					}
				}
			}
		}

		void collect_pack_diagnostics(
			const PackData& pack,
			const PackAssetInventory* inventory,
			bool emit_warnings,
			std::vector<PackDiagnostic>& out)
		{
			if (pack.schema_version != 1)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"schema_version",
					"Pack '" + pack.id + "' has unsupported schema_version " +
						std::to_string(pack.schema_version) + " (expected 1).");
			}
			if (pack.id.empty())
			{
				add_diag(out, PackDiagnosticSeverity::error, "pack.json", "", "id", "Pack 'id' must not be empty.");
			}
			else if (!is_valid_slug(pack.id))
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"id",
					"Pack 'id' value '" + pack.id +
						"' must be a valid ASCII slug ([a-z0-9_-]+, 1.." +
						std::to_string(max_slug_length) + " chars; '.', '..', '/', '\\', ':' forbidden).");
			}
			if (pack.display_name.empty())
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"display_name",
					"Pack '" + pack.id + "' 'display_name' must not be empty.");
			}
			if (pack.currency_name.empty())
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"currency_name",
					"Pack '" + pack.id + "' 'currency_name' must not be empty.");
			}
			if (pack.min_deck_size < 1)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"min_deck_size",
					"Pack '" + pack.id + "' 'min_deck_size' must be >= 1.");
			}
			if (pack.max_copies_per_card < 1)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"max_copies_per_card",
					"Pack '" + pack.id + "' 'max_copies_per_card' must be >= 1.");
			}
			if (pack.max_creature_slots < 1)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"max_creature_slots",
					"Pack '" + pack.id + "' 'max_creature_slots' must be >= 1.");
			}
			if (pack.max_support_slots < 1)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"max_support_slots",
					"Pack '" + pack.id + "' 'max_support_slots' must be >= 1.");
			}
			if (pack.duplicate_refund.common < 0 ||
				pack.duplicate_refund.uncommon < 0 ||
				pack.duplicate_refund.rare < 0)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"duplicate_refund",
					"Pack '" + pack.id + "' 'duplicate_refund' values must be >= 0.");
			}
			if (pack.singles_pricing.common < 1 ||
				pack.singles_pricing.uncommon < 1 ||
				pack.singles_pricing.rare < 1)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"singles_pricing",
					"Pack '" + pack.id + "' 'singles_pricing' values must be >= 1.");
			}

			// Asset stems in pack.json must be safe ASCII slugs when specified.
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.club_bgm", pack.audio.club_bgm);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.duel_bgm", pack.audio.duel_bgm);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.boss_bgm", pack.audio.boss_bgm);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.cup_bgm", pack.audio.cup_bgm);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.puzzle_bgm", pack.audio.puzzle_bgm);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "audio.victory_bgm", pack.audio.victory_bgm);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.card_art", pack.art_sheets.card_art);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.portraits", pack.art_sheets.portraits);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.badges", pack.art_sheets.badges);
			validate_asset_slug(out, pack.id, "pack.json", pack.id, "art_sheets.overworld", pack.art_sheets.overworld);

			if (pack.palette.name.empty())
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"palette.json",
					pack.id,
					"name",
					"Pack '" + pack.id + "' palette 'name' must not be empty.");
			}
			if (pack.palette.max_colors < 2 || pack.palette.max_colors > 256)
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"palette.json",
					pack.id,
					"max_colors",
					"Pack '" + pack.id + "' palette 'max_colors' must be in [2, 256].");
			}
			const std::pair<const char*, std::string_view> palette_colors[] = {
				{ "bg_hex", pack.palette.bg_hex },
				{ "panel_hex", pack.palette.panel_hex },
				{ "border_hex", pack.palette.border_hex },
				{ "accent_hex", pack.palette.accent_hex },
				{ "text_hex", pack.palette.text_hex },
			};
			for (const auto& [field, value] : palette_colors)
			{
				if (!is_valid_hex_string(value))
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"palette.json",
						pack.id,
						field,
						"Pack '" + pack.id + "' palette '" + field + "' value '" +
							std::string(value) + "' must be RRGGBB or RRGGBBAA without '#'.");
				}
			}

			std::map<std::string, const rules::CardDef*> card_map;
			for (const rules::CardDef& card : pack.cards)
			{
				if (card.id.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						"",
						"id",
						"Pack '" + pack.id + "' contains a card with empty id.");
				}
				if (card.name.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"name",
						"Pack '" + pack.id + "' card '" + card.id + "' has empty name.");
				}
				if (!card.id.empty() && !card_map.emplace(card.id, &card).second)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"id",
						"Pack '" + pack.id + "' has duplicate card id '" + card.id + "'.");
				}
				validate_asset_slug(out, pack.id, "cards.json", card.id, "art", card.art);
				if (card.single_price < -1)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"single_price",
						"Pack '" + pack.id + "' card '" + card.id +
							"' 'single_price' must be >= 0 when specified (or -1 for rarity default).");
				}
				if (card.is_token && card.type != rules::CardType::creature)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"is_token",
						"Pack '" + pack.id + "' token card '" + card.id +
							"' must have type 'creature'.");
				}
				if (card.type == rules::CardType::land)
				{
					if (!card.produces.has_value() && card.produces_colors.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							"produces",
							"Pack '" + pack.id + "' land card '" + card.id +
								"' must define 'produces' or non-empty 'produces_colors'.");
					}
				}
				else if (card.produces.has_value() || !card.produces_colors.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"produces",
						"Pack '" + pack.id + "' non-land card '" + card.id +
							"' cannot define 'produces' or 'produces_colors'.");
				}
				if (card.is_equipment && card.type != rules::CardType::artifact)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"is_equipment",
						"Pack '" + pack.id + "' card '" + card.id +
							"' sets 'is_equipment=true' but type is not 'artifact'.");
				}
				if (card.is_aura && card.type != rules::CardType::enchantment)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"is_aura",
						"Pack '" + pack.id + "' card '" + card.id +
							"' sets 'is_aura=true' but type is not 'enchantment'.");
				}
				validate_mana_cost(out, pack.id, card.id, "equip_cost", card.equip_cost);
				if (!card.equip_cost.empty() && !card.is_equipment)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"equip_cost",
						"Pack '" + pack.id + "' card '" + card.id +
							"' cannot specify 'equip_cost' unless 'is_equipment=true'.");
				}
				if ((card.grants_power != 0 || card.grants_toughness != 0 || !card.grants_keywords.empty()) &&
					!card.is_equipment && !card.is_aura)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"grants",
						"Pack '" + pack.id + "' card '" + card.id +
							"' cannot specify 'grants_power', 'grants_toughness', or 'grants_keywords' unless 'is_equipment=true' or 'is_aura=true'.");
				}
				if (card.cycling_cost.has_value())
				{
					validate_mana_cost(out, pack.id, card.id, "cycling_cost", *card.cycling_cost);
				}
				if (card.flashback_cost.has_value())
				{
					validate_mana_cost(out, pack.id, card.id, "flashback_cost", *card.flashback_cost);
					if (card.type != rules::CardType::instant &&
						card.type != rules::CardType::sorcery)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							"flashback_cost",
							"Pack '" + pack.id + "' card '" + card.id +
								"' cannot specify 'flashback_cost' unless type is 'instant' or 'sorcery'.");
					}
				}
				if (card.additional_cost.kind != rules::AdditionalCostKind::none &&
					card.additional_cost.count < 1)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"additional_cost.count",
						"Pack '" + pack.id + "' card '" + card.id +
							"' 'additional_cost.count' must be >= 1.");
				}
				if (card.ward_cost < 0)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"ward_cost",
						"Pack '" + pack.id + "' card '" + card.id +
							"' 'ward_cost' must be >= 0.");
				}
				if (card.type == rules::CardType::creature)
				{
					if (card.power < 0 || card.toughness < 1)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							"power",
							"Pack '" + pack.id + "' creature card '" + card.id +
								"' must have power >= 0 and toughness >= 1.");
					}
				}
			}

			std::set<std::string> referenced_tokens;
			for (const rules::CardDef& card : pack.cards)
			{
				if (card.effect.kind != rules::EffectKind::none && !card.effects.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"effects",
						"Pack '" + pack.id + "' card '" + card.id +
							"' cannot specify both 'effect' and 'effects'.");
				}
				collect_effect_diagnostics(
					out, referenced_tokens, pack.id, card.id, "effect",
					card.effect, false, std::nullopt, card_map, card.has_x_cost);
				validate_effect_list(
					out, referenced_tokens, pack.id, card.id, "'effects'",
					card.effects, card_map, card.has_x_cost);

				if (!card.modal_options.empty())
				{
					if (card.modal_options.size() < 2 || card.modal_options.size() > 4)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							"modal_options",
							"Pack '" + pack.id + "' card '" + card.id +
								"' 'modal_options' must contain 0 or 2..4 entries.");
					}
					if (card.effect.kind != rules::EffectKind::none || !card.effects.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							"modal_options",
							"Pack '" + pack.id + "' card '" + card.id +
								"' cannot specify 'modal_options' together with top-level 'effect' or 'effects'.");
					}
					for (std::size_t mi = 0; mi < card.modal_options.size(); ++mi)
					{
						const rules::ModalOption& opt = card.modal_options[mi];
						const std::string opt_field = "modal_options[" + std::to_string(mi) + "]";
						if (opt.label.empty())
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								opt_field + ".label",
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									opt_field + " requires non-empty 'label'.");
						}
						if (opt.effect.kind != rules::EffectKind::none && !opt.effects.empty())
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								opt_field,
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									opt_field + " cannot specify both 'effect' and 'effects'.");
						}
						if (opt.effect.kind == rules::EffectKind::none && opt.effects.empty())
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								opt_field,
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									opt_field + " must define an effect.");
						}
						collect_effect_diagnostics(
							out, referenced_tokens, pack.id, card.id, opt_field + ".effect",
							opt.effect, false, std::nullopt, card_map, card.has_x_cost);
						validate_effect_list(
							out, referenced_tokens, pack.id, card.id, opt_field,
							opt.effects, card_map, card.has_x_cost);
					}
				}

				if (!card.saga_chapters.empty())
				{
					if (card.type != rules::CardType::enchantment || card.is_aura)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							"saga_chapters",
							"Pack '" + pack.id + "' card '" + card.id +
								"' 'saga_chapters' is only allowed on non-aura enchantments.");
					}
					for (std::size_t ci = 0; ci < card.saga_chapters.size(); ++ci)
					{
						const rules::SagaChapterDef& ch = card.saga_chapters[ci];
						const std::string ch_field = "saga_chapters[" + std::to_string(ci) + "]";
						const int expected_chapter = static_cast<int>(ci) + 1;
						if (ch.chapter != expected_chapter)
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								ch_field + ".chapter",
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									ch_field + " must have contiguous chapter " +
									std::to_string(expected_chapter) + " (got " +
									std::to_string(ch.chapter) + ").");
						}
						if (ch.label.empty())
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								ch_field + ".label",
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									ch_field + " requires non-empty 'label'.");
						}
						if (ch.effect.kind != rules::EffectKind::none && !ch.effects.empty())
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								ch_field,
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									ch_field + " cannot specify both 'effect' and 'effects'.");
						}
						if (ch.effect.kind == rules::EffectKind::none && ch.effects.empty())
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								ch_field,
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									ch_field + " must define an effect.");
						}
						collect_effect_diagnostics(
							out, referenced_tokens, pack.id, card.id, ch_field + ".effect",
							ch.effect, false, std::nullopt, card_map, false);
						validate_effect_list(
							out, referenced_tokens, pack.id, card.id, ch_field,
							ch.effects, card_map, false);
					}
				}

				if (!card.activated_abilities.empty() && card.type == rules::CardType::land)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"cards.json",
						card.id,
						"activated_abilities",
						"Pack '" + pack.id + "' land card '" + card.id +
							"' cannot define 'activated_abilities'.");
				}
				for (std::size_t ai = 0; ai < card.activated_abilities.size(); ++ai)
				{
					const rules::ActivatedAbilityDef& ab = card.activated_abilities[ai];
					const std::string ab_field = "activated_abilities[" + std::to_string(ai) + "]";
					if (ab.label.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							ab_field + ".label",
							"Pack '" + pack.id + "' card '" + card.id + "' " +
								ab_field + " requires non-empty 'label'.");
					}
					if (ab.mana_cost.generic < 0)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							ab_field + ".mana_cost",
							"Pack '" + pack.id + "' card '" + card.id + "' " +
								ab_field + " generic mana_cost must be >= 0.");
					}
					for (const int col : ab.mana_cost.colored)
					{
						if (col < 0)
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								ab_field + ".mana_cost",
								"Pack '" + pack.id + "' card '" + card.id + "' " +
									ab_field + " colored mana_cost must be >= 0.");
							break;
						}
					}
					if (ab.effect.kind != rules::EffectKind::none && !ab.effects.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							ab_field,
							"Pack '" + pack.id + "' card '" + card.id + "' " +
								ab_field + " cannot specify both 'effect' and 'effects'.");
					}
					if (ab.effect.kind == rules::EffectKind::none && ab.effects.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							ab_field,
							"Pack '" + pack.id + "' card '" + card.id + "' " +
								ab_field + " must define an effect.");
					}
					collect_effect_diagnostics(
						out, referenced_tokens, pack.id, card.id, ab_field + ".effect",
						ab.effect, false, std::nullopt, card_map, false);
					// Uses is_targeted_effect() uniformly (includes EffectKind::fight).
					validate_effect_list(
						out, referenced_tokens, pack.id, card.id, ab_field,
						ab.effects, card_map, false);
				}

				if (!card.static_buffs.empty())
				{
					const bool can_have_static =
						card.type == rules::CardType::creature ||
						card.type == rules::CardType::artifact ||
						card.type == rules::CardType::enchantment;
					if (!can_have_static || card.is_equipment || card.is_aura)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"cards.json",
							card.id,
							"static_buffs",
							"Pack '" + pack.id + "' card '" + card.id +
								"' 'static_buffs' is only valid on creatures or non-aura/non-equipment supports.");
					}
					for (std::size_t bi = 0; bi < card.static_buffs.size(); ++bi)
					{
						const rules::StaticBuffDef& buff = card.static_buffs[bi];
						if (buff.power_delta == 0 && buff.toughness_delta == 0 && buff.keywords.empty())
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"cards.json",
								card.id,
								"static_buffs[" + std::to_string(bi) + "]",
								"Pack '" + pack.id + "' card '" + card.id +
									"' static_buffs[" + std::to_string(bi) +
									"] must modify power, toughness, or keywords.");
						}
					}
				}

				for (std::size_t ti = 0; ti < card.triggers.size(); ++ti)
				{
					const rules::TriggerDef& trigger = card.triggers[ti];
					collect_effect_diagnostics(
						out,
						referenced_tokens,
						pack.id,
						card.id,
						"triggers[" + std::to_string(ti) + "].effect",
						trigger.effect,
						true,
						trigger.event,
						card_map,
						false);
				}
			}

			std::set<std::string> deck_ids;
			for (const DeckDef& deck : pack.decks)
			{
				if (deck.id.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"decks.json",
						"",
						"id",
						"Pack '" + pack.id + "' contains a deck with empty id.");
				}
				if (deck.name.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"decks.json",
						deck.id,
						"name",
						"Pack '" + pack.id + "' deck '" + deck.id + "' has empty name.");
				}
				if (!deck.id.empty() && !deck_ids.insert(deck.id).second)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"decks.json",
						deck.id,
						"id",
						"Pack '" + pack.id + "' has duplicate deck id '" + deck.id + "'.");
				}

				std::map<std::string, std::int64_t> counts;
				std::int64_t total_cards = 0;
				for (const DeckEntry& entry : deck.entries)
				{
					if (entry.count < 1)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"decks.json",
							deck.id,
							"entries",
							"Pack '" + pack.id + "' deck '" + deck.id + "' card '" +
								entry.card_id + "' count must be >= 1.");
						continue;
					}
					const auto found = card_map.find(entry.card_id);
					if (found == card_map.end())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"decks.json",
							deck.id,
							"entries",
							"Pack '" + pack.id + "' deck '" + deck.id +
								"' references unknown card '" + entry.card_id + "'.");
						continue;
					}
					if (found->second->is_token)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"decks.json",
							deck.id,
							"entries",
							"Pack '" + pack.id + "' deck '" + deck.id +
								"' cannot contain token card '" + entry.card_id + "'.");
					}
					const bool basic_land = is_basic_land(*found->second);
					const std::int64_t new_count = (counts[entry.card_id] += entry.count);
					if (!basic_land && new_count > pack.max_copies_per_card)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"decks.json",
							deck.id,
							"entries",
							"Pack '" + pack.id + "' deck '" + deck.id + "' has " +
								std::to_string(new_count) + " copies of '" + entry.card_id +
								"' (max " + std::to_string(pack.max_copies_per_card) + ").");
					}
					total_cards += entry.count;
				}
				if (total_cards < pack.min_deck_size)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"decks.json",
						deck.id,
						"entries",
						"Pack '" + pack.id + "' deck '" + deck.id + "' has " +
							std::to_string(total_cards) + " cards (minimum " +
							std::to_string(pack.min_deck_size) + ").");
				}
			}

			std::set<std::string> referenced_decks;
			if (pack.starter_deck_ids.empty())
			{
				add_diag(
					out,
					PackDiagnosticSeverity::error,
					"pack.json",
					pack.id,
					"starter_decks",
					"Pack '" + pack.id + "' 'starter_decks' must not be empty.");
			}
			for (const std::string& starter_id : pack.starter_deck_ids)
			{
				referenced_decks.insert(starter_id);
				if (!deck_ids.contains(starter_id))
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"pack.json",
						pack.id,
						"starter_decks",
						"Pack '" + pack.id + "' starter_decks references unknown deck '" +
							starter_id + "'.");
				}
			}

			std::set<std::string> booster_ids;
			for (const BoosterDef& booster : pack.boosters)
			{
				if (booster.id.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"boosters.json",
						"",
						"id",
						"Pack '" + pack.id + "' contains a booster with empty id.");
				}
				if (booster.name.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"boosters.json",
						booster.id,
						"name",
						"Pack '" + pack.id + "' booster '" + booster.id + "' has empty name.");
				}
				if (booster.price < 0)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"boosters.json",
						booster.id,
						"price",
						"Pack '" + pack.id + "' booster '" + booster.id + "' price must be >= 0.");
				}
				if (booster.required_badges < 0)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"boosters.json",
						booster.id,
						"required_badges",
						"Pack '" + pack.id + "' booster '" + booster.id +
							"' required_badges must be >= 0.");
				}
				if (booster.slots.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"boosters.json",
						booster.id,
						"slots",
						"Pack '" + pack.id + "' booster '" + booster.id +
							"' must define at least one slot.");
				}
				if (!booster.id.empty() && !booster_ids.insert(booster.id).second)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"boosters.json",
						booster.id,
						"id",
						"Pack '" + pack.id + "' has duplicate booster id '" + booster.id + "'.");
				}

				for (std::size_t i = 0; i < booster.slots.size(); ++i)
				{
					const BoosterSlot& slot = booster.slots[i];
					if (slot.count < 1)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"boosters.json",
							booster.id,
							"slots[" + std::to_string(i) + "].count",
							"Pack '" + pack.id + "' booster '" + booster.id + "' slot " +
								std::to_string(i) + " count must be >= 1.");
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
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"boosters.json",
							booster.id,
							"slots[" + std::to_string(i) + "]",
							"Pack '" + pack.id + "' booster '" + booster.id + "' slot " +
								std::to_string(i) + " rarity '" +
								std::string(rules::to_string(slot.rarity)) +
								"' matches no eligible cards.");
					}
				}
			}

			std::set<std::string> club_ids;
			std::set<std::string> npc_ids;
			int earnable_regular_badges = 0;
			for (const ClubDef& club : pack.clubs)
			{
				if (club.id.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"clubs.json",
						"",
						"id",
						"Pack '" + pack.id + "' contains a club with empty id.");
				}
				if (club.name.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"clubs.json",
						club.id,
						"name",
						"Pack '" + pack.id + "' club '" + club.id + "' has empty name.");
				}
				if (club.badge_name.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"clubs.json",
						club.id,
						"badge_name",
						"Pack '" + pack.id + "' club '" + club.id + "' has empty badge_name.");
				}
				if (club.required_badges < 0)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"clubs.json",
						club.id,
						"required_badges",
						"Pack '" + pack.id + "' club '" + club.id +
							"' required_badges must be >= 0.");
				}
				if (!club.id.empty() && !club_ids.insert(club.id).second)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"clubs.json",
						club.id,
						"id",
						"Pack '" + pack.id + "' has duplicate club id '" + club.id + "'.");
				}
				validate_asset_slug(out, pack.id, "clubs.json", club.id, "badge_art", club.badge_art);
				if (!club.is_champion && !club.npcs.empty())
				{
					++earnable_regular_badges;
				}

				for (const NpcDef& npc : club.npcs)
				{
					if (npc.id.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							club.id,
							"npcs",
							"Pack '" + pack.id + "' club '" + club.id +
								"' contains an NPC with empty id.");
					}
					if (npc.name.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							npc.id,
							"name",
							"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty name.");
					}
					if (npc.title.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							npc.id,
							"title",
							"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty title.");
					}
					if (npc.greeting.empty())
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							npc.id,
							"greeting",
							"Pack '" + pack.id + "' NPC '" + npc.id + "' has empty greeting.");
					}
					if (npc.reward_currency < 0)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							npc.id,
							"reward_currency",
							"Pack '" + pack.id + "' NPC '" + npc.id +
								"' reward_currency must be >= 0.");
					}
					if (!npc.id.empty() && !npc_ids.insert(npc.id).second)
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							npc.id,
							"id",
							"Pack '" + pack.id + "' has duplicate NPC id '" + npc.id + "'.");
					}
					validate_asset_slug(out, pack.id, "clubs.json", npc.id, "portrait", npc.portrait);
					referenced_decks.insert(npc.deck_id);
					if (!deck_ids.contains(npc.deck_id))
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							npc.id,
							"deck_id",
							"Pack '" + pack.id + "' NPC '" + npc.id +
								"' references unknown deck '" + npc.deck_id + "'.");
					}
					if (!npc.reward_booster_id.empty() && !booster_ids.contains(npc.reward_booster_id))
					{
						add_diag(
							out,
							PackDiagnosticSeverity::error,
							"clubs.json",
							npc.id,
							"reward_booster_id",
							"Pack '" + pack.id + "' NPC '" + npc.id +
								"' references unknown reward_booster_id '" +
								npc.reward_booster_id + "'.");
					}
					if (!npc.rematch_deck_id.empty())
					{
						referenced_decks.insert(npc.rematch_deck_id);
						if (!deck_ids.contains(npc.rematch_deck_id))
						{
							add_diag(
								out,
								PackDiagnosticSeverity::error,
								"clubs.json",
								npc.id,
								"rematch_deck_id",
								"Pack '" + pack.id + "' NPC '" + npc.id +
									"' references unknown rematch_deck_id '" +
									npc.rematch_deck_id + "'.");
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
				try
				{
					validate_puzzle(puzzle, pack.cards);
				}
				catch (const std::exception& ex)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"puzzles.json",
						puzzle.id,
						"",
						ex.what());
				}
				if (!puzzle.id.empty() && !puzzle_ids.insert(puzzle.id).second)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						"puzzles.json",
						puzzle.id,
						"id",
						"Pack '" + pack.id + "' has duplicate puzzle id '" + puzzle.id + "'.");
				}
			}

			if (!emit_warnings)
			{
				return;
			}

			// Soft-lint pass: authoring issues that do not crash runtime loading.
			for (const ClubDef& club : pack.clubs)
			{
				if (club.npcs.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						"clubs.json",
						club.id,
						"npcs",
						"Club '" + club.id + "' has no NPCs.");
				}
				if (club.required_badges > earnable_regular_badges)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						"clubs.json",
						club.id,
						"required_badges",
						"Club '" + club.id + "' requires " + std::to_string(club.required_badges) +
							" badges, but only " + std::to_string(earnable_regular_badges) +
							" regular badges are earnable.");
				}
			}

			for (const BoosterDef& booster : pack.boosters)
			{
				if (booster.required_badges > earnable_regular_badges)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						"boosters.json",
						booster.id,
						"required_badges",
						"Booster '" + booster.id + "' requires " + std::to_string(booster.required_badges) +
							" badges, but only " + std::to_string(earnable_regular_badges) +
							" regular badges are earnable.");
				}
			}

			for (const DeckDef& deck : pack.decks)
			{
				if (!deck.id.empty() && !referenced_decks.contains(deck.id))
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						"decks.json",
						deck.id,
						"id",
						"Deck '" + deck.id + "' is orphaned (not a starter deck or NPC deck).");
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
						add_diag(
							out,
							PackDiagnosticSeverity::warning,
							"cards.json",
							card.id,
							"static_buffs[" + std::to_string(bi) + "].subtype",
							"Card '" + card.id + "' static_buffs subtype '" + buff.subtype +
								"' matches no creature cards in the pack.");
					}
				}

				if (card.is_token && !referenced_tokens.contains(card.id))
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						"cards.json",
						card.id,
						"is_token",
						"Token card '" + card.id + "' is never referenced by create_tokens or puzzles.");
				}

				if (is_non_vanilla_card(card) && card.rules_text.empty())
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						"cards.json",
						card.id,
						"rules_text",
						"Non-vanilla card '" + card.id + "' has empty rules_text.");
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
						add_diag(
							out,
							PackDiagnosticSeverity::warning,
							"cards.json",
							card.id,
							"boosters",
							"Collectible card '" + card.id + "' does not match any booster slot.");
					}
				}
			}

			if (inventory == nullptr)
			{
				return;
			}

			// Optional on-disk asset inventory checks.
			if (inventory->populated || !inventory->sprite_frames.empty())
			{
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
				}
				check_sprite_sheet_usage(
					out, *inventory, pack.art_sheets.card_art, "card_art",
					card_art_refs, card_entity_refs, true);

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
				check_sprite_sheet_usage(
					out, *inventory, pack.art_sheets.portraits, "portraits",
					portrait_refs, npc_entity_refs, true);
				check_sprite_sheet_usage(
					out, *inventory, pack.art_sheets.badges, "badges",
					badge_refs, club_entity_refs, true);

				std::set<std::string> overworld_refs;
				std::vector<std::pair<std::string, std::string>> overworld_entity_refs;
				if (!pack.art_sheets.overworld.empty())
				{
					constexpr const char* archetypes[] = {
						"player", "npc_member", "npc_leader", "npc_champion"
					};
					constexpr const char* dirs[] = { "down", "up", "left", "right" };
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
					constexpr const char* stations[] = {
						"station_shop", "station_deck", "station_tournament",
						"station_trophy", "station_directory", "station_limited",
						"station_puzzles", "station_bounties", "station_skirmish"
					};
					for (const char* st : stations)
					{
						overworld_refs.insert(st);
						overworld_entity_refs.emplace_back(st, st);
					}
				}
				check_sprite_sheet_usage(
					out, *inventory, pack.art_sheets.overworld, "overworld",
					overworld_refs, overworld_entity_refs, true);
			}

			if (inventory->populated || !inventory->audio_stems.empty())
			{
				const std::pair<const char*, std::string_view> audio_fields[] = {
					{ "club_bgm", pack.audio.club_bgm },
					{ "duel_bgm", pack.audio.duel_bgm },
					{ "boss_bgm", pack.audio.boss_bgm },
					{ "cup_bgm", pack.audio.cup_bgm },
					{ "puzzle_bgm", pack.audio.puzzle_bgm },
					{ "victory_bgm", pack.audio.victory_bgm },
				};
				for (const auto& [field, stem] : audio_fields)
				{
					if (!stem.empty() && !inventory->audio_stems.contains(std::string(stem)))
					{
						add_diag(
							out,
							PackDiagnosticSeverity::warning,
							"audio/" + std::string(stem) + ".ogg",
							pack.id,
							std::string("audio.") + field,
							"Missing audio file 'audio/" + std::string(stem) +
								".ogg' referenced by audio." + field + ".");
					}
				}
			}

			for (const PackPngInfo& png : inventory->png_files)
			{
				const std::string png_file = "art/" + png.stem + ".png";
				if (png.exceeds_256_colors || png.color_count > 256)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::error,
						png_file,
						png.stem,
						"colors",
						"PNG '" + png_file + "' exceeds the 256-color limit" +
							(png.color_count > 0
								? (" (" + std::to_string(png.color_count) + " colors).")
								: "."));
				}
				else if (pack.palette.max_colors >= 2 && png.color_count > pack.palette.max_colors)
				{
					add_diag(
						out,
						PackDiagnosticSeverity::warning,
						png_file,
						png.stem,
						"colors",
						"PNG '" + png_file + "' has " + std::to_string(png.color_count) +
							" colors (palette max_colors is " +
							std::to_string(pack.palette.max_colors) + ").");
				}
			}
		}
	}

	std::string_view to_string(PackDiagnosticSeverity severity) noexcept
	{
		switch (severity)
		{
		case PackDiagnosticSeverity::warning: return "warning";
		case PackDiagnosticSeverity::error: return "error";
		}
		return "error";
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

	int max_total_deck_cards(const PackData& pack) noexcept
	{
		const std::int64_t scaled = static_cast<std::int64_t>(std::max(0, pack.min_deck_size)) * 4;
		return static_cast<int>(std::clamp<std::int64_t>(scaled, 250, 10000));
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

	bool card_matches_booster_slot(const rules::CardDef& card, const BoosterSlot& slot) noexcept
	{
		if (card.is_token || card.rarity != slot.rarity)
		{
			return false;
		}
		if (card.type == rules::CardType::land)
		{
			if (!slot.allow_dual_lands || card.produces_colors.size() < 2)
			{
				return false;
			}
			if (slot.colors.empty())
			{
				return true;
			}
			for (const rules::ManaColor slot_color : slot.colors)
			{
				for (const rules::ManaColor produced : card.produces_colors)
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
			case rules::CardRarity::common: has_common = true; break;
			case rules::CardRarity::uncommon: has_uncommon = true; break;
			case rules::CardRarity::rare: has_rare = true; break;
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
			booster.slots.push_back({ rules::CardRarity::common, common_count, {} });
		}
		if (has_uncommon)
		{
			booster.slots.push_back({ rules::CardRarity::uncommon, 1, {} });
		}
		if (has_rare)
		{
			booster.slots.push_back({ rules::CardRarity::rare, 1, {} });
		}
		pack.boosters.push_back(std::move(booster));
	}

	std::vector<PackDiagnostic> lint_pack(
		const PackData& pack,
		const PackAssetInventory& inventory)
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
}
