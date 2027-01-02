#pragma once

#include "rules/catalog.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::rules
{
enum class AiDifficulty : std::uint8_t
{
	rookie,
	veteran,
	master,
};

std::string_view to_string(AiDifficulty difficulty) noexcept;
AiDifficulty parse_ai_difficulty(std::string_view text);

enum class AiTellKind : std::uint8_t
{
	none,
	holding_mana,
	all_in_attack,
	mulligan_aggro,
	mulligan_keep,
	low_life_defend,
	big_spell,
};

std::string_view to_string(AiTellKind kind) noexcept;
AiTellKind parse_ai_tell_kind(std::string_view text);

struct AiProfile
{
	AiDifficulty base_difficulty = AiDifficulty::veteran;
	float aggression = 1.0f;
	float card_advantage = 1.0f;
	float tempo = 1.0f;
	float patience = 1.0f;
	float risk_tolerance = 1.0f;
	int mulligan_min_lands = 2;
	int mulligan_max_lands = 5;
	int mulligan_curve_cap = 0;
	int max_mulligans = 2;
	bool use_lookahead = true;
	bool hold_creatures_main2 = true;
	int max_instant_lookahead_sims = 6;
	int search_beam_width = 4;
	int ismcts_determinizations = 3;

	static AiProfile from_difficulty(AiDifficulty tier) noexcept;
	bool operator==(const AiProfile&) const noexcept = default;
	void clamp_to_valid_ranges() noexcept;
};

enum class AiActionKind : std::uint8_t
{
	pass,
	mulligan,
	keep,
	bottom_card,
	play_land,
	cast_spell,
	declare_attackers,
	declare_blockers,
	order_blockers,
	discard_card,
	choose_trigger_target,
	activate_ability,
	activate_equip,
	scry_choice,
	forced_discard,
	forced_sacrifice,
	land_fetch,
	cycle_card,
	cast_flashback,
};

struct AiDecision
{
	AiActionKind kind = AiActionKind::pass;
	std::size_t hand_index = 0;
	std::size_t graveyard_index = 0;
	Target target;
	Target secondary_target;
	int chosen_x = 0;
	int chosen_mode = -1;
	int additional_cost_perm_id = 0;
	std::optional<std::size_t> additional_cost_hand_index;
	std::vector<int> attackers;
	std::vector<BlockAssignment> blocks;
	int perm_id = 0;
	std::size_t ability_index = 0;
	bool scry_put_on_bottom = false;
	ManaColor land_fetch_color = ManaColor::white;
	AiTellKind tell_kind = AiTellKind::none;
	std::string summary;
};

enum class AiThinkStage : std::uint8_t
{
	init,
	hand_spells,
	graveyard_flashback,
	equip,
	activated_abilities,
	ismcts_beam,
	cycling,
	mana_abilities,
	mana_multi_producer,
	done,
};

struct AiBeamCandidate
{
	AiDecision decision{};
	int base_score = 0;
};

struct AiThinkJob
{
	bool active = false;
	bool ready = false;
	int ai_player = 0;
	AiDifficulty difficulty = AiDifficulty::veteran;
	AiProfile profile{};
	AiThinkStage stage = AiThinkStage::init;
	std::size_t cursor = 0;
	std::size_t sub_cursor = 0;
	std::size_t aux_cursor = 0;
	std::size_t mode_cursor = 0;
	int base_board_score = 0;
	int best_score = -1;
	bool has_best_decision = false;
	AiDecision best_decision{};
	ManaCost reserved_mana{};
	bool has_reserved_mana = false;
	std::optional<std::size_t> reserved_hand_index{};
	ManaCost secondary_reserved_mana{};
	bool combat_non_trivial = false;
	bool posture_ahead = false;
	bool posture_behind = false;
	bool posture_sweeper_risk = false;
	int my_creatures = 0;
	int opp_creatures = 0;
	int my_power = 0;
	int opp_power = 0;
	int my_clock = 99;
	int opp_clock = 99;
	int opp_untapped_lands = 0;
	int turn_number = 0;
	Phase phase = Phase::main_1;
	int active_player = 0;
	int priority_player = 0;
	std::uint64_t command_seq = 0;
	std::size_t stack_size = 0;
	std::uint64_t state_fingerprint = 0;
	int sims_executed = 0;
	int instant_sims_executed = 0;
	std::size_t candidate_count = 0;
	std::vector<AiBeamCandidate> top_candidates{};
	std::vector<std::int64_t> beam_score_sums{};
	std::vector<int> beam_eval_counts{};
	std::vector<int> beam_win_counts{};
	std::size_t beam_cursor = 0;
	std::size_t beam_det_cursor = 0;
	MatchState sim_scratch{};

	void reset() noexcept
	{
		this->active = false;
		this->ready = false;
		this->ai_player = 0;
		this->difficulty = AiDifficulty::veteran;
		this->profile = {};
		this->stage = AiThinkStage::init;
		this->cursor = 0;
		this->sub_cursor = 0;
		this->aux_cursor = 0;
		this->mode_cursor = 0;
		this->base_board_score = 0;
		this->best_score = -1;
		this->has_best_decision = false;
		this->best_decision = {};
		this->reserved_mana = {};
		this->has_reserved_mana = false;
		this->reserved_hand_index.reset();
		this->secondary_reserved_mana = {};
		this->combat_non_trivial = false;
		this->posture_ahead = false;
		this->posture_behind = false;
		this->posture_sweeper_risk = false;
		this->my_creatures = 0;
		this->opp_creatures = 0;
		this->my_power = 0;
		this->opp_power = 0;
		this->my_clock = 99;
		this->opp_clock = 99;
		this->opp_untapped_lands = 0;
		this->turn_number = 0;
		this->phase = Phase::main_1;
		this->active_player = 0;
		this->priority_player = 0;
		this->command_seq = 0;
		this->stack_size = 0;
		this->state_fingerprint = 0;
		this->sims_executed = 0;
		this->instant_sims_executed = 0;
		this->candidate_count = 0;
		this->top_candidates.clear();
		this->beam_score_sums.clear();
		this->beam_eval_counts.clear();
		this->beam_win_counts.clear();
		this->beam_cursor = 0;
		this->beam_det_cursor = 0;
		this->sim_scratch.record_log = false;
		this->sim_scratch.record_commands = false;
		this->sim_scratch.record_events = false;
		this->sim_scratch.action_log.clear();
		this->sim_scratch.command_log.clear();
		this->sim_scratch.events.clear();
	}
};

int evaluate_board(const MatchState& state, const CardCatalog& catalog, int player,
				   const AiProfile* profile = nullptr) noexcept;

AiDecision choose_ai_action(const MatchState& state, const CardCatalog& catalog, int ai_player,
							AiDifficulty difficulty = AiDifficulty::veteran,
							const AiProfile* profile = nullptr);

void begin_ai_think(AiThinkJob& job, const MatchState& state, int ai_player,
					AiDifficulty difficulty = AiDifficulty::veteran,
					const AiProfile* profile = nullptr) noexcept;

// Advances `job` by up to `max_sims_per_tick` lookahead simulations.
// Automatically restarts `job` if `state` mutated since begin_ai_think()
// (including mid-phase changes when state.record_commands is false).
bool step_ai_think(AiThinkJob& job, const MatchState& state, const CardCatalog& catalog,
				   int max_sims_per_tick = 1, const AiProfile* profile = nullptr);

bool apply_ai_decision(MatchState& state, const CardCatalog& catalog, int ai_player,
					   const AiDecision& decision);

// Chooses and executes one legal deterministic AI action. Returns false if
// the match is over or the AI is not the player expected to act.
bool step_ai(MatchState& state, const CardCatalog& catalog, int ai_player,
			 std::string* out_summary = nullptr, AiDifficulty difficulty = AiDifficulty::veteran,
			 const AiProfile* profile = nullptr);

// Resumable frame-budgeted AI step for WebAssembly / UI frames. Advances
// `job` by up to `max_sims_per_tick` lookahead simulations and applies the
// chosen action once ready. Returns true if an action executed this tick.
bool step_ai_budgeted(MatchState& state, const CardCatalog& catalog, int ai_player, AiThinkJob& job,
					  int max_sims_per_tick = 1, std::string* out_summary = nullptr,
					  AiDifficulty difficulty = AiDifficulty::veteran, bool* out_complete = nullptr,
					  const AiProfile* profile = nullptr);
} // namespace manaclub::rules
