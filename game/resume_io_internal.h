#pragma once

#include "engine/assets/json.h"
#include "rules/match.h"
#include "world/limited.h"
#include "world/pack.h"
#include "world/tournament.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game
{
struct DuelResumeContext;
}

namespace manaclub::game::codec
{
// -------------------------------------------------------------------------
// Internal resume_io split TU declarations (match vs. context/limited/cup)
// -------------------------------------------------------------------------

void require_card(const world::PackData& pack, std::string_view card_id,
				  const std::string& field_path);
void require_optional_card(const world::PackData& pack, std::string_view card_id,
						   const std::string& field_path);
void require_player_index(int player, std::string_view field_path);
void validate_card_list(const world::PackData& pack, const std::vector<std::string>& cards,
						std::string_view field_prefix);

void write_block_assignments(labrador::JsonWriter& writer, std::string_view key_name,
							 const std::vector<rules::BlockAssignment>& blocks);
std::vector<rules::BlockAssignment> read_block_assignments(const labrador::JsonValue& node,
														   const char* key_name, int version = 5);

void write_match_rules_config(labrador::JsonWriter& writer, std::string_view key_name,
							  const rules::MatchRulesConfig& config);
rules::MatchRulesConfig read_match_rules_config(const labrador::JsonValue& node,
												const char* key_name, int version);
void validate_match_rules_config(const rules::MatchRulesConfig& config, const world::PackData& pack,
								 std::string_view prefix);

void write_match_command(labrador::JsonWriter& writer, const rules::MatchCommand& cmd);
rules::MatchCommand read_match_command(const labrador::JsonValue& node, int version);
void validate_match_command(const rules::MatchCommand& cmd, std::string_view prefix);

void write_rule_overrides(labrador::JsonWriter& w, std::string_view k,
						  const rules::MatchRuleOverrides& ov);
void read_rule_overrides(const labrador::JsonValue& n, const char* k,
						 rules::MatchRuleOverrides& out, int version);
void validate_rule_overrides(const rules::MatchRuleOverrides& ov, const world::PackData& pack,
							 std::string_view prefix);

void write_match_state(labrador::JsonWriter& writer, const rules::MatchState& state);
rules::MatchState read_match_state(const labrador::JsonValue& node, int version);
void validate_match_state(const rules::MatchState& state, const world::PackData& pack);

void write_duel_context(labrador::JsonWriter& writer, const DuelResumeContext& ctx);
DuelResumeContext read_duel_context(const labrador::JsonValue& node, int version);
void validate_duel_context(const DuelResumeContext& ctx, const world::PackData& pack);

void write_limited_run(labrador::JsonWriter& writer, const world::LimitedRunState& run);
world::LimitedRunState read_limited_run(const labrador::JsonValue& node, int version);
void validate_limited_run(const world::LimitedRunState& run, const world::PackData& pack);

void write_tournament_bracket(labrador::JsonWriter& writer,
							  const world::TournamentBracket& bracket);
world::TournamentBracket read_tournament_bracket(const labrador::JsonValue& node, int version);
void validate_tournament_bracket(const world::TournamentBracket& bracket,
								 const std::optional<DuelResumeContext>& duel_context,
								 const world::PackData& pack);
} // namespace manaclub::game::codec
