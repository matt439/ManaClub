#include "game/duel_view_model.h"
#include "rules/compact_sort.h"

#include "rules/ai.h"
#include "world/modifiers.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	constexpr int log_items_per_page = 8;

	void hash_u64(std::uint64_t& h, std::uint64_t value) noexcept
	{
		h ^= value;
		h *= 1099511628211ULL;
	}

	void hash_int(std::uint64_t& h, int value) noexcept
	{
		hash_u64(h, static_cast<std::uint64_t>(static_cast<std::uint32_t>(value)));
	}

	void hash_bool(std::uint64_t& h, bool value) noexcept
	{
		hash_u64(h, value ? 1ULL : 0ULL);
	}

	void hash_float(std::uint64_t& h, float value) noexcept
	{
		hash_int(h, static_cast<int>(std::lround(value * 1000.0f)));
	}

	void hash_string(std::uint64_t& h, std::string_view text) noexcept
	{
		hash_u64(h, static_cast<std::uint64_t>(text.size()));
		for (const unsigned char ch : text)
		{
			hash_u64(h, static_cast<std::uint64_t>(ch));
		}
	}

	std::uint64_t hash_action_log_entries(const std::vector<std::string>& entries) noexcept
	{
		std::uint64_t h = 14695981039346656037ULL;
		hash_u64(h, static_cast<std::uint64_t>(entries.size()));
		for (const std::string& entry : entries)
		{
			hash_string(h, entry);
		}
		return h;
	}

	void hash_spell_effect(std::uint64_t& h, const rules::SpellEffect& eff) noexcept
	{
		hash_int(h, static_cast<int>(eff.kind));
		hash_int(h, eff.amount);
		hash_int(h, eff.power_delta);
		hash_int(h, eff.toughness_delta);
		hash_int(h, static_cast<int>(eff.target));
		hash_string(h, eff.token_card_id);
		hash_bool(h, eff.mana_color.has_value());
		if (eff.mana_color.has_value())
		{
			hash_int(h, static_cast<int>(*eff.mana_color));
		}
		hash_bool(h, eff.use_x);
		hash_bool(h, eff.enters_tapped);
		hash_bool(h, eff.haste);
		hash_bool(h, eff.sacrifice_at_end_step);
		hash_u64(h, static_cast<std::uint64_t>(eff.grants_keywords.bits));
	}

	bool contains_id(const std::vector<int>& ids, int id) noexcept
	{
		return std::find(ids.begin(), ids.end(), id) != ids.end();
	}

	bool contains_id_span(std::span<const int> ids, int id) noexcept
	{
		return std::find(ids.begin(), ids.end(), id) != ids.end();
	}

	bool contains_target(const std::vector<rules::Target>& targets,
						 const rules::Target& target) noexcept
	{
		return std::find(targets.begin(), targets.end(), target) != targets.end();
	}

	int find_slot_index(const std::vector<DuelCachedSlotData>& slots, int id) noexcept
	{
		for (std::size_t i = 0; i < slots.size(); ++i)
		{
			if (contains_id(slots[i].slot.instance_ids, id))
			{
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	std::size_t find_new_log_start(const std::vector<std::string>& prev,
								   const std::vector<std::string>& cur, bool& out_reset) noexcept
	{
		out_reset = false;
		if (prev.empty())
		{
			return 0u;
		}
		if (cur.size() < prev.size())
		{
			out_reset = true;
			return cur.size();
		}
		for (std::size_t shift = 0; shift <= prev.size(); ++shift)
		{
			const std::size_t overlap = prev.size() - shift;
			if (overlap > cur.size())
			{
				continue;
			}
			bool matched = true;
			for (std::size_t i = 0; i < overlap; ++i)
			{
				if (prev[shift + i] != cur[i])
				{
					matched = false;
					break;
				}
			}
			if (matched)
			{
				if (overlap == 0u)
				{
					out_reset = true;
					return cur.size();
				}
				return overlap;
			}
		}
		out_reset = true;
		return cur.size();
	}

	const char* trigger_tag_text(rules::TriggerEvent event) noexcept
	{
		switch (event)
		{
		case rules::TriggerEvent::when_enters:
			return "[ETB]";
		case rules::TriggerEvent::when_dies:
			return "[DIES]";
		case rules::TriggerEvent::when_attacks:
			return "[ATK]";
		case rules::TriggerEvent::when_deals_combat_damage:
			return "[HIT]";
		case rules::TriggerEvent::at_upkeep:
			return "[UPK]";
		case rules::TriggerEvent::at_end_step:
			return "[END]";
		case rules::TriggerEvent::when_cast_noncreature:
			return "[CST]";
		case rules::TriggerEvent::when_gains_life:
			return "[LFE]";
		case rules::TriggerEvent::when_any_creature_dies:
			return "[MORT]";
		case rules::TriggerEvent::when_land_enters:
			return "[LND]";
		case rules::TriggerEvent::when_other_creature_enters:
			return "[ALLY]";
		case rules::TriggerEvent::when_blocks:
			return "[BLK]";
		case rules::TriggerEvent::when_becomes_blocked:
			return "[BLKD]";
		case rules::TriggerEvent::when_cast_self:
			return "[CAST]";
		case rules::TriggerEvent::when_cast_creature:
			return "[CRTR]";
		case rules::TriggerEvent::when_leaves_battlefield:
			return "[LTB]";
		}
		return "[TRG]";
	}

	std::string effect_short_summary(const rules::SpellEffect& effect)
	{
		switch (effect.kind)
		{
		case rules::EffectKind::deal_damage:
			return "Dmg " + std::to_string(effect.amount);
		case rules::EffectKind::destroy_creature:
			return "Destroy";
		case rules::EffectKind::tap_creature:
			return "Tap";
		case rules::EffectKind::buff_until_eot:
			return "+" + std::to_string(effect.power_delta) + "/+" +
				   std::to_string(effect.toughness_delta) + " EOT";
		case rules::EffectKind::draw_cards:
			return "Draw " + std::to_string(effect.amount);
		case rules::EffectKind::gain_life:
			return "Gain " + std::to_string(effect.amount) + " life";
		case rules::EffectKind::add_plus_counters:
			return "+" + std::to_string(effect.amount) + "/+" + std::to_string(effect.amount) +
				   " ctr";
		case rules::EffectKind::create_tokens:
			return "Tokens x" + std::to_string(effect.amount);
		case rules::EffectKind::create_token_copy:
			return "Copy Token";
		case rules::EffectKind::exile_creature:
			return "Exile";
		case rules::EffectKind::counter_spell:
			return "Counter";
		case rules::EffectKind::deal_damage_all:
			return "Dmg All " + std::to_string(effect.amount);
		case rules::EffectKind::destroy_all_creatures:
			return "Wipe Board";
		case rules::EffectKind::bounce_creature:
			return "Bounce";
		case rules::EffectKind::destroy_support:
			return "Destroy Sup";
		case rules::EffectKind::scry:
			return "Scry " + std::to_string(effect.amount);
		case rules::EffectKind::mill:
			return "Mill " + std::to_string(effect.amount);
		case rules::EffectKind::discard_opponent:
			return "Opp Disc " + std::to_string(effect.amount);
		case rules::EffectKind::reanimate_creature:
			return "Reanimate";
		case rules::EffectKind::return_from_graveyard:
			return "Regrow";
		case rules::EffectKind::add_mana:
			return "+Mana " + std::to_string(effect.amount);
		case rules::EffectKind::fight:
			return "Fight";
		case rules::EffectKind::opponent_sacrifices:
			return "Opp Sac " + std::to_string(std::max(1, effect.amount));
		case rules::EffectKind::drain_life:
			return "Drain " + std::to_string(effect.amount);
		case rules::EffectKind::fetch_basic_land:
			return "Fetch Land";
		case rules::EffectKind::prevent_combat_damage:
			return "Prevent Combat Dmg";
		case rules::EffectKind::add_shield_counters:
			return "Shield +" + std::to_string(std::max(1, effect.amount));
		case rules::EffectKind::add_minus_counters:
			return "-" + std::to_string(std::max(1, effect.amount)) + "/-" +
				   std::to_string(std::max(1, effect.amount)) + " ctr";
		case rules::EffectKind::add_keyword_counter:
			return "Keyword ctr";
		case rules::EffectKind::add_stun_counters:
			return "Stun +" + std::to_string(std::max(1, effect.amount));
		case rules::EffectKind::add_charge_counters:
			return "Charge +" + std::to_string(std::max(1, effect.amount));
		case rules::EffectKind::transform_permanent:
			return "Transform";
		case rules::EffectKind::none:
			return "";
		}
		return "";
	}

	std::string format_emblem_summary(const rules::EmblemDef& emb)
	{
		std::string out =
			!emb.label.empty() ? emb.label : (!emb.id.empty() ? emb.id : std::string("Emblem"));
		std::string details;
		auto add_detail = [&details](const std::string& part)
		{
			if (part.empty())
				return;
			if (!details.empty())
				details += ", ";
			details += part;
		};
		for (const rules::StaticBuffDef& sb : emb.static_buffs)
		{
			std::string buff;
			if (sb.power_delta != 0 || sb.toughness_delta != 0)
			{
				if (sb.power_delta >= 0)
					buff.push_back('+');
				buff += std::to_string(sb.power_delta);
				buff.push_back('/');
				if (sb.toughness_delta >= 0)
					buff.push_back('+');
				buff += std::to_string(sb.toughness_delta);
			}
			if (!sb.subtype.empty())
			{
				if (!buff.empty())
					buff.push_back(' ');
				buff += sb.subtype;
			}
			if (sb.ward_delta > 0)
			{
				if (!buff.empty())
					buff.push_back(' ');
				buff += "W" + std::to_string(sb.ward_delta);
			}
			if (!sb.protection_colors.empty())
			{
				if (!buff.empty())
					buff.push_back(' ');
				buff += "PRO";
			}
			add_detail(buff);
		}
		for (const rules::TriggerDef& trg : emb.triggers)
		{
			std::string t = trigger_tag_text(trg.event);
			const std::string eff =
				!trg.effects.empty() ? effect_short_summary(trg.effects.front()) : std::string{};
			if (!eff.empty())
			{
				t += " ";
				t += eff;
			}
			add_detail(t);
		}
		if (!details.empty())
		{
			out += ": ";
			out += details;
		}
		return out;
	}

	std::string support_bonus_summary(const rules::CardDef& def)
	{
		std::string out;
		if (def.grants_power != 0 || def.grants_toughness != 0)
		{
			if (def.grants_power >= 0)
				out.push_back('+');
			out += std::to_string(def.grants_power);
			out.push_back('/');
			if (def.grants_toughness >= 0)
				out.push_back('+');
			out += std::to_string(def.grants_toughness);
		}
		auto add_kw = [&out](const char* kw)
		{
			if (!out.empty())
				out.push_back(' ');
			out += kw;
		};
		if (def.grants_keywords.has(rules::Keyword::flying))
			add_kw("FLY");
		if (def.grants_keywords.has(rules::Keyword::haste))
			add_kw("HST");
		if (def.grants_keywords.has(rules::Keyword::first_strike))
			add_kw("FST");
		if (def.grants_keywords.has(rules::Keyword::double_strike))
			add_kw("2ST");
		if (def.grants_keywords.has(rules::Keyword::vigilance))
			add_kw("VIG");
		if (def.grants_keywords.has(rules::Keyword::deathtouch))
			add_kw("DTH");
		if (def.grants_keywords.has(rules::Keyword::trample))
			add_kw("TRM");
		if (def.grants_keywords.has(rules::Keyword::lifelink))
			add_kw("LFK");
		if (def.grants_keywords.has(rules::Keyword::reach))
			add_kw("RCH");
		if (def.grants_keywords.has(rules::Keyword::menace))
			add_kw("MEN");
		if (def.grants_keywords.has(rules::Keyword::hexproof))
			add_kw("HEX");
		if (def.grants_keywords.has(rules::Keyword::indestructible))
			add_kw("IND");
		if (def.grants_keywords.has(rules::Keyword::defender))
			add_kw("DEF");
		if (def.grants_keywords.has(rules::Keyword::flash))
			add_kw("FLS");
		if (def.grants_keywords.has(rules::Keyword::prowess))
			add_kw("PRW");
		if (def.grants_keywords.has(rules::Keyword::cant_attack))
			add_kw("!ATK");
		if (def.grants_keywords.has(rules::Keyword::cant_block))
			add_kw("!BLK");
		if (!def.grants_protection_colors.empty())
		{
			std::string pro = "PRO ";
			bool first = true;
			for (std::size_t i = 0; i < rules::mana_color_count; ++i)
			{
				const auto mc = static_cast<rules::ManaColor>(i);
				if (!def.grants_protection_colors.has(mc))
					continue;
				if (!first)
					pro.push_back('/');
				pro.push_back(rules::to_char(mc));
				first = false;
			}
			add_kw(pro.c_str());
		}
		return out;
	}

	std::string format_mana_shortfall(const rules::ManaShortfall& s)
	{
		if (s.affordable || s.total_short <= 0)
		{
			return {};
		}
		std::string out;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (s.colored_short[c] <= 0)
				continue;
			if (!out.empty())
				out.push_back(' ');
			out.push_back('-');
			out += std::to_string(s.colored_short[c]);
			out.push_back(rules::to_char(static_cast<rules::ManaColor>(c)));
		}
		if (s.generic_short > 0)
		{
			if (!out.empty())
				out.push_back(' ');
			out.push_back('-');
			out += std::to_string(s.generic_short);
		}
		return out;
	}

	std::string format_cast_block_reason(rules::CastBlockReason reason,
										 const rules::ManaShortfall& shortfall,
										 const rules::CardDef* def, const rules::MatchState& match)
	{
		switch (reason)
		{
		case rules::CastBlockReason::none:
			return {};
		case rules::CastBlockReason::not_your_priority:
			return "Not your priority";
		case rules::CastBlockReason::pending_choice:
			return "Finish current choice";
		case rules::CastBlockReason::wrong_timing:
			return !match.stack.empty() ? "Wait for stack" : "Sorcery speed only";
		case rules::CastBlockReason::insufficient_additional_cost:
			if (def != nullptr &&
				def->additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature)
			{
				return "Need creature to sac";
			}
			if (def != nullptr &&
				def->additional_cost.kind == rules::AdditionalCostKind::discard_card)
			{
				return "Need card to discard";
			}
			return "Extra cost unmet";
		case rules::CastBlockReason::no_creature_slot:
			return "Board full (" + std::to_string(match.config.max_creature_slots) + "/" +
				   std::to_string(match.config.max_creature_slots) + ")";
		case rules::CastBlockReason::no_support_slot:
			return "Supports full (" + std::to_string(match.config.max_support_slots) + "/" +
				   std::to_string(match.config.max_support_slots) + ")";
		case rules::CastBlockReason::no_token_slot:
			return "No slot for tokens";
		case rules::CastBlockReason::no_legal_target:
			if (def != nullptr)
			{
				for (const auto& e : def->effects)
				{
					if (e.kind == rules::EffectKind::counter_spell)
					{
						return "No spell to counter";
					}
				}
			}
			return "No legal targets";
		case rules::CastBlockReason::insufficient_mana:
		{
			const std::string sf = format_mana_shortfall(shortfall);
			return sf.empty() ? "Insufficient mana" : ("Short: " + sf);
		}
		case rules::CastBlockReason::match_over:
			return "Match over";
		case rules::CastBlockReason::is_land:
			return "Play as land";
		case rules::CastBlockReason::no_flashback:
			return "No flashback";
		case rules::CastBlockReason::invalid_player:
		case rules::CastBlockReason::invalid_zone_index:
		case rules::CastBlockReason::unknown_card:
			return "Can't cast now";
		}
		return "Can't cast now";
	}

	bool is_harmful_effect_kind(rules::EffectKind kind) noexcept
	{
		switch (kind)
		{
		case rules::EffectKind::deal_damage:
		case rules::EffectKind::destroy_creature:
		case rules::EffectKind::exile_creature:
		case rules::EffectKind::bounce_creature:
		case rules::EffectKind::tap_creature:
		case rules::EffectKind::destroy_support:
		case rules::EffectKind::counter_spell:
		case rules::EffectKind::add_minus_counters:
		case rules::EffectKind::add_stun_counters:
			return true;
		default:
			return false;
		}
	}

	const rules::SpellEffect* pending_trigger_targeting_effect(const rules::MatchState& match,
															   int human_seat) noexcept
	{
		if (!rules::needs_trigger_target(match) ||
			match.pending_triggers.front().controller != human_seat)
		{
			return nullptr;
		}
		const rules::PendingTrigger& front = match.pending_triggers.front();
		if (rules::effect_requires_target(front.effect))
		{
			return &front.effect;
		}
		for (const rules::SpellEffect& extra : front.extra_effects)
		{
			if (rules::effect_requires_target(extra))
			{
				return &extra;
			}
		}
		return nullptr;
	}

	bool trigger_targets_support(const rules::MatchState& match, int human_seat) noexcept
	{
		const rules::SpellEffect* eff = pending_trigger_targeting_effect(match, human_seat);
		if (eff == nullptr)
		{
			return false;
		}
		if (eff->kind == rules::EffectKind::destroy_support)
		{
			return true;
		}
		if (eff->kind == rules::EffectKind::add_charge_counters &&
			eff->target == rules::EffectTarget::default_target)
		{
			return true;
		}
		if (eff->kind == rules::EffectKind::create_token_copy &&
			(eff->target == rules::EffectTarget::default_target ||
			 eff->target == rules::EffectTarget::any))
		{
			return true;
		}
		return false;
	}

	std::vector<rules::BlockAssignment>
	filter_illegal_menace_single_blocks(const rules::MatchState& match,
										const rules::CardCatalog& catalog,
										const std::vector<rules::BlockAssignment>& blocks)
	{
		std::vector<rules::BlockAssignment> filtered;
		filtered.reserve(blocks.size());
		for (const rules::BlockAssignment& b : blocks)
		{
			const rules::Permanent* atk = rules::find_permanent(match, b.attacker_id);
			if (atk != nullptr &&
				rules::effective_keywords(match, *atk, catalog).has(rules::Keyword::menace))
			{
				int blk_count = 0;
				for (const rules::BlockAssignment& other : blocks)
				{
					if (other.attacker_id == b.attacker_id)
					{
						++blk_count;
					}
				}
				if (blk_count == 1)
				{
					continue;
				}
			}
			filtered.push_back(b);
		}
		return filtered;
	}

	std::vector<DuelBoardSlotItem>
	compute_board_slots(const rules::MatchState& match, const rules::CardCatalog& catalog,
						const DuelLayoutRects& layout, int controller, int human_seat,
						std::span<const int> pending_attackers, float y)
	{
		std::vector<DuelBoardSlotItem> slots;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* base_def = catalog.find(perm.card_id);
			if (base_def == nullptr)
			{
				continue;
			}
			const rules::CardType eff_type = (perm.transformed && base_def->back_face.has_value())
												 ? base_def->back_face->type
												 : base_def->type;
			if (eff_type != rules::CardType::creature)
			{
				continue;
			}
			if (perm.is_token)
			{
				bool merged = false;
				for (DuelBoardSlotItem& slot : slots)
				{
					if (slot.is_token_stack && slot.card_id == perm.card_id)
					{
						slot.instance_ids.push_back(perm.instance_id);
						merged = true;
						break;
					}
				}
				if (!merged)
				{
					DuelBoardSlotItem slot;
					slot.is_token_stack = true;
					slot.card_id = perm.card_id;
					slot.instance_ids.push_back(perm.instance_id);
					slots.push_back(std::move(slot));
				}
			}
			else
			{
				DuelBoardSlotItem slot;
				slot.is_token_stack = false;
				slot.card_id = perm.card_id;
				slot.instance_ids.push_back(perm.instance_id);
				slots.push_back(std::move(slot));
			}
		}

		const std::vector<labrador::RectangleF> frames =
			compute_duel_slot_frames(y, match.config.max_creature_slots, layout.slot_height);
		if (slots.size() > frames.size())
		{
			slots.resize(frames.size());
		}
		for (std::size_t i = 0; i < slots.size(); ++i)
		{
			labrador::RectangleF rect = frames[i];
			bool committed_atk = false;
			bool pending_atk = false;
			for (const int perm_id : slots[i].instance_ids)
			{
				if (contains_id(match.combat.attackers, perm_id))
				{
					committed_atk = true;
					break;
				}
				if (controller == human_seat && contains_id_span(pending_attackers, perm_id))
				{
					pending_atk = true;
				}
			}
			if (committed_atk)
			{
				rect.y += (controller == human_seat) ? -6.0f : 6.0f;
			}
			else if (pending_atk)
			{
				rect.y += -3.0f;
			}
			slots[i].rect = rect;
		}
		return slots;
	}

	int representative_perm_id(const rules::MatchState& match,
							   const DuelBoardSlotItem& slot) noexcept
	{
		if (slot.instance_ids.empty())
		{
			return -1;
		}
		int best_id = slot.instance_ids.front();
		int best_score = -1;
		for (const int id : slot.instance_ids)
		{
			const rules::Permanent* perm = rules::find_permanent(match, id);
			if (perm == nullptr)
				continue;
			const int score = perm->plus_one_counters * 10 + perm->minus_one_counters * 10 +
							  perm->shield_counters * 12 + perm->stun_counters * 8 +
							  perm->charge_counters * 6 +
							  (perm->keyword_counters.empty() ? 0 : 10) + perm->temp_power * 4 +
							  perm->temp_toughness * 4 + perm->damage;
			if (score > best_score)
			{
				best_score = score;
				best_id = id;
			}
		}
		return best_id;
	}

	TokenStackVisual summarize_token_stack(const rules::MatchState& match,
										   const rules::CardCatalog& catalog,
										   std::span<const int> pending_attackers,
										   std::span<const rules::BlockAssignment> pending_blocks,
										   const DuelBoardSlotItem& slot)
	{
		TokenStackVisual vis;
		vis.total_count = static_cast<int>(slot.instance_ids.size());
		if (slot.instance_ids.empty())
		{
			return vis;
		}
		const bool use_pending = !pending_blocks.empty();
		const std::span<const rules::BlockAssignment> active_blocks =
			use_pending ? pending_blocks
						: std::span<const rules::BlockAssignment>(match.combat.blocks);

		for (const int id : slot.instance_ids)
		{
			const rules::Permanent* perm = rules::find_permanent(match, id);
			if (perm == nullptr)
				continue;
			if (!perm->tapped)
			{
				++vis.untapped_count;
				const bool has_haste =
					rules::effective_keywords(match, *perm, catalog).has(rules::Keyword::haste);
				if (!perm->summoning_sick || has_haste)
				{
					++vis.ready_count;
				}
			}
			if (contains_id(match.combat.attackers, id) || contains_id_span(pending_attackers, id))
			{
				++vis.attacking_count;
			}
			bool is_blk = false;
			bool is_blocked = contains_id(match.combat.blocked_attackers, id);
			for (const auto& b : active_blocks)
			{
				if (b.blocker_id == id)
					is_blk = true;
				if (b.attacker_id == id)
					is_blocked = true;
			}
			if (is_blk)
				++vis.blocking_count;
			if (is_blocked)
				++vis.blocked_count;
			vis.max_plus_counters = std::max(vis.max_plus_counters, perm->plus_one_counters);
			vis.max_damage = std::max(vis.max_damage, perm->damage);
		}
		vis.has_mixed_stats = false;
		if (slot.instance_ids.size() > 1u)
		{
			const rules::Permanent* first = rules::find_permanent(match, slot.instance_ids.front());
			if (first != nullptr)
			{
				for (std::size_t i = 1; i < slot.instance_ids.size(); ++i)
				{
					const rules::Permanent* p = rules::find_permanent(match, slot.instance_ids[i]);
					if (p == nullptr)
						continue;
					if (p->damage != first->damage ||
						p->plus_one_counters != first->plus_one_counters ||
						p->minus_one_counters != first->minus_one_counters ||
						p->shield_counters != first->shield_counters ||
						p->keyword_counters != first->keyword_counters ||
						p->stun_counters != first->stun_counters ||
						p->charge_counters != first->charge_counters ||
						p->temp_power != first->temp_power ||
						p->temp_toughness != first->temp_toughness)
					{
						vis.has_mixed_stats = true;
						break;
					}
				}
			}
		}
		return vis;
	}

	std::string format_token_stack_summary(const TokenStackVisual& vis)
	{
		std::string s = "x" + std::to_string(vis.total_count) + " | " +
						std::to_string(vis.ready_count) + " rdy";
		if (vis.attacking_count > 0)
		{
			s += " | " + std::to_string(vis.attacking_count) + " atk";
		}
		else if (vis.blocking_count > 0)
		{
			s += " | " + std::to_string(vis.blocking_count) + " blk";
		}
		else if (vis.untapped_count < vis.total_count)
		{
			s += " | " + std::to_string(vis.total_count - vis.untapped_count) + " tap";
		}
		return s;
	}

	std::vector<std::size_t> activatable_abilities_for(const rules::MatchState& match,
													   const rules::CardCatalog& catalog,
													   int human_seat, bool spectator_mode,
													   int perm_id)
	{
		std::vector<std::size_t> out;
		if (spectator_mode)
		{
			return out;
		}
		const rules::Permanent* perm = rules::find_permanent(match, perm_id);
		if (perm == nullptr || perm->controller != human_seat)
		{
			return out;
		}
		if (catalog.find(perm->card_id) == nullptr)
		{
			return out;
		}
		// Transformed DFCs expose their back-face abilities.
		const rules::CardDef def = rules::effective_card_def(*perm, catalog);
		out.reserve(def.activated_abilities.size());
		for (std::size_t i = 0; i < def.activated_abilities.size(); ++i)
		{
			if (rules::can_activate_ability(match, catalog, human_seat, perm_id, i))
			{
				out.push_back(i);
			}
		}
		return out;
	}

	bool has_activatable_ability_for(const rules::MatchState& match,
									 const rules::CardCatalog& catalog, int human_seat,
									 bool spectator_mode, int perm_id)
	{
		if (spectator_mode)
		{
			return false;
		}
		const rules::Permanent* perm = rules::find_permanent(match, perm_id);
		if (perm == nullptr || perm->controller != human_seat)
		{
			return false;
		}
		if (catalog.find(perm->card_id) == nullptr)
		{
			return false;
		}
		const rules::CardDef def = rules::effective_card_def(*perm, catalog);
		for (std::size_t i = 0; i < def.activated_abilities.size(); ++i)
		{
			if (rules::can_activate_ability(match, catalog, human_seat, perm_id, i))
			{
				return true;
			}
		}
		return false;
	}

	std::vector<int> eligible_stack_attackers_for(const rules::MatchState& match,
												  const rules::CardCatalog& catalog, int human_seat,
												  std::string_view card_id)
	{
		std::vector<int> eligible;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller == human_seat && perm.is_token && perm.card_id == card_id &&
				rules::can_attack(match, perm, catalog))
			{
				eligible.push_back(perm.instance_id);
			}
		}
		rules::compact_sort(
			eligible.begin(), eligible.end(),
			[&](int a, int b) noexcept
			{
				const rules::Permanent* pa = rules::find_permanent(match, a);
				const rules::Permanent* pb = rules::find_permanent(match, b);
				const int pw_a = (pa != nullptr) ? rules::effective_power(match, *pa, catalog) : 0;
				const int pw_b = (pb != nullptr) ? rules::effective_power(match, *pb, catalog) : 0;
				if (pw_a != pw_b)
					return pw_a > pw_b;
				return a < b;
			});
		return eligible;
	}

	std::string format_stack_target_line(const rules::MatchState& match,
										 const rules::CardCatalog& catalog, int human_seat,
										 const rules::StackItem& item)
	{
		std::string detail;
		if ((item.kind == rules::StackItemKind::triggered_ability ||
			 item.kind == rules::StackItemKind::activated_ability) &&
			item.source_permanent_id > 0)
		{
			detail += "Src#" + std::to_string(item.source_permanent_id);
		}

		if (item.target.kind == rules::TargetKind::player)
		{
			if (!detail.empty())
				detail += " -> ";
			detail += (item.target.id == human_seat) ? "Target: You" : "Target: Opp";
		}
		else if (item.target.kind == rules::TargetKind::permanent)
		{
			if (!detail.empty())
				detail += " -> ";
			const rules::Permanent* perm = rules::find_permanent(match, item.target.id);
			const rules::CardDef* tdef = perm != nullptr ? catalog.find(perm->card_id) : nullptr;
			detail += "Target: " +
					  (tdef != nullptr ? tdef->name : ("#" + std::to_string(item.target.id)));
		}
		else if (item.target.kind == rules::TargetKind::stack_item)
		{
			if (!detail.empty())
				detail += " -> ";
			std::string spell_name = "Spell#" + std::to_string(item.target.id);
			for (const rules::StackItem& s : match.stack)
			{
				if (s.stack_id == item.target.id)
				{
					const rules::CardDef* sdef = catalog.find(s.card_id);
					if (sdef != nullptr)
					{
						spell_name += " (" + sdef->name + ")";
					}
					break;
				}
			}
			detail += "Target: " + spell_name;
		}
		else if (item.target.kind == rules::TargetKind::graveyard_card)
		{
			if (!detail.empty())
				detail += " -> ";
			std::string gy_label = "GY#" + std::to_string(item.target.id);
			for (int p = 0; p < 2; ++p)
			{
				const auto& ps = match.players[static_cast<std::size_t>(p)];
				for (std::size_t i = 0; i < ps.graveyard_ids.size() && i < ps.graveyard.size(); ++i)
				{
					if (ps.graveyard_ids[i] == item.target.id)
					{
						const rules::CardDef* gdef = catalog.find(ps.graveyard[i]);
						gy_label = gdef != nullptr ? gdef->name : ps.graveyard[i];
						break;
					}
				}
			}
			detail += "Target: " + gy_label;
		}
		else if (item.kind == rules::StackItemKind::triggered_ability)
		{
			const std::string eff = effect_short_summary(item.trigger_effect);
			if (!eff.empty())
			{
				if (!detail.empty())
					detail += " | ";
				detail += eff;
			}
		}
		else if (item.kind == rules::StackItemKind::activated_ability)
		{
			if (item.ability_index >= 0)
			{
				const rules::CardDef* sdef = catalog.find(item.card_id);
				const std::size_t ab_idx = static_cast<std::size_t>(item.ability_index);
				std::string ab_desc;
				if (sdef != nullptr && ab_idx < sdef->activated_abilities.size())
				{
					const rules::ActivatedAbilityDef& ab = sdef->activated_abilities[ab_idx];
					ab_desc = !ab.label.empty()
								  ? ab.label
								  : (!ab.effects.empty() ? effect_short_summary(ab.effects.front())
														 : std::string{});
				}
				if (ab_desc.empty())
				{
					ab_desc = effect_short_summary(item.trigger_effect);
				}
				if (!ab_desc.empty())
				{
					if (!detail.empty())
						detail += " | ";
					detail += ab_desc;
				}
			}
			else
			{
				if (!detail.empty())
					detail += " | ";
				detail += "Equip";
			}
		}
		else
		{
			const rules::CardDef* sdef = catalog.find(item.card_id);
			if (sdef != nullptr && sdef->type != rules::CardType::creature)
			{
				if (item.chosen_mode >= 0 &&
					static_cast<std::size_t>(item.chosen_mode) < sdef->modal_options.size())
				{
					const rules::ModalOption& opt =
						sdef->modal_options[static_cast<std::size_t>(item.chosen_mode)];
					detail = !opt.label.empty()
								 ? opt.label
								 : (!opt.effects.empty() ? effect_short_summary(opt.effects.front())
														 : std::string{});
				}
				else
				{
					detail = !sdef->effects.empty() ? effect_short_summary(sdef->effects.front())
													: std::string{};
				}
			}
		}
		if (item.secondary_target.kind == rules::TargetKind::player)
		{
			if (!detail.empty())
				detail += " | ";
			detail += (item.secondary_target.id == human_seat) ? "2nd: You" : "2nd: Opp";
		}
		else if (item.secondary_target.kind == rules::TargetKind::permanent)
		{
			if (!detail.empty())
				detail += " | ";
			const rules::Permanent* perm2 = rules::find_permanent(match, item.secondary_target.id);
			const rules::CardDef* tdef2 = perm2 != nullptr ? catalog.find(perm2->card_id) : nullptr;
			detail +=
				"2nd: " +
				(tdef2 != nullptr ? tdef2->name : ("#" + std::to_string(item.secondary_target.id)));
		}
		return detail;
	}

	std::string compute_coach_hint(const rules::MatchState& match,
								   const rules::CardCatalog& catalog, int human_seat)
	{
		if (rules::match_over(match) || match.phase == rules::Phase::mulligan)
		{
			return {};
		}
		const bool human_acts =
			(rules::needs_attacker_declaration(match) && match.active_player == human_seat) ||
			(rules::needs_blocker_declaration(match) && (1 - match.active_player) == human_seat) ||
			(rules::needs_blocker_order(match) && match.active_player == human_seat) ||
			(rules::needs_cleanup_discard(match) && match.active_player == human_seat) ||
			(!rules::needs_attacker_declaration(match) &&
			 !rules::needs_blocker_declaration(match) && !rules::needs_blocker_order(match) &&
			 !rules::needs_cleanup_discard(match) && !rules::needs_scry_choice(match) &&
			 !rules::needs_forced_discard(match) &&
			 !rules::needs_forced_sacrifice(match, catalog) && !rules::needs_land_fetch(match) &&
			 !rules::needs_trigger_target(match) && match.priority_player == human_seat);
		if (!human_acts)
		{
			return {};
		}
		const rules::AiDecision dec =
			rules::choose_ai_action(match, catalog, human_seat, rules::AiDifficulty::veteran);
		if (!dec.summary.empty())
		{
			return "COACH: " + dec.summary;
		}
		if (dec.kind == rules::AiActionKind::pass)
		{
			return "COACH: Pass priority";
		}
		return {};
	}

	std::string compute_primary_button_label(const DuelViewBuildInput& input,
											 const rules::MatchState& match,
											 const DuelTargetFlow& target_flow,
											 bool human_needs_trigger)
	{
		if (input.primary_confirm_active)
			return "SURE?";
		if (rules::match_over(match))
			return "DONE";
		if (human_needs_trigger)
			return "TARGET";
		if (target_flow.state().active)
			return "CANCEL";
		if (rules::needs_attacker_declaration(match) && match.active_player == input.human_seat)
		{
			return input.pending_attackers.empty() ? "NO ATK" : "ATTACK";
		}
		if (rules::needs_blocker_declaration(match) &&
			(1 - match.active_player) == input.human_seat)
		{
			return input.pending_blocks.empty() ? "NO BLK" : "BLOCK";
		}
		if (rules::needs_blocker_order(match) && match.active_player == input.human_seat)
		{
			return "ORDER";
		}
		if (rules::needs_cleanup_discard(match) && match.active_player == input.human_seat)
		{
			return "DISCARD";
		}
		if (!match.stack.empty())
			return "RESOLVE";
		if (match.phase == rules::Phase::end && match.active_player == input.human_seat)
		{
			return "END";
		}
		return "PASS";
	}

	bool compute_primary_button_enabled(const DuelViewBuildInput& input,
										const rules::MatchState& match,
										const DuelTargetFlow& target_flow,
										bool human_needs_trigger) noexcept
	{
		if (rules::match_over(match))
			return false;
		if (human_needs_trigger)
			return false;
		if (target_flow.state().active)
			return true;
		if (match.phase == rules::Phase::mulligan)
			return false;
		if (rules::needs_attacker_declaration(match))
		{
			return match.active_player == input.human_seat;
		}
		if (rules::needs_blocker_declaration(match))
		{
			return (1 - match.active_player) == input.human_seat;
		}
		if (rules::needs_blocker_order(match))
		{
			return match.active_player == input.human_seat;
		}
		if (rules::needs_cleanup_discard(match))
		{
			return match.active_player == input.human_seat && input.selected_hand_index.has_value();
		}
		return match.priority_player == input.human_seat;
	}

	void sync_wrapped_log_cache(const DuelViewBuildInput& input, const rules::MatchState& match,
								DuelViewCache& out)
	{
		if (input.resources == nullptr || !input.sync_wrapped_log)
		{
			return;
		}
		const float cam_scale = input.camera_scale;
		const bool large_txt = input.large_text;
		const auto& entries = match.action_log;
		auto& lines = out.wrapped_log_lines;
		auto& source = out.wrapped_log_source;
		const bool format_changed = std::abs(out.wrapped_log_camera_scale - cam_scale) > 0.001f ||
									out.wrapped_log_large_text != large_txt ||
									lines.size() != source.size();
		if (format_changed)
		{
			lines.clear();
			source.clear();
			out.wrapped_log_camera_scale = cam_scale;
			out.wrapped_log_large_text = large_txt;
		}
		if (source == entries)
		{
			return;
		}

		bool log_reset = false;
		const std::size_t new_start = find_new_log_start(source, entries, log_reset);
		if (log_reset)
		{
			lines.clear();
		}
		else if (new_start < source.size())
		{
			const std::size_t shift = source.size() - new_start;
			lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(shift));
		}

		const std::size_t wrap_from = log_reset ? 0u : new_start;
		if (wrap_from < entries.size())
		{
			PagedListModalSpec spec{};
			spec.title = "ACTION LOG";
			spec.empty_text = "No actions logged yet";
			spec.close_label = "CLOSE";
			spec.item_count = entries.size();
			spec.per_page = log_items_per_page;
			spec.has_tabs = false;
			spec.rows_interactive = false;
			spec.frame_width = 260.0f;
			spec.frame_height = 396.0f;
			spec.row_height = 31.0f;
			spec.row_gap = 4.0f;
			spec.view_height = input.view_height;
			spec.safe_top = input.safe_top;
			spec.safe_bottom = input.safe_bottom;
			spec.camera_scale = cam_scale;

			const PagedListModalLayout ll = compute_paged_list_layout(spec);
			const float max_w = std::max(16.0f, ll.row_area.width - 10.0f);
			const labrador::FontHandle log_font = route_accessible_font(input.small_font);
			lines.reserve(entries.size());
			for (std::size_t i = wrap_from; i < entries.size(); ++i)
			{
				lines.push_back(
					wrap_utf8_text(*input.resources, log_font, entries[i], max_w, cam_scale));
			}
		}
		source = entries;
	}
} // namespace

