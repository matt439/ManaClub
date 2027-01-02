#include "world/bounties.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace manaclub::world
{
	namespace
	{
		constexpr int k_high_life_threshold = 15;
		constexpr int k_max_bounty_target = 10000;
		constexpr int k_max_bounty_reward = 10000;

		struct BountyTemplate
		{
			BountyKind kind;
			int target_value;
			int reward_currency;
		};

		constexpr std::array<BountyKind, 13> k_all_bounty_kinds = {
			BountyKind::win_duels,
			BountyKind::mono_color_win,
			BountyKind::high_life_win,
			BountyKind::cast_spells,
			BountyKind::summon_creatures,
			BountyKind::deal_damage,
			BountyKind::win_with_modifier,
			BountyKind::solve_puzzle,
			BountyKind::play_skirmish,
			BountyKind::use_cycling_or_flashback,
			BountyKind::win_cup_round,
			BountyKind::play_limited_match,
			BountyKind::win_rematch,
		};

		constexpr std::array<BountyTemplate, 30> k_bounty_templates = { {
			{ BountyKind::win_duels, 1, 35 },
			{ BountyKind::win_duels, 2, 60 },
			{ BountyKind::win_duels, 3, 85 },
			{ BountyKind::mono_color_win, 1, 45 },
			{ BountyKind::mono_color_win, 2, 75 },
			{ BountyKind::high_life_win, 1, 45 },
			{ BountyKind::high_life_win, 2, 75 },
			{ BountyKind::cast_spells, 5, 35 },
			{ BountyKind::cast_spells, 8, 50 },
			{ BountyKind::cast_spells, 12, 70 },
			{ BountyKind::summon_creatures, 5, 35 },
			{ BountyKind::summon_creatures, 8, 50 },
			{ BountyKind::summon_creatures, 12, 70 },
			{ BountyKind::deal_damage, 20, 35 },
			{ BountyKind::deal_damage, 35, 55 },
			{ BountyKind::deal_damage, 50, 75 },
			{ BountyKind::win_with_modifier, 1, 55 },
			{ BountyKind::win_with_modifier, 2, 90 },
			{ BountyKind::solve_puzzle, 1, 50 },
			{ BountyKind::play_skirmish, 1, 35 },
			{ BountyKind::play_skirmish, 2, 55 },
			{ BountyKind::use_cycling_or_flashback, 2, 40 },
			{ BountyKind::use_cycling_or_flashback, 3, 55 },
			{ BountyKind::use_cycling_or_flashback, 5, 75 },
			{ BountyKind::win_cup_round, 1, 45 },
			{ BountyKind::win_cup_round, 2, 80 },
			{ BountyKind::play_limited_match, 1, 45 },
			{ BountyKind::play_limited_match, 2, 75 },
			{ BountyKind::win_rematch, 1, 50 },
			{ BountyKind::win_rematch, 2, 85 },
		} };

		std::uint64_t splitmix64_next(std::uint64_t& state) noexcept
		{
			state += 0x9e3779b97f4a7c15ULL;
			std::uint64_t z = state;
			z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
			z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
			return z ^ (z >> 31);
		}

		bool is_valid_bounty_kind(BountyKind kind) noexcept
		{
			for (const BountyKind candidate : k_all_bounty_kinds)
			{
				if (candidate == kind)
				{
					return true;
				}
			}
			return false;
		}

		bool contains_kind(const std::vector<BountyKind>& kinds, BountyKind kind) noexcept
		{
			return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
		}

		bool contains_template_id(
			const std::vector<std::string>& ids,
			std::string_view id) noexcept
		{
			return !id.empty() && std::find(ids.begin(), ids.end(), id) != ids.end();
		}

		std::string make_bounty_id(BountyKind kind, int target_value, std::uint64_t& rotation_seed)
		{
			const std::uint64_t token = splitmix64_next(rotation_seed) & 0xFFFFFFFFULL;
			return "bounty_" + std::string(to_string(kind)) + "_"
				+ std::to_string(target_value) + "_" + std::to_string(token);
		}

		struct ResolvedBountyChoice
		{
			BountyKind kind = BountyKind::win_duels;
			int target_value = 1;
			int reward_currency = 40;
			std::string label;
			std::string template_id;
			std::optional<ProgressionPredicate> predicate{};
		};

		bool is_bounty_eligible(
			BountyKind kind,
			const std::optional<ProgressionPredicate>& predicate,
			const BountyRollContext& roll_ctx) noexcept
		{
			const bool has_available_puzzles =
				roll_ctx.has_puzzles && roll_ctx.has_unsolved_puzzles;
			if (kind == BountyKind::solve_puzzle && !has_available_puzzles)
			{
				return false;
			}
			if (kind == BountyKind::use_cycling_or_flashback &&
				!roll_ctx.has_cycling_or_flashback)
			{
				return false;
			}
			if (predicate.has_value())
			{
				if (predicate->metric == PredicateMetric::solve_puzzle)
				{
					if (predicate->puzzle_id.empty())
					{
						if (!has_available_puzzles)
						{
							return false;
						}
					}
					else if (!roll_ctx.has_puzzles ||
						std::find(
							roll_ctx.solved_puzzle_ids.begin(),
							roll_ctx.solved_puzzle_ids.end(),
							predicate->puzzle_id) != roll_ctx.solved_puzzle_ids.end())
					{
						return false;
					}
				}
				else if (predicate->metric == PredicateMetric::use_cycling_or_flashback &&
					!roll_ctx.has_cycling_or_flashback)
				{
					return false;
				}
			}
			return true;
		}

		ActiveBounty roll_bounty(
			const std::vector<BountyKind>& excluded_kinds,
			const std::vector<std::string>& excluded_template_ids,
			std::uint64_t& rotation_seed,
			const std::vector<BountyTemplateDef>& extra_templates,
			const BountyRollContext& roll_ctx)
		{
			std::vector<ResolvedBountyChoice> pool;
			pool.reserve(k_bounty_templates.size() + extra_templates.size());

			for (const BountyTemplate& tpl : k_bounty_templates)
			{
				if (contains_kind(excluded_kinds, tpl.kind) ||
					!is_bounty_eligible(tpl.kind, std::nullopt, roll_ctx))
				{
					continue;
				}
				ResolvedBountyChoice choice;
				choice.kind = tpl.kind;
				choice.target_value = tpl.target_value;
				choice.reward_currency = tpl.reward_currency;
				pool.push_back(std::move(choice));
			}

			for (const BountyTemplateDef& tpl : extra_templates)
			{
				if (!is_valid_bounty_kind(tpl.kind) ||
					contains_template_id(excluded_template_ids, tpl.id) ||
					!is_bounty_eligible(tpl.kind, tpl.predicate, roll_ctx))
				{
					continue;
				}
				if (!tpl.predicate.has_value() && contains_kind(excluded_kinds, tpl.kind))
				{
					continue;
				}
				ResolvedBountyChoice choice;
				choice.kind = tpl.kind;
				choice.target_value = std::clamp(tpl.target_value, 1, k_max_bounty_target);
				choice.reward_currency = std::clamp(tpl.reward_currency, 0, k_max_bounty_reward);
				choice.label = tpl.label;
				choice.template_id = tpl.id;
				choice.predicate = tpl.predicate;
				pool.push_back(std::move(choice));
			}

			// Group distinct kinds (plus predicate pack templates) to keep uniform odds per kind.
			if (!pool.empty())
			{
				std::vector<BountyKind> available_kinds;
				for (const ResolvedBountyChoice& c : pool)
				{
					if (!c.predicate.has_value() && !contains_kind(available_kinds, c.kind))
					{
						available_kinds.push_back(c.kind);
					}
				}
				std::vector<std::size_t> predicate_indices;
				for (std::size_t i = 0; i < pool.size(); ++i)
				{
					if (pool[i].predicate.has_value())
					{
						predicate_indices.push_back(i);
					}
				}
				const std::size_t total_buckets = available_kinds.size() + predicate_indices.size();
				const std::size_t bucket = static_cast<std::size_t>(
					splitmix64_next(rotation_seed) % total_buckets);

				ResolvedBountyChoice chosen;
				if (bucket < available_kinds.size())
				{
					const BountyKind chosen_kind = available_kinds[bucket];
					std::vector<std::size_t> matching;
					for (std::size_t i = 0; i < pool.size(); ++i)
					{
						if (!pool[i].predicate.has_value() && pool[i].kind == chosen_kind)
						{
							matching.push_back(i);
						}
					}
					chosen = pool[matching[static_cast<std::size_t>(
						splitmix64_next(rotation_seed) % matching.size())]];
				}
				else
				{
					chosen = pool[predicate_indices[bucket - available_kinds.size()]];
				}

				ActiveBounty result;
				result.kind = chosen.kind;
				result.target_value = chosen.target_value;
				result.reward_currency = chosen.reward_currency;
				result.progress = 0;
				result.completed = false;
				result.label = chosen.label.empty()
					? bounty_label(result.kind, result.target_value)
					: chosen.label;
				result.template_id = std::move(chosen.template_id);
				result.predicate = std::move(chosen.predicate);
				result.id = make_bounty_id(result.kind, result.target_value, rotation_seed);
				return result;
			}

			ActiveBounty fallback;
			fallback.kind = BountyKind::win_duels;
			fallback.target_value = 1;
			fallback.reward_currency = 40;
			fallback.label = bounty_label(fallback.kind, fallback.target_value);
			fallback.id = make_bounty_id(fallback.kind, fallback.target_value, rotation_seed);
			return fallback;
		}

		AchievementEvalContext report_to_eval_context(const BountyMatchReport& report)
		{
			AchievementEvalContext ctx;
			ctx.has_duel_report = true;
			ctx.won_last_duel = report.won;
			ctx.last_final_life = report.final_player_life;
			ctx.last_mono_color = report.mono_color_deck;
			ctx.last_spells_cast = report.spells_cast;
			ctx.last_creatures_summoned = report.creatures_summoned;
			ctx.last_damage_dealt = report.damage_dealt;
			ctx.last_cyclings = report.cyclings;
			ctx.last_flashbacks = report.flashbacks;
			ctx.last_saga_chapters = report.saga_chapters;
			ctx.last_modifier = report.modifier;
			ctx.last_modifiers = report.effective_modifiers();
			ctx.last_deck_colors = report.deck_colors;
			ctx.last_deck_subtypes = report.deck_subtypes;
			ctx.last_club_id = report.club_id;
			ctx.last_npc_id = report.npc_id;
			ctx.last_puzzle_id = report.puzzle_id;
			ctx.last_is_puzzle = report.is_puzzle;
			ctx.last_is_skirmish = report.is_skirmish;
			ctx.last_is_cup = report.is_cup;
			ctx.last_is_limited = report.is_limited;
			ctx.last_is_rematch = report.is_rematch;
			// Intentionally omit campaign-history lists (defeated_npc_ids,
			// earned_badge_club_ids, solved_puzzle_ids) so per-duel bounty
			// deltas never auto-complete from prior campaign history.
			return ctx;
		}

		int bounty_progress_delta(
			const ActiveBounty& bounty,
			const BountyMatchReport& report)
		{
			if (bounty.predicate.has_value())
			{
				const ProgressionPredicate& pred = *bounty.predicate;
				switch (pred.metric)
				{
				case PredicateMetric::solve_puzzle:
					return (report.won && report.is_puzzle &&
						(pred.puzzle_id.empty() || report.puzzle_id == pred.puzzle_id))
						? 1
						: 0;
				case PredicateMetric::defeat_npc:
					return (report.won && !report.npc_id.empty() &&
						(pred.npc_id.empty() || report.npc_id == pred.npc_id))
						? 1
						: 0;
				case PredicateMetric::defeat_club:
				case PredicateMetric::defeat_club_with_modifier:
					// BountyMatchReport has no per-duel badge/leader-defeat flag;
					// do not fall back to lifetime earned_badge_club_ids.
					return 0;
				default:
					break;
				}
				const AchievementEvalContext ctx = report_to_eval_context(report);
				return std::max(0, evaluate_predicate_value(pred, ctx));
			}

			switch (bounty.kind)
			{
			case BountyKind::win_duels:
				return report.won ? 1 : 0;
			case BountyKind::mono_color_win:
				return (report.won && report.mono_color_deck) ? 1 : 0;
			case BountyKind::high_life_win:
				return (report.won && report.final_player_life >= k_high_life_threshold) ? 1 : 0;
			case BountyKind::cast_spells:
				return std::max(0, report.spells_cast);
			case BountyKind::summon_creatures:
				return std::max(0, report.creatures_summoned);
			case BountyKind::deal_damage:
				return std::max(0, report.damage_dealt);
			case BountyKind::win_with_modifier:
				return (report.won && !report.effective_modifiers().empty()) ? 1 : 0;
			case BountyKind::solve_puzzle:
				return (report.won && report.is_puzzle) ? 1 : 0;
			case BountyKind::play_skirmish:
				return report.is_skirmish ? 1 : 0;
			case BountyKind::use_cycling_or_flashback:
				return std::max(0, report.cyclings)
					+ std::max(0, report.flashbacks)
					+ std::max(0, report.saga_chapters);
			case BountyKind::win_cup_round:
				return (report.won && report.is_cup) ? 1 : 0;
			case BountyKind::play_limited_match:
				return report.is_limited ? 1 : 0;
			case BountyKind::win_rematch:
				return (report.won && report.is_rematch) ? 1 : 0;
			}
			return 0;
		}

		std::vector<BountyKind> collect_kinds(const std::vector<ActiveBounty>& active)
		{
			std::vector<BountyKind> kinds;
			kinds.reserve(active.size());
			for (const ActiveBounty& bounty : active)
			{
				if (!bounty.predicate.has_value())
				{
					kinds.push_back(bounty.kind);
				}
			}
			return kinds;
		}

		std::vector<std::string> collect_template_ids(const std::vector<ActiveBounty>& active)
		{
			std::vector<std::string> ids;
			ids.reserve(active.size());
			for (const ActiveBounty& bounty : active)
			{
				if (!bounty.template_id.empty())
				{
					ids.push_back(bounty.template_id);
				}
			}
			return ids;
		}
	}

	std::string_view to_string(BountyKind kind) noexcept
	{
		switch (kind)
		{
		case BountyKind::win_duels: return "win_duels";
		case BountyKind::mono_color_win: return "mono_color_win";
		case BountyKind::high_life_win: return "high_life_win";
		case BountyKind::cast_spells: return "cast_spells";
		case BountyKind::summon_creatures: return "summon_creatures";
		case BountyKind::deal_damage: return "deal_damage";
		case BountyKind::win_with_modifier: return "win_with_modifier";
		case BountyKind::solve_puzzle: return "solve_puzzle";
		case BountyKind::play_skirmish: return "play_skirmish";
		case BountyKind::use_cycling_or_flashback: return "use_cycling_or_flashback";
		case BountyKind::win_cup_round: return "win_cup_round";
		case BountyKind::play_limited_match: return "play_limited_match";
		case BountyKind::win_rematch: return "win_rematch";
		}
		return "win_duels";
	}

	BountyKind parse_bounty_kind(std::string_view text)
	{
		if (text == "win_duels")
		{
			return BountyKind::win_duels;
		}
		if (text == "mono_color_win")
		{
			return BountyKind::mono_color_win;
		}
		if (text == "high_life_win")
		{
			return BountyKind::high_life_win;
		}
		if (text == "cast_spells")
		{
			return BountyKind::cast_spells;
		}
		if (text == "summon_creatures")
		{
			return BountyKind::summon_creatures;
		}
		if (text == "deal_damage")
		{
			return BountyKind::deal_damage;
		}
		if (text == "win_with_modifier")
		{
			return BountyKind::win_with_modifier;
		}
		if (text == "solve_puzzle")
		{
			return BountyKind::solve_puzzle;
		}
		if (text == "play_skirmish")
		{
			return BountyKind::play_skirmish;
		}
		if (text == "use_cycling_or_flashback")
		{
			return BountyKind::use_cycling_or_flashback;
		}
		if (text == "win_cup_round")
		{
			return BountyKind::win_cup_round;
		}
		if (text == "play_limited_match")
		{
			return BountyKind::play_limited_match;
		}
		if (text == "win_rematch")
		{
			return BountyKind::win_rematch;
		}
		throw std::invalid_argument("Unknown BountyKind: " + std::string(text));
	}

	std::string bounty_label(BountyKind kind, int target_value)
	{
		const int t = std::max(1, target_value);
		const std::string n = std::to_string(t);
		switch (kind)
		{
		case BountyKind::win_duels:
			return t == 1 ? "Win 1 duel" : "Win " + n + " duels";
		case BountyKind::mono_color_win:
			return t == 1 ? "Win 1 mono-color duel" : "Win " + n + " mono-color duels";
		case BountyKind::high_life_win:
			return t == 1
				? "Win 1 duel at 15+ life"
				: "Win " + n + " duels at 15+ life";
		case BountyKind::cast_spells:
			return t == 1 ? "Cast 1 spell" : "Cast " + n + " spells";
		case BountyKind::summon_creatures:
			return t == 1 ? "Summon 1 creature" : "Summon " + n + " creatures";
		case BountyKind::deal_damage:
			return "Deal " + n + " damage";
		case BountyKind::win_with_modifier:
			return t == 1 ? "Win 1 modifier duel" : "Win " + n + " modifier duels";
		case BountyKind::solve_puzzle:
			return t == 1 ? "Solve 1 puzzle" : "Solve " + n + " puzzles";
		case BountyKind::play_skirmish:
			return t == 1 ? "Play 1 skirmish" : "Play " + n + " skirmishes";
		case BountyKind::use_cycling_or_flashback:
			return "Cycle/FB/Saga " + n + "x";
		case BountyKind::win_cup_round:
			return t == 1 ? "Win 1 Cup round" : "Win " + n + " Cup rounds";
		case BountyKind::play_limited_match:
			return t == 1 ? "Play 1 Limited match" : "Play " + n + " Limited matches";
		case BountyKind::win_rematch:
			return t == 1 ? "Win 1 rematch" : "Win " + n + " rematches";
		}
		return "Win " + n + " duels";
	}

	int bounty_streak_milestone_bonus(int streak) noexcept
	{
		if (streak <= 0)
		{
			return 0;
		}
		const int step = ((streak - 1) % 10) + 1;
		for (std::size_t i = 0; i < bounty_streak_milestones.size(); ++i)
		{
			if (step == bounty_streak_milestones[i])
			{
				return bounty_streak_milestone_rewards[i];
			}
		}
		return 0;
	}

	int bounty_streak_meter_value(int streak) noexcept
	{
		if (streak <= 0)
		{
			return 0;
		}
		const int rem = streak % 10;
		return rem == 0 ? 10 : rem;
	}

	int claimable_bounty_count(const std::vector<ActiveBounty>& active) noexcept
	{
		int count = 0;
		for (const ActiveBounty& bounty : active)
		{
			const int target = std::max(1, bounty.target_value);
			if (bounty.completed || bounty.progress >= target)
			{
				++count;
			}
		}
		return count;
	}

	void ensure_active_bounties(
		std::vector<ActiveBounty>& active,
		std::uint64_t& rotation_seed,
		const std::vector<BountyTemplateDef>& extra_templates,
		const BountyRollContext& roll_ctx)
	{
		std::vector<ActiveBounty> cleaned;
		cleaned.reserve(active_bounty_count);

		std::vector<BountyKind> used_kinds;
		used_kinds.reserve(active_bounty_count);
		std::vector<std::string> used_template_ids;
		used_template_ids.reserve(active_bounty_count);

		for (ActiveBounty bounty : active)
		{
			if (cleaned.size() >= active_bounty_count)
			{
				break;
			}
			if (!is_valid_bounty_kind(bounty.kind))
			{
				continue;
			}
			if (bounty.predicate.has_value())
			{
				if (contains_template_id(used_template_ids, bounty.template_id))
				{
					continue;
				}
			}
			else if (contains_kind(used_kinds, bounty.kind))
			{
				continue;
			}
			bounty.target_value = std::clamp(bounty.target_value, 1, k_max_bounty_target);
			bounty.reward_currency = std::clamp(bounty.reward_currency, 0, k_max_bounty_reward);
			bounty.progress = std::clamp(bounty.progress, 0, bounty.target_value);
			if (bounty.completed)
			{
				bounty.progress = bounty.target_value;
			}
			else if (bounty.progress >= bounty.target_value)
			{
				bounty.completed = true;
			}
			if (bounty.label.empty())
			{
				bounty.label = bounty_label(bounty.kind, bounty.target_value);
			}
			if (bounty.id.empty())
			{
				bounty.id = make_bounty_id(bounty.kind, bounty.target_value, rotation_seed);
			}
			if (!bounty.predicate.has_value())
			{
				used_kinds.push_back(bounty.kind);
			}
			if (!bounty.template_id.empty())
			{
				used_template_ids.push_back(bounty.template_id);
			}
			cleaned.push_back(std::move(bounty));
		}

		while (cleaned.size() < active_bounty_count)
		{
			ActiveBounty next = roll_bounty(
				used_kinds, used_template_ids, rotation_seed, extra_templates, roll_ctx);
			if (!next.predicate.has_value())
			{
				used_kinds.push_back(next.kind);
			}
			if (!next.template_id.empty())
			{
				used_template_ids.push_back(next.template_id);
			}
			cleaned.push_back(std::move(next));
		}

		active = std::move(cleaned);
	}

	BountyUpdateResult evaluate_bounties_after_duel(
		std::vector<ActiveBounty>& active,
		std::uint64_t& rotation_seed,
		bool& reroll_available,
		const BountyMatchReport& report,
		const std::vector<BountyTemplateDef>& extra_templates,
		const BountyRollContext& roll_ctx)
	{
		ensure_active_bounties(active, rotation_seed, extra_templates, roll_ctx);

		BountyUpdateResult result;

		for (ActiveBounty& bounty : active)
		{
			if (bounty.completed)
			{
				// Keep completed slots visible and claimable until claimed in BountyBoardState.
				continue;
			}

			const int delta = bounty_progress_delta(bounty, report);
			if (delta > 0)
			{
				const int remaining = std::max(0, bounty.target_value - bounty.progress);
				bounty.progress += std::min(delta, remaining);
			}

			if (bounty.progress >= bounty.target_value)
			{
				bounty.progress = bounty.target_value;
				bounty.completed = true;
				const std::string label = bounty.label.empty()
					? bounty_label(bounty.kind, bounty.target_value)
					: bounty.label;
				result.completed_labels.push_back(label);
				result.total_reward_currency += std::max(0, bounty.reward_currency);
				++result.completed_count;
			}
		}

		// Only refresh free bounty reroll after a win or substantive duel activity
		// so Turn-1 concedes cannot farm free rerolls.
		const bool has_activity =
			report.won ||
			report.damage_dealt > 0 ||
			report.spells_cast > 0 ||
			report.creatures_summoned > 0 ||
			report.cyclings > 0 ||
			report.flashbacks > 0 ||
			report.saga_chapters > 0;
		if (has_activity)
		{
			reroll_available = true;
		}
		return result;
	}

	BountyClaimResult claim_bounty(
		std::vector<ActiveBounty>& active,
		std::size_t slot_index,
		std::uint64_t& rotation_seed,
		int& bounty_streak,
		const std::vector<BountyTemplateDef>& extra_templates,
		const BountyRollContext& roll_ctx)
	{
		BountyClaimResult result;
		ensure_active_bounties(active, rotation_seed, extra_templates, roll_ctx);
		if (slot_index >= active.size())
		{
			return result;
		}

		ActiveBounty& slot = active[slot_index];
		if (!slot.completed && slot.progress < std::max(1, slot.target_value))
		{
			return result;
		}

		const std::string label = slot.label.empty()
			? bounty_label(slot.kind, slot.target_value)
			: slot.label;
		const int base_reward = std::max(0, slot.reward_currency);
		bounty_streak = std::max(0, bounty_streak) + 1;
		const int milestone_bonus = bounty_streak_milestone_bonus(bounty_streak);

		result.claimed = true;
		result.claimed_count = 1;
		result.claimed_labels.push_back(label);
		result.base_reward_currency = base_reward;
		result.milestone_bonus_currency = milestone_bonus;
		result.total_reward_currency = base_reward + milestone_bonus;
		if (milestone_bonus > 0)
		{
			result.hit_milestone = ((bounty_streak - 1) % 10) + 1;
		}

		// Exclude all active kinds/templates (including the just-claimed slot) so the
		// replacement is distinct from both neighbors and the prior slot.
		const std::vector<BountyKind> excluded_kinds = collect_kinds(active);
		const std::vector<std::string> excluded_templates = collect_template_ids(active);
		active[slot_index] = roll_bounty(
			excluded_kinds, excluded_templates, rotation_seed, extra_templates, roll_ctx);
		return result;
	}

	BountyClaimResult claim_completed_bounties(
		std::vector<ActiveBounty>& active,
		std::uint64_t& rotation_seed,
		int& bounty_streak,
		const std::vector<BountyTemplateDef>& extra_templates,
		const BountyRollContext& roll_ctx)
	{
		BountyClaimResult combined;
		ensure_active_bounties(active, rotation_seed, extra_templates, roll_ctx);

		for (std::size_t i = 0; i < active.size(); ++i)
		{
			const ActiveBounty& slot = active[i];
			if (!slot.completed && slot.progress < std::max(1, slot.target_value))
			{
				continue;
			}
			const BountyClaimResult single = claim_bounty(
				active, i, rotation_seed, bounty_streak, extra_templates, roll_ctx);
			if (!single.claimed)
			{
				continue;
			}
			combined.claimed = true;
			combined.claimed_count += single.claimed_count;
			combined.base_reward_currency += single.base_reward_currency;
			combined.milestone_bonus_currency += single.milestone_bonus_currency;
			combined.total_reward_currency += single.total_reward_currency;
			if (single.hit_milestone > combined.hit_milestone)
			{
				combined.hit_milestone = single.hit_milestone;
			}
			for (const std::string& lbl : single.claimed_labels)
			{
				combined.claimed_labels.push_back(lbl);
			}
		}

		return combined;
	}

	bool reroll_bounty(
		std::vector<ActiveBounty>& active,
		std::size_t slot_index,
		std::uint64_t& rotation_seed,
		bool& reroll_available,
		const std::vector<BountyTemplateDef>& extra_templates,
		const BountyRollContext& roll_ctx)
	{
		if (!reroll_available)
		{
			return false;
		}
		ensure_active_bounties(active, rotation_seed, extra_templates, roll_ctx);
		if (slot_index >= active.size())
		{
			return false;
		}
		if (active[slot_index].completed ||
			active[slot_index].progress >= std::max(1, active[slot_index].target_value))
		{
			// Do not discard completed claimable bounties via reroll.
			return false;
		}

		const std::vector<BountyKind> excluded_kinds = collect_kinds(active);
		const std::vector<std::string> excluded_templates = collect_template_ids(active);
		active[slot_index] = roll_bounty(
			excluded_kinds, excluded_templates, rotation_seed, extra_templates, roll_ctx);
		reroll_available = false;
		return true;
	}
}