std::uint64_t compute_duel_view_cache_hash(const DuelViewBuildInput& input) noexcept
{
	if (input.match == nullptr)
	{
		return 0u;
	}
	const rules::MatchState& match = *input.match;

	std::uint64_t h = 14695981039346656037ULL;
	hash_int(h, match.turn_number);
	hash_int(h, static_cast<int>(match.phase));
	hash_int(h, match.active_player);
	hash_int(h, match.priority_player);
	hash_u64(h, match.next_command_seq);
	hash_bool(h, match.winner.has_value());
	if (match.winner.has_value())
		hash_int(h, *match.winner);
	hash_bool(h, match.is_draw);
	hash_int(h, static_cast<int>(match.config.modifier));
	hash_u64(h, static_cast<std::uint64_t>(match.config.effective_modifiers().bits));
	hash_bool(h, match.config.goldfish_mode);
	hash_bool(h, match.combat.prevent_combat_damage);
	for (int s = 0; s < 2; ++s)
	{
		const auto& emblems = match.config.overrides.sides[static_cast<std::size_t>(s)].emblems;
		hash_u64(h, static_cast<std::uint64_t>(emblems.size()));
		for (const rules::EmblemDef& emb : emblems)
		{
			hash_string(h, emb.id);
			hash_string(h, emb.label);
			hash_u64(h, static_cast<std::uint64_t>(emb.static_buffs.size()));
			for (const rules::StaticBuffDef& sb : emb.static_buffs)
			{
				hash_int(h, static_cast<int>(sb.scope));
				hash_string(h, sb.subtype);
				hash_int(h, sb.power_delta);
				hash_int(h, sb.toughness_delta);
				hash_u64(h, static_cast<std::uint64_t>(sb.keywords.bits));
				hash_int(h, sb.ward_delta);
				hash_u64(h, static_cast<std::uint64_t>(sb.protection_colors.bits));
			}
			hash_u64(h, static_cast<std::uint64_t>(emb.triggers.size()));
			for (const rules::TriggerDef& trg : emb.triggers)
			{
				hash_int(h, static_cast<int>(trg.event));
				hash_u64(h, static_cast<std::uint64_t>(trg.effects.size()));
				for (const rules::SpellEffect& extra : trg.effects)
				{
					hash_spell_effect(h, extra);
				}
			}
		}
	}
	hash_bool(h, input.seat0_is_ai);
	hash_bool(h, input.seat1_is_ai);
	hash_bool(h, input.spectator_mode);
	hash_bool(h, input.spectator_paused);
	hash_int(h, input.spectator_speed);
	hash_bool(h, input.spectator_peek_hands);
	hash_bool(h, input.puzzle_mode);
	hash_bool(h, input.tutorial_mode);
	hash_bool(h, input.skirmish_mode);
	hash_bool(h, input.academy_preset != nullptr);
	hash_int(h, match.config.max_creature_slots);
	hash_int(h, match.config.max_support_slots);
	hash_int(h, match.config.max_ally_slots);

	for (int p = 0; p < 2; ++p)
	{
		const auto& ps = match.players[static_cast<std::size_t>(p)];
		hash_int(h, ps.life);
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			hash_int(h, ps.mana_pool.colored[c]);
		}
		hash_int(h, ps.mana_pool.colorless);
		hash_int(h, ps.lands_played_this_turn);
		const rules::PlayerControlState& pc = match.player_controls[static_cast<std::size_t>(p)];
		hash_u64(h, static_cast<std::uint64_t>(pc.manual_tapped_lands.size()));
		hash_u64(h, static_cast<std::uint64_t>(pc.manual_tapped_colors.size()));
		for (const rules::ManaColor mc : pc.manual_tapped_colors)
		{
			hash_int(h, static_cast<int>(mc));
		}
		hash_u64(h, static_cast<std::uint64_t>(pc.undo_stack.size()));
		hash_u64(h, static_cast<std::uint64_t>(pc.phase_stops.my_turn_stops));
		hash_u64(h, static_cast<std::uint64_t>(pc.phase_stops.opp_turn_stops));
		hash_int(h, static_cast<int>(pc.auto_pass_mode));
		hash_u64(h, static_cast<std::uint64_t>(ps.hand.size()));
		for (const std::string& cid : ps.hand)
			hash_string(h, cid);
		hash_u64(h, static_cast<std::uint64_t>(ps.library.size()));
		hash_u64(h, static_cast<std::uint64_t>(ps.graveyard.size()));
		hash_u64(h, static_cast<std::uint64_t>(ps.graveyard_ids.size()));
		if (!ps.graveyard.empty())
			hash_string(h, ps.graveyard.back());
		hash_u64(h, static_cast<std::uint64_t>(ps.exile.size()));
		hash_u64(h, static_cast<std::uint64_t>(ps.adventure_exile.size()));
		if (!ps.adventure_exile.empty())
			hash_string(h, ps.adventure_exile.back());
		hash_bool(h, ps.mulligan_kept);
		hash_int(h, ps.bottom_cards_needed);
		hash_int(h, ps.mulligans_taken);
		hash_bool(h, ps.lost_by_empty_draw);
		for (const std::string& cid : ps.adventure_exile)
			hash_string(h, cid);
	}

	hash_u64(h, static_cast<std::uint64_t>(match.battlefield.size()));
	for (const rules::Permanent& perm : match.battlefield)
	{
		hash_int(h, perm.instance_id);
		hash_string(h, perm.card_id);
		hash_int(h, perm.controller);
		hash_bool(h, perm.tapped);
		hash_bool(h, perm.summoning_sick);
		hash_bool(h, perm.is_token);
		hash_int(h, perm.damage);
		hash_int(h, perm.plus_one_counters);
		hash_int(h, perm.minus_one_counters);
		hash_int(h, perm.shield_counters);
		hash_u64(h, static_cast<std::uint64_t>(perm.keyword_counters.bits));
		hash_int(h, perm.stun_counters);
		hash_int(h, perm.charge_counters);
		hash_int(h, perm.loyalty_counters);
		hash_bool(h, perm.loyalty_activated_this_turn);
		hash_bool(h, perm.transformed);
		hash_u64(h, static_cast<std::uint64_t>(perm.temp_keywords.bits));
		hash_u64(h, static_cast<std::uint64_t>(perm.replacements.size()));
		hash_int(h, perm.temp_power);
		hash_int(h, perm.temp_toughness);
		hash_int(h, perm.attached_to);
		hash_int(h, perm.saga_lore_counters);
		hash_u64(h, static_cast<std::uint64_t>(perm.activated_mask_this_turn));
		hash_bool(h, perm.saga_final_chapter_queued);
		hash_bool(h, perm.dealt_deathtouch_damage);
		hash_bool(h, perm.sacrifice_at_end_step);
	}

	hash_u64(h, static_cast<std::uint64_t>(match.combat.attackers.size()));
	for (const int id : match.combat.attackers)
		hash_int(h, id);
	hash_u64(h, static_cast<std::uint64_t>(match.combat.attacker_ally_targets.size()));
	for (const auto& at : match.combat.attacker_ally_targets)
	{
		hash_int(h, at.attacker_id);
		hash_int(h, at.ally_perm_id);
	}
	hash_u64(h, static_cast<std::uint64_t>(match.combat.blocks.size()));
	for (const auto& b : match.combat.blocks)
	{
		hash_int(h, b.blocker_id);
		hash_int(h, b.attacker_id);
	}
	hash_u64(h, static_cast<std::uint64_t>(match.combat.blocked_attackers.size()));
	for (const int id : match.combat.blocked_attackers)
		hash_int(h, id);
	hash_bool(h, match.combat.blocker_order_declared);
	hash_bool(h, match.combat.attackers_declared);
	hash_bool(h, match.combat.blockers_declared);
	hash_u64(h, static_cast<std::uint64_t>(match.combat.dealt_first_strike.size()));
	for (const int id : match.combat.dealt_first_strike)
		hash_int(h, id);
	hash_u64(h, static_cast<std::uint64_t>(match.combat.unordered_attackers.size()));
	for (const int id : match.combat.unordered_attackers)
		hash_int(h, id);
	hash_u64(h, static_cast<std::uint64_t>(input.pending_blocker_order.size()));
	for (const int id : input.pending_blocker_order)
		hash_int(h, id);
	hash_bool(h, input.zone_viewer_show_exile);

	if (input.modals != nullptr)
	{
		const RulesHelpModalData* hm_hash = input.modals->find<RulesHelpModalData>();
		hash_int(h, hm_hash != nullptr ? hm_hash->tab : 0);
		hash_int(h, hm_hash != nullptr ? hm_hash->page : 0);
	}
	hash_u64(h, static_cast<std::uint64_t>(input.puzzle_hint_level));
	hash_bool(h, input.show_puzzle_hint);
	hash_u64(h, static_cast<std::uint64_t>(input.puzzle_undo_depth));
	hash_u64(h, input.reload_generation);
	if (input.save != nullptr)
	{
		hash_string(h, input.save->equipped_playmat_id);
		hash_string(h, input.save->equipped_card_back_id);
		hash_string(h, input.save->equipped_avatar_id);
		hash_bool(h, input.save->casual_assist);
		hash_u64(h, static_cast<std::uint64_t>(input.save->foil_card_ids.size()));
		for (const std::string& fid : input.save->foil_card_ids)
		{
			hash_string(h, fid);
		}
	}

	hash_u64(h, static_cast<std::uint64_t>(match.stack.size()));
	for (const auto& s : match.stack)
	{
		hash_int(h, s.stack_id);
		hash_string(h, s.card_id);
		hash_int(h, s.controller);
		hash_int(h, static_cast<int>(s.kind));
		hash_int(h, static_cast<int>(s.target.kind));
		hash_int(h, s.target.id);
		hash_int(h, static_cast<int>(s.secondary_target.kind));
		hash_int(h, s.secondary_target.id);
		hash_int(h, s.source_permanent_id);
		hash_int(h, s.chosen_x);
		hash_int(h, s.chosen_mode);
		hash_bool(h, s.from_flashback);
		hash_int(h, s.saga_chapter);
		hash_int(h, s.ability_index);
		hash_bool(h, s.was_kicked);
		hash_bool(h, s.from_escape);
		hash_bool(h, s.cast_back_face);
		hash_bool(h, s.is_loyalty_ability);
		hash_bool(h, s.source_transformed);
		hash_u64(h, static_cast<std::uint64_t>(s.source_keywords.bits));
	}
	hash_u64(h, static_cast<std::uint64_t>(match.pending_triggers.size()));
	for (const rules::PendingTrigger& trig : match.pending_triggers)
	{
		hash_int(h, trig.controller);
		hash_string(h, trig.source_card_id);
		hash_int(h, trig.source_permanent_id);
		hash_int(h, static_cast<int>(trig.event));
		hash_int(h, trig.saga_chapter);
		hash_spell_effect(h, trig.effect);
		hash_u64(h, static_cast<std::uint64_t>(trig.extra_effects.size()));
		for (const rules::SpellEffect& extra : trig.extra_effects)
		{
			hash_spell_effect(h, extra);
		}
	}
	hash_bool(h, match.has_pending_choice());
	if (const rules::PendingScry* scry = match.pending_scry())
	{
		hash_int(h, 1);
		hash_int(h, scry->player);
		hash_u64(h, static_cast<std::uint64_t>(scry->cards.size()));
		for (const std::string& cid : scry->cards)
		{
			hash_string(h, cid);
		}
	}
	else if (const rules::PendingDiscard* discard = match.pending_discard())
	{
		hash_int(h, 2);
		hash_int(h, discard->player);
		hash_int(h, discard->remaining);
	}
	else if (const rules::PendingSacrifice* sacrifice = match.pending_sacrifice())
	{
		hash_int(h, 3);
		hash_int(h, sacrifice->player);
		hash_int(h, sacrifice->remaining);
	}
	else if (const rules::PendingLandFetch* fetch = match.pending_land_fetch())
	{
		hash_int(h, 4);
		hash_int(h, fetch->player);
		hash_u64(h, static_cast<std::uint64_t>(fetch->available_colors.size()));
		for (const rules::ManaColor mc : fetch->available_colors)
		{
			hash_int(h, static_cast<int>(mc));
		}
	}
	else if (const rules::PendingTriggerTarget* trig_tgt = match.pending_trigger_target())
	{
		hash_int(h, 5);
		hash_int(h, trig_tgt->player);
		hash_u64(h, static_cast<std::uint64_t>(trig_tgt->trigger_index));
	}
	hash_u64(h, hash_action_log_entries(match.action_log));

	hash_bool(h, input.selected_hand_index.has_value());
	if (input.selected_hand_index.has_value())
	{
		hash_u64(h, static_cast<std::uint64_t>(*input.selected_hand_index));
	}
	hash_u64(h, static_cast<std::uint64_t>(input.pending_attackers.size()));
	for (const int id : input.pending_attackers)
		hash_int(h, id);
	hash_u64(h, static_cast<std::uint64_t>(input.pending_blocks.size()));
	for (const auto& b : input.pending_blocks)
	{
		hash_int(h, b.blocker_id);
		hash_int(h, b.attacker_id);
	}
	hash_int(h, input.selected_blocker_id);
	hash_string(h, input.selected_attacker_stack_card_id);

	hash_int(h, static_cast<int>(input.drag_kind));
	hash_u64(h, static_cast<std::uint64_t>(input.drag_hand_index));
	hash_int(h, input.drag_perm_id);
	hash_int(h, input.drag_hover_attacker_id);
	hash_bool(h, input.drag_hover_target.has_value());
	if (input.drag_hover_target.has_value())
	{
		hash_int(h, static_cast<int>(input.drag_hover_target->kind));
		hash_int(h, input.drag_hover_target->id);
	}

	if (input.target_flow != nullptr)
	{
		const PendingCastState& pc = input.target_flow->state();
		hash_bool(h, pc.active);
		hash_int(h, static_cast<int>(pc.mode));
		hash_bool(h, pc.from_graveyard);
		hash_u64(h, static_cast<std::uint64_t>(pc.zone_index));
		hash_int(h, pc.source_perm_id);
		hash_u64(h, static_cast<std::uint64_t>(pc.ability_index));
		hash_int(h, pc.chosen_mode);
		hash_int(h, pc.chosen_x);
		hash_bool(h, pc.x_confirmed);
		hash_int(h, pc.max_x);
		hash_bool(h, pc.awaiting_mode);
		hash_bool(h, pc.awaiting_x);
		hash_bool(h, pc.awaiting_sac_perm);
		hash_bool(h, pc.awaiting_discard_hand);
		hash_bool(h, pc.awaiting_target);
		hash_bool(h, pc.counter_target_mode);
		hash_bool(h, pc.graveyard_target_mode);
		hash_bool(h, pc.support_target_mode);
		hash_bool(h, pc.support_only_target_mode);
		hash_bool(h, pc.land_target_mode);
		hash_int(h, pc.preferred_support_tab);
		hash_int(h, static_cast<int>(pc.primary_target.kind));
		hash_int(h, pc.primary_target.id);
		hash_int(h, static_cast<int>(pc.secondary_target.kind));
		hash_int(h, pc.secondary_target.id);
		hash_int(h, pc.additional_cost_perm_id);
		hash_bool(h, pc.additional_cost_hand_index.has_value());
		if (pc.additional_cost_hand_index.has_value())
		{
			hash_u64(h, static_cast<std::uint64_t>(*pc.additional_cost_hand_index));
		}
	}
	hash_int(h, input.ability_picker_perm_id);
	hash_int(h, static_cast<int>(input.ability_picker_count));

	hash_bool(h, input.primary_confirm_active);
	hash_bool(h, input.toast_active);
	if (input.toast_active)
		hash_string(h, input.toast_text);
	if (input.modals != nullptr)
	{
		hash_bool(h, input.modals->peek_active());
		hash_int(h, static_cast<int>(input.modals->top_kind()));
		hash_bool(h, input.inspector_allow_foil);
		if (const InspectorModalData* insp_hash = input.modals->find<InspectorModalData>())
		{
			hash_string(h, insp_hash->card_id);
			hash_int(h, insp_hash->perm_id);
		}
	}

	hash_float(h, input.view_height);
	hash_float(h, input.safe_top);
	hash_float(h, input.safe_bottom);
	hash_bool(h, input.left_handed);
	hash_float(h, input.camera_scale);
	hash_bool(h, input.large_text);
	hash_bool(h, input.colorblind);
	hash_bool(h, input.high_contrast);
	return h;
}

void build_duel_view_cache(const DuelViewBuildInput& input, DuelViewCache& out)
{
	if (input.match == nullptr || input.catalog == nullptr || input.target_flow == nullptr)
	{
		return;
	}
	const rules::MatchState& match = *input.match;
	const rules::CardCatalog& catalog = *input.catalog;
	const DuelTargetFlow& target_flow = *input.target_flow;
	const int human_seat = (input.human_seat == 1) ? 1 : 0;
	const int opp_seat = 1 - human_seat;
	const auto human_seat_idx = static_cast<std::size_t>(human_seat);
	const auto opp_seat_idx = static_cast<std::size_t>(opp_seat);

	sync_wrapped_log_cache(input, match, out);

	out.valid = true;
	out.state_hash = compute_duel_view_cache_hash(input);
	out.layout = compute_duel_layout_rects(input.view_height, input.safe_top, input.safe_bottom,
										   input.left_handed);
	out.opp_slot_frames = compute_duel_slot_frames(
		out.layout.opp_creature_y, match.config.max_creature_slots, out.layout.slot_height);
	out.plr_slot_frames = compute_duel_slot_frames(
		out.layout.player_creature_y, match.config.max_creature_slots, out.layout.slot_height);

	out.human_needs_trigger = !input.spectator_mode && target_flow.active_mode(match, human_seat) ==
														   TargetingMode::trigger_target;
	const rules::PendingSacrifice* pending_sac = match.pending_sacrifice();
	out.human_needs_sac = !input.spectator_mode && rules::needs_forced_sacrifice(match, catalog) &&
						  pending_sac != nullptr && pending_sac->player == human_seat;
	const rules::PendingDiscard* pending_disc = match.pending_discard();
	out.human_needs_discard = !input.spectator_mode && rules::needs_forced_discard(match) &&
							  pending_disc != nullptr && pending_disc->player == human_seat;
	const rules::PendingLandFetch* pending_fetch = match.pending_land_fetch();
	out.human_needs_fetch = !input.spectator_mode && rules::needs_land_fetch(match) &&
							pending_fetch != nullptr && pending_fetch->player == human_seat;
	const rules::PendingScry* pending_scry = match.pending_scry();
	out.human_needs_scry = !input.spectator_mode && rules::needs_scry_choice(match) &&
						   pending_scry != nullptr && pending_scry->player == human_seat;

	const auto& p0 = match.players[human_seat_idx];
	const auto& p1 = match.players[opp_seat_idx];

	out.has_flashback = false;
	if (!input.spectator_mode)
	{
		for (std::size_t i = 0; i < p0.graveyard.size(); ++i)
		{
			if (rules::can_cast_flashback(match, catalog, human_seat, i))
			{
				out.has_flashback = true;
				break;
			}
		}
	}
	out.primary_confirm_active = input.primary_confirm_active;
	out.support_targeting_equip =
		(target_flow.active_mode(match, human_seat) == TargetingMode::equip_ability);

	const rules::ModifierFlags eff_mods = match.config.effective_modifiers();
	const int mod_count = eff_mods.count();
	const auto& p_emblems = match.config.overrides.sides[human_seat_idx].emblems;
	const auto& o_emblems = match.config.overrides.sides[opp_seat_idx].emblems;
	out.plr_emblem_count = static_cast<int>(p_emblems.size());
	out.opp_emblem_count = static_cast<int>(o_emblems.size());
	const int total_emblems = out.plr_emblem_count + out.opp_emblem_count;
	if (mod_count >= 2)
	{
		out.modifier_short_tag = std::to_string(mod_count) + " MODS";
	}
	else if (mod_count == 1)
	{
		out.modifier_short_tag = world::format_modifiers_short(eff_mods);
	}
	else if (total_emblems > 0)
	{
		out.modifier_short_tag =
			std::to_string(total_emblems) + (total_emblems == 1 ? " EMB" : " EMBS");
	}
	else
	{
		out.modifier_short_tag.clear();
	}

	out.active_mode_rows.clear();
	if (mod_count > 0)
	{
		for (const world::ModifierInfo& info : world::all_modifier_flags())
		{
			if (info.flag.has_value() && eff_mods.has(*info.flag))
			{
				out.active_mode_rows.emplace_back(info.short_tag,
												  info.label + ": " + info.description);
			}
		}
	}
	if (match.config.goldfish_mode)
	{
		out.active_mode_rows.emplace_back("FISH", "Goldfish: Seat 1 passes cleanly.");
	}
	for (int s = 0; s < 2; ++s)
	{
		const auto& emblems = match.config.overrides.sides[static_cast<std::size_t>(s)].emblems;
		const std::string side_tag = input.spectator_mode ? (s == 0 ? "S0 EMB" : "S1 EMB")
														  : (s == human_seat ? "YOU E" : "OPP E");
		for (const rules::EmblemDef& emb : emblems)
		{
			out.active_mode_rows.emplace_back(side_tag, format_emblem_summary(emb));
		}
	}
	out.active_mode_row_views.clear();
	out.active_mode_row_views.reserve(out.active_mode_rows.size());
	for (const auto& entry : out.active_mode_rows)
	{
		out.active_mode_row_views.push_back(
			RulesHelpRow{entry.first.c_str(), entry.second.c_str()});
	}

	auto is_foiled = [&](const std::string& cid) -> bool
	{ return input.save != nullptr && world::is_card_foiled(*input.save, cid); };

	const std::optional<std::size_t> drag_hand_idx =
		(input.drag_kind == DuelViewDragKind::hand_card && !input.spectator_mode &&
		 target_flow.hand_card_needs_drag_target(match, catalog, human_seat, input.drag_hand_index))
			? std::optional<std::size_t>(input.drag_hand_index)
			: std::nullopt;
	out.is_drag_targeting = drag_hand_idx.has_value();
	out.is_targeting = target_flow.is_targeting(match, human_seat, drag_hand_idx);
	out.legal_targets = out.is_targeting
							? target_flow.legal_targets(match, catalog, human_seat, drag_hand_idx)
							: std::vector<rules::Target>{};
	out.opp_is_legal_target =
		contains_target(out.legal_targets, rules::Target{rules::TargetKind::player, opp_seat});
	out.plr_is_legal_target =
		contains_target(out.legal_targets, rules::Target{rules::TargetKind::player, human_seat});
	out.prompt = target_flow.active_prompt_text(match, catalog, human_seat);

	out.tutorial_hint.clear();
	if (input.puzzle_mode && input.academy_preset != nullptr)
	{
		out.tutorial_hint = academy_lesson_hint_for_state(
			input.academy_preset->id, *input.academy_preset, match, catalog, out.is_targeting,
			input.selected_hand_index.has_value());
	}

	// Castability diagnostics & mana shortfall for currently selected hand card.
	out.selected_cast_block_reason = rules::CastBlockReason::none;
	out.selected_shortfall_label.clear();
	out.shortfall_pulse_colors = {};
	std::string selected_block_msg;
	if (!input.spectator_mode && input.selected_hand_index.has_value() &&
		*input.selected_hand_index < p0.hand.size() && !out.is_targeting &&
		!out.human_needs_trigger && !out.human_needs_sac && !out.human_needs_discard &&
		!out.human_needs_fetch)
	{
		const std::size_t sidx = *input.selected_hand_index;
		const rules::CardDef* sdef = catalog.find(p0.hand[sidx]);
		if (sdef != nullptr && sdef->type != rules::CardType::land)
		{
			const rules::CastBlockReason reason =
				rules::diagnose_cast_block(match, catalog, human_seat, sidx, false);
			out.selected_cast_block_reason = reason;
			if (reason != rules::CastBlockReason::none)
			{
				rules::ManaShortfall sf{};
				if (reason == rules::CastBlockReason::insufficient_mana)
				{
					sf =
						rules::compute_cast_mana_shortfall(match, catalog, human_seat, sidx, false);
					out.selected_shortfall_label = format_mana_shortfall(sf);
					bool need_any_short = false;
					for (std::size_t c = 0; c < rules::mana_color_count; ++c)
					{
						if (sf.colored_short[c] > 0)
						{
							need_any_short = true;
							break;
						}
					}
					if (need_any_short)
					{
						for (const rules::Permanent& perm : match.battlefield)
						{
							if (perm.controller != human_seat || !perm.tapped)
							{
								continue;
							}
							const rules::CardDef* ldef = catalog.find(perm.card_id);
							if (ldef == nullptr || ldef->type != rules::CardType::land)
							{
								continue;
							}
							for (std::size_t c = 0; c < rules::mana_color_count; ++c)
							{
								if (sf.colored_short[c] > 0 && !out.shortfall_pulse_colors[c] &&
									rules::card_produces_color(*ldef,
															   static_cast<rules::ManaColor>(c)))
								{
									out.shortfall_pulse_colors[c] = true;
								}
							}
						}
					}
				}
				selected_block_msg = format_cast_block_reason(reason, sf, sdef, match);
			}
		}
	}

	if (out.human_needs_trigger || out.human_needs_sac)
	{
		out.status_line = out.prompt.text;
		out.status_accent = out.prompt.is_accent;
		out.status_danger = out.prompt.is_danger;
	}
	else if (out.human_needs_discard)
	{
		const int rem = pending_disc != nullptr ? pending_disc->remaining : 1;
		out.status_line = "DISCARD " + std::to_string(rem) + " - tap hand card";
		out.status_accent = false;
		out.status_danger = true;
	}
	else if (out.human_needs_fetch)
	{
		out.status_line = "FETCH LAND: pick a color";
		out.status_accent = true;
		out.status_danger = false;
	}
	else if (rules::needs_blocker_order(match) && match.active_player == human_seat)
	{
		out.status_line = "ORDER BLOCKERS - tap #1, #2...";
		out.status_accent = true;
		out.status_danger = false;
	}
	else if (input.toast_active && !input.toast_text.empty())
	{
		out.status_line = std::string(input.toast_text);
		out.status_accent = out.is_targeting;
		out.status_danger = false;
	}
	else if (!out.prompt.text.empty())
	{
		out.status_line = out.prompt.text;
		out.status_accent = out.prompt.is_accent;
		out.status_danger = out.prompt.is_danger;
	}
	else if (!selected_block_msg.empty())
	{
		out.status_line = selected_block_msg;
		out.status_accent = false;
		out.status_danger =
			(out.selected_cast_block_reason == rules::CastBlockReason::insufficient_mana);
	}
	else if (input.spectator_mode)
	{
		if (input.spectator_paused)
		{
			out.status_line = "PAUSED - tap PLAY or STEP";
		}
		else if (input.active_ai_seat == 0)
		{
			out.status_line = "Spectating: Seat 0 thinking...";
		}
		else if (input.active_ai_seat == 1)
		{
			out.status_line = "Spectating: Seat 1 thinking...";
		}
		else
		{
			out.status_line = "Spectating AI vs AI";
		}
		out.status_accent = input.spectator_paused;
		out.status_danger = false;
	}
	else if (match.combat.prevent_combat_damage)
	{
		out.status_line = "Combat damage prevented";
		out.status_accent = true;
		out.status_danger = false;
	}
	else if (input.puzzle_mode && input.academy_preset != nullptr &&
			 match.priority_player == human_seat && !out.tutorial_hint.empty())
	{
		out.status_line = out.tutorial_hint;
		out.status_accent = true;
		out.status_danger = false;
	}
	else
	{
		out.status_line =
			(match.priority_player == human_seat) ? "Your priority" : "Opponent thinking...";
		out.status_accent = false;
		out.status_danger = false;
	}

	out.preview_blocks.clear();
	if (!input.pending_blocks.empty())
	{
		out.preview_blocks.assign(input.pending_blocks.begin(), input.pending_blocks.end());
	}
	else
	{
		out.preview_blocks = match.combat.blocks;
	}
	if (input.drag_kind == DuelViewDragKind::blocker && input.drag_perm_id >= 0 &&
		input.drag_hover_attacker_id >= 0)
	{
		out.preview_blocks.erase(
			std::remove_if(out.preview_blocks.begin(), out.preview_blocks.end(),
						   [id = input.drag_perm_id](const rules::BlockAssignment& b)
						   { return b.blocker_id == id; }),
			out.preview_blocks.end());
		out.preview_blocks.push_back(rules::BlockAssignment{
			input.drag_perm_id,
			input.drag_hover_attacker_id,
		});
	}

	// Reuse game/duel_hud.h land badge & total helpers (backed by
	// rules::compute_mana_source_totals).
	const std::vector<int> auto_tap_preview =
		target_flow.auto_tap_preview(match, catalog, human_seat, input.selected_hand_index);
	out.opp_lands = compute_duel_land_badges(match, catalog, opp_seat, human_seat, out.layout, {});
	out.plr_lands = compute_duel_land_badges(match, catalog, human_seat, human_seat, out.layout,
											 auto_tap_preview);
	for (DuelLandBadge& b : out.plr_lands)
	{
		b.shortfall_pulse =
			!b.is_colorless && out.shortfall_pulse_colors[rules::color_index(b.color)];
	}
	out.opp_land_totals = compute_duel_land_totals(match, catalog, opp_seat);
	out.plr_land_totals = compute_duel_land_totals(match, catalog, human_seat);

	// Safe pre-commit undo state & refund color preview.
	out.can_undo_safe = rules::can_undo_safely(match, human_seat);
	out.undo_kind = rules::next_undo_action_kind(match, human_seat);
	out.undo_refund_color.reset();
	const rules::PlayerControlState& c0 = match.player_controls[human_seat_idx];
	if (out.can_undo_safe)
	{
		if (!c0.undo_stack.empty())
		{
			const rules::UndoAction& top = c0.undo_stack.back();
			if (top.kind != rules::UndoActionKind::play_land && !top.colors_added.empty())
			{
				out.undo_refund_color = top.colors_added.front();
			}
		}
		else if (!c0.manual_tapped_colors.empty())
		{
			out.undo_refund_color = c0.manual_tapped_colors.back();
		}
	}

	// Shared combat outcome preview for trade badges, lethal projection, and unblocked FACE N tags.
	out.trade_badges.clear();
	out.projected_opp_delta = 0;
	out.projected_plr_delta = 0;
	out.projected_opp_life = p1.life;
	out.projected_plr_life = p0.life;
	out.projected_opp_lethal = false;
	out.projected_plr_lethal = false;
	out.face_tags.clear();
	if (match.phase == rules::Phase::combat_attackers ||
		match.phase == rules::Phase::combat_blockers)
	{
		std::vector<int> proj_attackers;
		if (match.phase == rules::Phase::combat_attackers && !input.pending_attackers.empty())
		{
			proj_attackers.assign(input.pending_attackers.begin(), input.pending_attackers.end());
		}
		else
		{
			proj_attackers = match.combat.attackers;
		}
		const std::vector<rules::BlockAssignment> empty_blocks;
		const std::vector<rules::BlockAssignment> proj_blocks =
			(match.phase == rules::Phase::combat_blockers)
				? filter_illegal_menace_single_blocks(match, catalog, out.preview_blocks)
				: empty_blocks;
		if (!proj_attackers.empty())
		{
			const auto outcomes =
				rules::preview_combat_outcomes(match, catalog, proj_attackers, proj_blocks);
			if (match.phase == rules::Phase::combat_blockers)
			{
				for (const rules::CombatOutcomePreview& pv : outcomes)
				{
					if (pv.blocker_ids.empty())
					{
						continue;
					}
					const bool kills_any = !pv.dead_blocker_ids.empty();
					const std::string atk_label = format_combat_trade_badge(
						pv.attacker_dies, kills_any, pv.trample_damage_to_player);
					if (!atk_label.empty())
					{
						const rules::Permanent* atk_perm =
							rules::find_permanent(match, pv.attacker_id);
						const bool human_atk =
							(atk_perm != nullptr && atk_perm->controller == human_seat);
						const bool is_trmp = (pv.trample_damage_to_player > 0);
						const bool is_trade = !is_trmp && pv.attacker_dies && kills_any;
						const bool is_good = (!is_trade && !is_trmp)
												 ? (human_atk ? kills_any : pv.attacker_dies)
												 : (is_trmp && human_atk);
						const bool is_danger = (!is_trade && !is_good);
						out.trade_badges.push_back(DuelCombatTradeBadge{
							pv.attacker_id,
							atk_label,
							is_danger,
							is_trade,
							is_good,
							is_trmp,
							pv.attacker_dies,
							kills_any,
							pv.trample_damage_to_player,
							pv.has_double_strike,
						});
					}
					for (const int blk_id : pv.blocker_ids)
					{
						const bool blk_dies = contains_id(pv.dead_blocker_ids, blk_id);
						const std::string blk_label =
							format_combat_trade_badge(blk_dies, pv.attacker_dies, 0);
						if (!blk_label.empty())
						{
							const rules::Permanent* blk_perm = rules::find_permanent(match, blk_id);
							const bool human_blk =
								(blk_perm != nullptr && blk_perm->controller == human_seat);
							const bool is_trade = blk_dies && pv.attacker_dies;
							const bool is_good =
								!is_trade && (human_blk ? pv.attacker_dies : blk_dies);
							const bool is_danger = !is_trade && !is_good;
							out.trade_badges.push_back(DuelCombatTradeBadge{
								blk_id,
								blk_label,
								is_danger,
								is_trade,
								is_good,
								false,
								blk_dies,
								pv.attacker_dies,
								0,
								false,
							});
						}
					}
				}
			}
			if (!match.combat.prevent_combat_damage)
			{
				const bool human_atk = (match.active_player == human_seat);
				for (const rules::CombatOutcomePreview& pv : outcomes)
				{
					const int face_dmg = pv.total_player_damage;
					if (human_atk)
					{
						out.projected_opp_delta -= face_dmg;
						out.projected_plr_delta += pv.attacker_lifelink_gain;
						out.projected_opp_delta += pv.blocker_lifelink_gain;
					}
					else
					{
						out.projected_plr_delta -= face_dmg;
						out.projected_opp_delta += pv.attacker_lifelink_gain;
						out.projected_plr_delta += pv.blocker_lifelink_gain;
					}
					if (face_dmg > 0)
					{
						out.face_tags.push_back(DuelUnblockedFaceTag{
							pv.attacker_id,
							face_dmg,
							pv.has_double_strike,
							!pv.blocker_ids.empty() && pv.trample_damage_to_player > 0,
						});
					}
				}
				out.projected_opp_life = p1.life + out.projected_opp_delta;
				out.projected_plr_life = p0.life + out.projected_plr_delta;
				out.projected_opp_lethal =
					(out.projected_opp_delta < 0 && out.projected_opp_life <= 0);
				out.projected_plr_lethal =
					(out.projected_plr_delta < 0 && out.projected_plr_life <= 0);
			}
		}
	}

	// Blocker order badges for multi-blocked attacker.
	out.blocker_order_badges.clear();
	if (rules::needs_blocker_order(match) && match.active_player == human_seat)
	{
		for (std::size_t i = 0; i < input.pending_blocker_order.size(); ++i)
		{
			out.blocker_order_badges.push_back(DuelBlockerOrderBadge{
				input.pending_blocker_order[i],
				static_cast<int>(i + 1u),
			});
		}
	}

	std::vector<std::pair<int, int>> attachment_counts;
	for (const rules::Permanent& perm : match.battlefield)
	{
		if (perm.attached_to == 0)
			continue;
		bool found_host = false;
		for (auto& kv : attachment_counts)
		{
			if (kv.first == perm.attached_to)
			{
				++kv.second;
				found_host = true;
				break;
			}
		}
		if (!found_host)
		{
			attachment_counts.emplace_back(perm.attached_to, 1);
		}
	}
	auto lookup_attached_count = [&attachment_counts](int host_id) noexcept -> int
	{
		for (const auto& kv : attachment_counts)
		{
			if (kv.first == host_id)
				return kv.second;
		}
		return 0;
	};

	const rules::Target active_primary_target = target_flow.primary_target();
	auto populate_slot_row = [&](int controller, float row_y, std::vector<DuelCachedSlotData>& dst)
	{
		dst.clear();
		const std::vector<DuelBoardSlotItem> raw = compute_board_slots(
			match, catalog, out.layout, controller, human_seat, input.pending_attackers, row_y);
		dst.reserve(raw.size());
		for (const DuelBoardSlotItem& slot : raw)
		{
			DuelCachedSlotData data;
			data.slot = slot;
			data.representative_perm_id = representative_perm_id(match, slot);
			data.attached_count = (data.representative_perm_id >= 0)
									  ? lookup_attached_count(data.representative_perm_id)
									  : 0;
			if (slot.is_token_stack)
			{
				data.token_visual = summarize_token_stack(match, catalog, input.pending_attackers,
														  input.pending_blocks, slot);
				data.stack_summary = format_token_stack_summary(data.token_visual);
			}
			else if (!input.spectator_mode && controller == human_seat &&
					 data.representative_perm_id >= 0)
			{
				data.has_activatable_ability = has_activatable_ability_for(
					match, catalog, human_seat, input.spectator_mode, data.representative_perm_id);
			}

			for (const int id : slot.instance_ids)
			{
				const rules::Permanent* p = rules::find_permanent(match, id);
				if (p == nullptr)
					continue;
				if (out.is_targeting &&
					contains_target(out.legal_targets,
									rules::Target{rules::TargetKind::permanent, id}))
				{
					data.is_target = true;
				}
				if (controller == human_seat && input.selected_blocker_id == id)
				{
					data.is_selected_blocker = true;
				}
				if ((controller == human_seat && contains_id_span(input.pending_attackers, id)) ||
					contains_id(match.combat.attackers, id))
				{
					data.is_attacking = true;
				}
				if (!input.spectator_mode && controller == human_seat &&
					rules::needs_attacker_declaration(match) && match.active_player == human_seat &&
					rules::can_attack(match, *p, catalog))
				{
					data.is_can_attack = true;
				}
				if (controller == human_seat)
				{
					for (const auto& b : input.pending_blocks)
					{
						if (b.blocker_id == id)
							data.is_blocking = true;
					}
					for (const auto& b : match.combat.blocks)
					{
						if (b.blocker_id == id)
							data.is_blocking = true;
					}
				}
			}
			data.is_selected_stack = controller == human_seat && slot.is_token_stack &&
									 rules::needs_attacker_declaration(match) &&
									 input.selected_attacker_stack_card_id == slot.card_id;
			data.is_primary_fight = active_primary_target.kind == rules::TargetKind::permanent &&
									contains_id(slot.instance_ids, active_primary_target.id);
			data.is_sac_candidate = (out.human_needs_sac || target_flow.awaiting_sac_perm()) &&
									controller == human_seat;

			if (out.is_targeting && data.is_target && controller == opp_seat)
			{
				if (const rules::Permanent* rep =
						rules::find_permanent(match, data.representative_perm_id))
				{
					const int ward = rules::effective_ward_cost(match, *rep, catalog);
					if (ward > 0)
					{
						data.ward_label = "+W" + std::to_string(ward);
					}
				}
			}
			if (controller == human_seat && data.representative_perm_id >= 0)
			{
				if (const rules::Permanent* rep =
						rules::find_permanent(match, data.representative_perm_id))
				{
					data.foiled = !rep->is_token && is_foiled(rep->card_id);
				}
			}
			dst.push_back(std::move(data));
		}
	};
	populate_slot_row(opp_seat, out.layout.opp_creature_y, out.opp_slots);
	populate_slot_row(human_seat, out.layout.player_creature_y, out.plr_slots);

	out.arrow_groups.clear();
	const bool has_pending_blk = !input.pending_blocks.empty();
	const std::span<const rules::BlockAssignment> active_blocks =
		has_pending_blk ? input.pending_blocks
						: std::span<const rules::BlockAssignment>(match.combat.blocks);
	for (const auto& b : active_blocks)
	{
		bool player_blk = true;
		int src_idx = find_slot_index(out.plr_slots, b.blocker_id);
		int dst_idx = find_slot_index(out.opp_slots, b.attacker_id);
		if (src_idx < 0 || dst_idx < 0)
		{
			player_blk = false;
			src_idx = find_slot_index(out.opp_slots, b.blocker_id);
			dst_idx = find_slot_index(out.plr_slots, b.attacker_id);
		}
		if (src_idx < 0 || dst_idx < 0)
			continue;
		bool merged = false;
		for (DuelArrowGroup& g : out.arrow_groups)
		{
			if (g.player_blocking == player_blk && g.src_idx == src_idx && g.dst_idx == dst_idx)
			{
				++g.count;
				merged = true;
				break;
			}
		}
		if (!merged)
		{
			out.arrow_groups.push_back(DuelArrowGroup{player_blk, src_idx, dst_idx, 1});
		}
	}

	// Hand layout & playability flags.
	const std::vector<labrador::RectangleF> hand_rects =
		compute_duel_hand_rects(p0.hand.size(), input.view_height, input.selected_hand_index,
								input.safe_top, input.safe_bottom);
	out.hand_items.clear();
	out.hand_items.reserve(hand_rects.size());
	for (std::size_t i = 0; i < hand_rects.size(); ++i)
	{
		const rules::CardDef* def = catalog.find(p0.hand[i]);
		const bool playable = !input.spectator_mode && def != nullptr && !out.human_needs_trigger &&
							  (rules::can_play_land(match, catalog, human_seat, i) ||
							   rules::can_cast_card(match, catalog, human_seat, i));
		const bool can_cyc = !input.spectator_mode && def != nullptr &&
							 def->cycling_cost.has_value() && !out.human_needs_trigger &&
							 rules::can_cycle_card(match, catalog, human_seat, i);
		const bool foiled = def != nullptr && is_foiled(def->id);
		out.hand_items.push_back(DuelCachedHandItem{i, hand_rects[i], playable, can_cyc, foiled});
	}
	out.mulligan_hand_foiled.clear();
	if (match.phase == rules::Phase::mulligan && !input.spectator_mode)
	{
		out.mulligan_hand_foiled.reserve(p0.hand.size());
		for (const std::string& cid : p0.hand)
		{
			out.mulligan_hand_foiled.push_back(is_foiled(cid));
		}
	}
	out.inspector_foiled = false;
	if (input.modals != nullptr)
	{
		if (const InspectorModalData* insp = input.modals->find<InspectorModalData>())
		{
			if (const rules::CardDef* idef = catalog.find(insp->card_id))
			{
				const rules::Permanent* iperm =
					(insp->perm_id >= 0) ? rules::find_permanent(match, insp->perm_id) : nullptr;
				out.inspector_foiled = (iperm != nullptr)
										   ? (iperm->controller == human_seat && !iperm->is_token &&
											  is_foiled(idef->id))
										   : (input.inspector_allow_foil && is_foiled(idef->id));
			}
		}
	}

	// Support metadata cache (stacks identical non-creature artifact tokens).
	const bool targeting_sup =
		!input.spectator_mode &&
		((target_flow.support_target_mode() && target_flow.awaiting_target()) ||
		 trigger_targets_support(match, human_seat));
	auto build_support_cache = [&](int owner, std::vector<int>& out_ids, int& out_total_count,
								   std::vector<DuelCachedSupportRow>& out_rows)
	{
		struct SupportGroup
		{
			bool is_token_stack = false;
			std::string card_id;
			std::vector<int> instance_ids;
		};
		std::vector<SupportGroup> groups;
		out_total_count = 0;
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller != owner)
				continue;
			if (catalog.find(perm.card_id) == nullptr)
			{
				continue;
			}
			const rules::CardDef eff_def = rules::effective_card_def(perm, catalog);
			const rules::CardDef* def = &eff_def;
			if (def->type != rules::CardType::artifact && def->type != rules::CardType::enchantment)
			{
				continue;
			}
			++out_total_count;
			if (perm.is_token && def->type == rules::CardType::artifact)
			{
				bool merged = false;
				for (SupportGroup& grp : groups)
				{
					if (grp.is_token_stack && grp.card_id == perm.card_id)
					{
						grp.instance_ids.push_back(perm.instance_id);
						merged = true;
						break;
					}
				}
				if (!merged)
				{
					groups.push_back(SupportGroup{true, perm.card_id, {perm.instance_id}});
				}
			}
			else
			{
				groups.push_back(SupportGroup{false, perm.card_id, {perm.instance_id}});
			}
		}

		out_ids.clear();
		out_ids.reserve(groups.size());
		out_rows.clear();
		out_rows.reserve(groups.size());
		for (SupportGroup& grp : groups)
		{
			int pid = grp.instance_ids.front();
			int ready_count = 0;
			int tapped_count = 0;
			int best_score = -1;
			for (const int id : grp.instance_ids)
			{
				const rules::Permanent* p = rules::find_permanent(match, id);
				if (p == nullptr)
					continue;
				if (p->tapped)
					++tapped_count;
				else
					++ready_count;
				if (grp.is_token_stack && grp.instance_ids.size() > 1u)
				{
					int score = 0;
					if (targeting_sup &&
						contains_target(out.legal_targets,
										rules::Target{rules::TargetKind::permanent, id}))
					{
						score += 1000;
					}
					if (!input.spectator_mode && owner == human_seat &&
						has_activatable_ability_for(match, catalog, human_seat,
													input.spectator_mode, id))
					{
						score += 100;
					}
					if (!p->tapped)
						score += 10;
					if (score > best_score || (score == best_score && id < pid))
					{
						best_score = score;
						pid = id;
					}
				}
			}
			out_ids.push_back(pid);

			DuelCachedSupportRow row;
			row.perm_id = pid;
			row.is_token_stack = grp.is_token_stack;
			row.ready_count = ready_count;
			row.tapped_count = tapped_count;
			row.instance_ids = std::move(grp.instance_ids);

			const rules::Permanent* perm = rules::find_permanent(match, pid);
			const rules::CardDef* base_def =
				perm != nullptr ? catalog.find(perm->card_id) : nullptr;
			std::optional<rules::CardDef> eff_row_def;
			if (perm != nullptr && base_def != nullptr)
			{
				eff_row_def = rules::effective_card_def(*perm, catalog);
			}
			const rules::CardDef* def = eff_row_def.has_value() ? &*eff_row_def : nullptr;
			if (perm == nullptr || def == nullptr)
			{
				out_rows.push_back(std::move(row));
				continue;
			}
			const bool is_eq = (def->type == rules::CardType::artifact && def->is_equipment);
			row.is_saga = rules::is_saga(*def);
			row.tag = is_eq ? "EQP"
							: (def->type == rules::CardType::enchantment
								   ? (row.is_saga ? "SAGA" : (def->is_aura ? "AURA" : "ENCH"))
								   : "ART");
			if (!input.spectator_mode && is_eq && owner == human_seat)
			{
				for (const rules::Permanent& cand : match.battlefield)
				{
					if (rules::can_activate_equip(match, catalog, human_seat, pid,
												  cand.instance_id))
					{
						row.can_equip_any = true;
						break;
					}
				}
			}
			const std::vector<std::size_t> ab_list =
				(!input.spectator_mode && owner == human_seat)
					? activatable_abilities_for(match, catalog, human_seat, input.spectator_mode,
												pid)
					: std::vector<std::size_t>{};
			const bool multi_ab = ab_list.size() > 1u;
			const std::optional<std::size_t> ab_idx =
				!ab_list.empty() ? std::optional<std::size_t>(ab_list.front()) : std::nullopt;
			row.can_activate = !ab_list.empty();

			std::string status = "Unattached";
			if (row.is_token_stack && row.instance_ids.size() > 1u)
			{
				status = std::to_string(row.ready_count) + " rdy";
				if (row.tapped_count > 0)
				{
					status += " | " + std::to_string(row.tapped_count) + " tap";
				}
				if (multi_ab)
				{
					status += " | " + std::to_string(ab_list.size()) + " abil";
				}
				else if (row.can_activate && !def->activated_abilities[*ab_idx].label.empty())
				{
					status += " | " + def->activated_abilities[*ab_idx].label;
				}
			}
			else
			{
				if (row.is_saga)
				{
					const int max_ch = static_cast<int>(def->saga_chapters.size());
					const int cur_ch = std::clamp(perm->saga_lore_counters, 0, max_ch);
					status = "Chapter " + format_roman_numeral(std::max(1, cur_ch)) + "/" +
							 format_roman_numeral(max_ch);
				}
				else if (perm->attached_to != 0)
				{
					const rules::Permanent* host = rules::find_permanent(match, perm->attached_to);
					const rules::CardDef* hdef =
						host != nullptr ? catalog.find(host->card_id) : nullptr;
					status = "On: " + (hdef != nullptr ? hdef->name
													   : ("#" + std::to_string(perm->attached_to)));
				}
				else if (!is_eq && !def->is_aura)
				{
					status = perm->tapped ? "Tapped" : "Active";
				}
				if (multi_ab)
				{
					status = std::to_string(ab_list.size()) + " abilities";
				}
				else if (row.can_activate && !def->activated_abilities[*ab_idx].label.empty())
				{
					status = def->activated_abilities[*ab_idx].label;
				}
				else if (is_eq)
				{
					status += " | Eq:" + rules::format_mana_cost(def->equip_cost);
				}
				const std::string bonus = support_bonus_summary(*def);
				if (!row.can_activate && !bonus.empty() && status.size() < 26)
				{
					status += " " + bonus;
				}
				if (perm->charge_counters > 0)
					status += " CHG:" + std::to_string(perm->charge_counters);
				if (perm->shield_counters > 0)
					status += " SHD:" + std::to_string(perm->shield_counters);
				if (perm->stun_counters > 0)
					status += " STN:" + std::to_string(perm->stun_counters);
			}
			row.status = std::move(status);
			row.right_label =
				row.is_saga ? (format_roman_numeral(std::max(1, perm->saga_lore_counters)) + "/" +
							   format_roman_numeral(static_cast<int>(def->saga_chapters.size())))
							: (row.can_activate ? (multi_ab ? "ACT+" : "ACT")
												: (row.can_equip_any ? "EQUIP" : "INFO"));
			out_rows.push_back(std::move(row));
		}
	};
	build_support_cache(human_seat, out.player_support_ids, out.player_support_count,
						out.player_support_rows);
	build_support_cache(opp_seat, out.opp_support_ids, out.opp_support_count, out.opp_support_rows);

	// Graveyard Flashback & Escape eligibility cache + Adventure exile projection.
	out.adventure_exile_cards = p0.adventure_exile;
	out.adventure_exile_count = p0.adventure_exile.size();
	out.can_escape_from_gy = false;
	out.player_gy_can_flashback.clear();
	out.player_gy_can_flashback.reserve(p0.graveyard.size());
	out.player_gy_can_escape.clear();
	out.player_gy_can_escape.reserve(p0.graveyard.size());
	for (std::size_t i = 0; i < p0.graveyard.size(); ++i)
	{
		out.player_gy_can_flashback.push_back(
			!input.spectator_mode && rules::can_cast_flashback(match, catalog, human_seat, i));
		const bool can_esc =
			!input.spectator_mode && rules::can_cast_escape(match, catalog, human_seat, i);
		out.player_gy_can_escape.push_back(can_esc);
		if (can_esc)
		{
			out.can_escape_from_gy = true;
		}
	}

	// Avatar-edge Loyalty Ally mini-chips (up to 2 per side).
	auto build_ally_chips = [&](int controller, std::vector<DuelAllyChipItem>& dst)
	{
		dst.clear();
		for (const rules::Permanent& perm : match.battlefield)
		{
			if (perm.controller != controller || dst.size() >= 2u)
			{
				continue;
			}
			const rules::CardDef def = rules::effective_card_def(perm, catalog);
			if (def.type != rules::CardType::ally)
			{
				continue;
			}
			DuelAllyChipItem chip;
			chip.perm_id = perm.instance_id;
			chip.card_id = def.id;
			chip.name = def.name;
			chip.art_key = !def.art.empty() ? def.art : def.id;
			chip.loyalty = perm.loyalty_counters;
			chip.activated_this_turn = perm.loyalty_activated_this_turn;
			chip.color = def.color;
			if (!chip.color.has_value())
			{
				const rules::ManaColorList colors = rules::card_mana_colors(def);
				if (!colors.empty())
				{
					chip.color = colors.front();
				}
			}
			if (!input.spectator_mode && controller == human_seat &&
				!perm.loyalty_activated_this_turn)
			{
				for (std::size_t ai = 0; ai < def.loyalty_abilities.size(); ++ai)
				{
					if (rules::can_activate_loyalty_ability(match, catalog, human_seat,
															perm.instance_id, ai))
					{
						chip.can_activate = true;
						break;
					}
				}
			}
			chip.is_legal_target =
				out.is_targeting &&
				contains_target(out.legal_targets,
								rules::Target{rules::TargetKind::permanent, perm.instance_id});
			for (const rules::AttackerTarget& at : match.combat.attacker_ally_targets)
			{
				if (at.ally_perm_id == perm.instance_id)
				{
					chip.is_attack_target = true;
					break;
				}
			}
			dst.push_back(std::move(chip));
		}
	};
	build_ally_chips(opp_seat, out.opp_allies);
	build_ally_chips(human_seat, out.player_allies);

	// Stack target detail cache.
	out.stack_target_lines.clear();
	out.stack_target_lines.reserve(match.stack.size());
	for (const rules::StackItem& item : match.stack)
	{
		out.stack_target_lines.push_back(
			format_stack_target_line(match, catalog, human_seat, item));
	}

	// Modal choice legality cache.
	const PendingCastState& pc = target_flow.state();
	out.modal_option_legal.clear();
	if (pc.active && pc.awaiting_mode)
	{
		if (const rules::CardDef* def = target_flow.active_card_def(match, catalog, human_seat))
		{
			out.modal_option_legal.reserve(def->modal_options.size());
			for (std::size_t i = 0; i < def->modal_options.size(); ++i)
			{
				const auto& opt = def->modal_options[i];
				bool needs_tgt = false;
				for (const auto& e : opt.effects)
				{
					if (rules::effect_requires_target(e))
						needs_tgt = true;
				}
				const bool has_legal =
					!needs_tgt || !rules::legal_targets_for_mode(match, catalog, human_seat, *def,
																 static_cast<int>(i))
									   .empty();
				out.modal_option_legal.push_back(has_legal);
			}
		}
	}

	// X-stepper cost line cache.
	out.x_preview_land_count = 0;
	out.x_cost_line.clear();
	if (pc.active && pc.awaiting_x)
	{
		if (const rules::CardDef* def = target_flow.active_card_def(match, catalog, human_seat))
		{
			out.x_preview_land_count =
				target_flow.auto_tap_preview(match, catalog, human_seat, input.selected_hand_index)
					.size();
			rules::CardDef effective_def = *def;
			if (pc.from_graveyard && def->flashback_cost.has_value())
			{
				effective_def.cost = *def->flashback_cost;
			}
			const int extra_x = std::max(0, pc.chosen_x);
			if (extra_x > 0)
			{
				const std::int64_t generic_sum =
					static_cast<std::int64_t>(effective_def.cost.generic) +
					static_cast<std::int64_t>(extra_x);
				effective_def.cost.generic = static_cast<int>(
					std::min<std::int64_t>(generic_sum, std::numeric_limits<int>::max()));
			}
			const rules::ManaCost total_cost = rules::effective_cast_cost(
				match, catalog, human_seat, effective_def, pc.primary_target, pc.secondary_target);
			out.x_cost_line = "Cost: " + rules::format_mana_cost(total_cost) +
							  " | Auto-tap: " + std::to_string(out.x_preview_land_count) +
							  " land(s)";
		}
	}

	// Scry wrapped rules text cache.
	if (out.human_needs_scry && pending_scry != nullptr && !pending_scry->cards.empty())
	{
		const std::string& cid = pending_scry->cards.front();
		if (cid != out.scry_card_id ||
			std::abs(out.scry_camera_scale - input.camera_scale) > 0.001f ||
			out.scry_large_text != input.large_text)
		{
			out.scry_card_id = cid;
			out.scry_camera_scale = input.camera_scale;
			out.scry_large_text = input.large_text;
			const rules::CardDef* def = catalog.find(cid);
			out.scry_wrapped_rules =
				(def != nullptr && input.resources != nullptr)
					? wrap_utf8_text(*input.resources, route_accessible_font(input.small_font),
									 def->rules_text, 224.0f, input.camera_scale)
					: std::string{};
		}
	}
	else
	{
		out.scry_card_id.clear();
		out.scry_wrapped_rules.clear();
		out.scry_large_text = input.large_text;
	}

	// Live stack & attachment link arrows.
	out.live_links.clear();
	auto rect_center_f = [](const labrador::RectangleF& r) noexcept
	{ return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f); };
	const labrador::RectangleF opp_sup_r =
		duel_opp_sup_rect(out.layout, !out.modifier_short_tag.empty());
	auto perm_center_cached = [&](int perm_id, bool* out_is_sup = nullptr,
								  int* out_sup_ctrl = nullptr) -> std::optional<labrador::Vector2F>
	{
		if (out_is_sup != nullptr)
			*out_is_sup = false;
		if (out_sup_ctrl != nullptr)
			*out_sup_ctrl = -1;
		for (const DuelCachedSlotData& s : out.plr_slots)
		{
			if (contains_id(s.slot.instance_ids, perm_id))
			{
				return rect_center_f(s.slot.rect);
			}
		}
		for (const DuelCachedSlotData& s : out.opp_slots)
		{
			if (contains_id(s.slot.instance_ids, perm_id))
			{
				return rect_center_f(s.slot.rect);
			}
		}
		const rules::Permanent* p = rules::find_permanent(match, perm_id);
		if (p == nullptr)
			return std::nullopt;
		const rules::CardDef* def = catalog.find(p->card_id);
		if (def != nullptr && def->type == rules::CardType::land)
		{
			const auto& badges = (p->controller == human_seat) ? out.plr_lands : out.opp_lands;
			const rules::ManaColorList colors = rules::card_mana_colors(*def);
			if (!colors.empty())
			{
				for (const DuelLandBadge& b : badges)
				{
					if (!b.is_colorless && b.color == colors.front())
					{
						return rect_center_f(b.rect);
					}
				}
			}
			return (p->controller == human_seat)
					   ? rect_center_f(out.layout.player_land_bar)
					   : labrador::Vector2F(logical_width * 0.5f, out.layout.opp_land_y + 10.0f);
		}
		if (def != nullptr &&
			(def->type == rules::CardType::artifact || def->type == rules::CardType::enchantment))
		{
			if (out_is_sup != nullptr)
				*out_is_sup = true;
			if (out_sup_ctrl != nullptr)
				*out_sup_ctrl = p->controller;
			return rect_center_f(p->controller == human_seat ? out.layout.player_sup_btn_rect
															 : opp_sup_r);
		}
		return std::nullopt;
	};
	auto resolve_stack_target_pt =
		[&](const rules::Target& tgt, const labrador::Vector2F& stack_pt,
			std::size_t depth_from_top) -> std::optional<labrador::Vector2F>
	{
		switch (tgt.kind)
		{
		case rules::TargetKind::permanent:
			return perm_center_cached(tgt.id);
		case rules::TargetKind::player:
			return (tgt.id == opp_seat) ? rect_center_f(out.layout.opp_life_rect)
										: rect_center_f(out.layout.player_life_rect);
		case rules::TargetKind::graveyard_card:
			for (int p = 0; p < 2; ++p)
			{
				const auto& ps = match.players[static_cast<std::size_t>(p)];
				if (contains_id(ps.graveyard_ids, tgt.id))
				{
					return rect_center_f(p == opp_seat ? out.layout.opp_gy_btn_rect
													   : out.layout.player_gy_btn_rect);
				}
			}
			return std::nullopt;
		case rules::TargetKind::stack_item:
		{
			const float off = std::min(12.0f, static_cast<float>(depth_from_top) * 4.0f);
			return labrador::Vector2F(std::max(8.0f, out.layout.stack_badge_rect.x - 10.0f - off),
									  stack_pt.y + ((depth_from_top % 2u == 0u) ? 3.0f : -3.0f));
		}
		case rules::TargetKind::none:
			return std::nullopt;
		}
		return std::nullopt;
	};

	const labrador::Vector2F base_stack_pt = rect_center_f(out.layout.stack_badge_rect);
	for (std::size_t i = 0; i < match.stack.size(); ++i)
	{
		const rules::StackItem& item = match.stack[i];
		const std::size_t depth_from_top = match.stack.size() - 1u - i;
		const bool is_top = (depth_from_top == 0u);
		const labrador::Vector2F stack_pt(
			base_stack_pt.x - std::min(10.0f, static_cast<float>(depth_from_top) * 3.0f),
			base_stack_pt.y);
		const rules::CardDef* tdef = catalog.find(item.card_id);
		const bool harmful = (item.kind == rules::StackItemKind::triggered_ability)
								 ? is_harmful_effect_kind(item.trigger_effect.kind)
								 : (tdef != nullptr && !tdef->effects.empty() &&
									is_harmful_effect_kind(tdef->effects.front().kind));
		if (item.source_permanent_id > 0)
		{
			if (const auto src_pt = perm_center_cached(item.source_permanent_id))
			{
				out.live_links.push_back(
					DuelLiveLinkArrow{*src_pt, stack_pt, true, false, is_top, false});
			}
		}
		if (const auto dst_pt = resolve_stack_target_pt(item.target, stack_pt, depth_from_top))
		{
			out.live_links.push_back(
				DuelLiveLinkArrow{stack_pt, *dst_pt, true, harmful, is_top, false});
		}
		if (const auto sec_pt =
				resolve_stack_target_pt(item.secondary_target, stack_pt, depth_from_top))
		{
			out.live_links.push_back(
				DuelLiveLinkArrow{stack_pt, *sec_pt, true, harmful, is_top, true});
		}
	}

	for (const rules::Permanent& perm : match.battlefield)
	{
		if (perm.attached_to == 0)
			continue;
		bool host_is_sup = false;
		int host_sup_ctrl = -1;
		auto host_pt = perm_center_cached(perm.attached_to, &host_is_sup, &host_sup_ctrl);
		if (!host_pt.has_value())
			continue;
		bool self_is_sup = false;
		int self_sup_ctrl = -1;
		const auto self_pt = perm_center_cached(perm.instance_id, &self_is_sup, &self_sup_ctrl);
		labrador::Vector2F from_pt =
			self_pt.has_value()
				? *self_pt
				: rect_center_f(perm.controller == human_seat ? out.layout.player_sup_btn_rect
															  : opp_sup_r);
		if (host_is_sup && (self_is_sup || !self_pt.has_value()) &&
			host_sup_ctrl == perm.controller)
		{
			const labrador::RectangleF& sup_rect =
				(perm.controller == human_seat) ? out.layout.player_sup_btn_rect : opp_sup_r;
			from_pt = labrador::Vector2F(sup_rect.x + 3.0f, sup_rect.y + 1.0f);
			*host_pt = labrador::Vector2F(sup_rect.x + sup_rect.width - 3.0f, sup_rect.y + 1.0f);
		}
		out.live_links.push_back(DuelLiveLinkArrow{from_pt, *host_pt, false, false, true, false});
	}

	// Equipped playmat cosmetic colors.
	out.has_playmat_cosmetic = false;
	if (input.pack != nullptr && input.save != nullptr && input.palette != nullptr &&
		!input.save->equipped_playmat_id.empty())
	{
		const world::CosmeticDef* pm =
			world::find_cosmetic(*input.pack, input.save->equipped_playmat_id);
		if (pm != nullptr && pm->kind == world::CosmeticKind::playmat)
		{
			const PaletteColours& pal = *input.palette;
			out.has_playmat_cosmetic = true;
			out.playmat_primary = colour_from_hex_or(pm->primary_hex, pal.panel);
			out.playmat_secondary = colour_from_hex_or(pm->secondary_hex, pal.bg);
			out.playmat_accent = colour_from_hex_or(pm->accent_hex, pal.accent);
		}
	}

	// Puzzle / Tutorial / Coach banner cache.
	out.puzzle_diff_label.clear();
	out.puzzle_hint_label.clear();
	out.puzzle_turns_left = 0;
	out.puzzle_is_survive = false;
	if (!input.puzzle_mode || input.academy_preset == nullptr)
	{
		out.tutorial_hint.clear();
	}
	out.coach_hint.clear();
	if (input.puzzle_mode && input.puzzle != nullptr)
	{
		out.puzzle_turns_left = std::max(0, input.puzzle->turn_limit - match.turn_number + 1);
		out.puzzle_is_survive = (input.puzzle->goal == rules::PuzzleGoal::survive);
		out.puzzle_diff_label = std::string(world::to_string(input.puzzle->difficulty));
		for (char& ch : out.puzzle_diff_label)
		{
			if (ch >= 'a' && ch <= 'z')
				ch = static_cast<char>(ch - 'a' + 'A');
		}
		if (input.puzzle_hint_count > 1u)
		{
			const std::size_t shown = input.show_puzzle_hint ? input.puzzle_hint_level : 0u;
			out.puzzle_hint_label =
				"CLUE " + std::to_string(shown) + "/" + std::to_string(input.puzzle_hint_count);
		}
		else
		{
			out.puzzle_hint_label = "HINT";
		}
	}
	else if (input.tutorial_mode && match.phase != rules::Phase::mulligan)
	{
		out.tutorial_hint =
			(input.pack != nullptr)
				? tutorial_hint_for_pack(*input.pack, match, catalog, out.is_targeting,
										 input.selected_hand_index.has_value())
				: tutorial_hint_for_state(match, catalog, out.is_targeting,
										  input.selected_hand_index.has_value());
	}
	else if (input.save != nullptr && input.save->casual_assist && !input.spectator_mode &&
			 match.phase != rules::Phase::mulligan)
	{
		out.coach_hint = input.compute_coach_hint ? compute_coach_hint(match, catalog, human_seat)
												  : std::string(input.precomputed_coach_hint);
	}

	// Auto-pass / bluff-hold / yield button cache.
	const rules::AutoPassMode ap_mode = match.player_controls[human_seat_idx].auto_pass_mode;
	if (ap_mode == rules::AutoPassMode::hold_priority_once)
	{
		out.ctrl_label = "HOLD";
		out.ctrl_active = true;
		out.ctrl_accent = true;
	}
	else if (ap_mode == rules::AutoPassMode::pass_to_end)
	{
		out.ctrl_label = "YIELD";
		out.ctrl_active = true;
		out.ctrl_accent = false;
	}
	else
	{
		out.ctrl_label = "AUTO";
		out.ctrl_active = false;
		out.ctrl_accent = false;
	}

	// Bottom action bar cache.
	out.primary_label =
		compute_primary_button_label(input, match, target_flow, out.human_needs_trigger);
	out.primary_enabled =
		compute_primary_button_enabled(input, match, target_flow, out.human_needs_trigger);
	out.primary_accent = out.primary_enabled && !pc.active;
	out.primary_small_font = false;
	out.left_visible = false;
	out.left_label.clear();
	out.left_enabled = false;
	out.left_active = false;
	out.mid_visible = false;
	out.mid_label.clear();
	out.mid_enabled = false;
	out.mid_active = false;
	out.mid_accent = false;
	out.use_cycle_widths = false;

	if (input.spectator_mode)
	{
		out.left_visible = true;
		out.left_label = input.spectator_paused ? "PLAY" : "PAUSE";
		out.left_enabled = !rules::match_over(match);
		out.left_active = !input.spectator_paused;

		out.mid_visible = true;
		out.mid_label = "STEP";
		out.mid_enabled = !rules::match_over(match);
		out.mid_active = input.spectator_paused;
		out.mid_accent = input.spectator_paused;

		out.ctrl_label = std::to_string(input.spectator_speed) + "x";
		out.ctrl_active = (input.spectator_speed > 1);
		out.ctrl_accent = (input.spectator_speed == 4);

		out.primary_label = input.spectator_peek_hands ? "HIDE HANDS" : "PEEK HANDS";
		out.primary_enabled = true;
		out.primary_accent = input.spectator_peek_hands;
		out.primary_small_font = true;
	}
	else if (rules::needs_attacker_declaration(match) && match.active_player == human_seat)
	{
		const std::vector<int> elig =
			!input.selected_attacker_stack_card_id.empty()
				? eligible_stack_attackers_for(match, catalog, human_seat,
											   input.selected_attacker_stack_card_id)
				: std::vector<int>{};
		if (elig.size() > 1u)
		{
			int cur_atk = 0;
			for (const int id : elig)
			{
				if (contains_id_span(input.pending_attackers, id))
					++cur_atk;
			}
			out.left_visible = true;
			out.left_label = "-1 TKN";
			out.left_enabled = cur_atk > 0;
			out.mid_visible = true;
			out.mid_label = "ALL " + std::to_string(elig.size());
			out.mid_enabled = true;
			out.mid_active = cur_atk == static_cast<int>(elig.size());
		}
		else
		{
			out.left_visible = true;
			out.left_label = "ALL ATK";
			out.left_enabled = true;
			if (!input.pending_attackers.empty())
			{
				out.mid_visible = true;
				out.mid_label = "CLEAR";
				out.mid_enabled = true;
			}
		}
	}
	else if (!pc.active && input.selected_hand_index.has_value() &&
			 *input.selected_hand_index < p0.hand.size())
	{
		const std::size_t sel_idx = *input.selected_hand_index;
		const rules::CardDef* sel = catalog.find(p0.hand[sel_idx]);
		const bool is_land = sel != nullptr && sel->type == rules::CardType::land;
		const bool can_act = !out.human_needs_trigger &&
							 (is_land ? rules::can_play_land(match, catalog, human_seat, sel_idx)
									  : rules::can_cast_card(match, catalog, human_seat, sel_idx));
		out.left_visible = true;
		out.left_label = is_land ? "PLAY" : "CAST";
		out.left_enabled = can_act;
		out.left_active = can_act;
		if (sel != nullptr && sel->cycling_cost.has_value())
		{
			const bool can_cyc = !out.human_needs_trigger &&
								 rules::can_cycle_card(match, catalog, human_seat, sel_idx);
			out.use_cycle_widths = true;
			out.mid_visible = true;
			out.mid_label = "CYC " + rules::format_mana_cost(*sel->cycling_cost);
			out.mid_enabled = can_cyc;
			out.mid_accent = can_cyc;
		}
		else
		{
			out.mid_visible = true;
			out.mid_label = "INFO";
			out.mid_enabled = true;
		}
	}
}
} // namespace manaclub::game
