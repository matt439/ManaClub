#pragma once

#include "engine/assets/json.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/match.h"
#include "world/achievements.h"
#include "world/bounties.h"
#include "world/club.h"
#include "world/localization.h"
#include "world/narrative.h"
#include "world/pack.h"
#include "world/puzzle.h"
#include "world/spire.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace manaclub::game::pack_loader_detail
{
// Best-effort entity_id extractor for multi-error diagnostics.
// Returns the "id" identifier string if `node` is an object with a valid
// non-empty "id", otherwise "#<index>".
std::string extract_entity_id(const labrador::JsonValue& node, std::size_t index);

void add_error_diag(std::vector<world::PackDiagnostic>& diags, std::string file,
					std::string entity_id, std::string field, std::string message);

// Defined in game/pack_loader_cards.cpp
rules::SpellEffect load_effect(const labrador::JsonValue& node);
rules::ModalOption load_modal_option(const labrador::JsonValue& node);
rules::AdditionalCostDef load_additional_cost(const labrador::JsonValue& node);
rules::SagaChapterDef load_saga_chapter(const labrador::JsonValue& node);
rules::ActivatedAbilityDef load_activated_ability(const labrador::JsonValue& node);
rules::StaticBuffDef load_static_buff(const labrador::JsonValue& node);
rules::CostModifierDef load_cost_modifier(const labrador::JsonValue& node);
rules::StaticRuleDef load_static_rule(const labrador::JsonValue& node);
rules::TriggerDef load_trigger(const labrador::JsonValue& node);
rules::EmblemDef load_emblem(const labrador::JsonValue& node);
rules::LoyaltyAbilityDef load_loyalty_ability(const labrador::JsonValue& node);
rules::CardFaceDef load_card_face(const labrador::JsonValue& node, std::string_view card_id);
rules::MatchSideOverrides load_match_side_overrides(const labrador::JsonValue& node);
rules::MatchRuleOverrides load_match_rule_overrides(const labrador::JsonValue& node);
std::vector<rules::CardDef> load_cards(const labrador::JsonDocument& doc,
									   std::vector<world::PackDiagnostic>& diags);

// Defined in game/pack_loader_world.cpp
std::vector<world::DeckDef> load_decks(const labrador::JsonDocument& doc,
									   std::vector<world::PackDiagnostic>& diags);
std::vector<world::BoosterDef> load_boosters(const labrador::JsonDocument& doc,
											 std::vector<world::PackDiagnostic>& diags);
world::RoomNpcSlotDef load_room_npc_slot(const labrador::JsonValue& node);
world::RoomLayoutDef load_room_layout(const labrador::JsonValue& node);
world::ClubProp load_club_prop(const labrador::JsonValue& node);
world::NpcUnlockCondition load_unlock_condition(const labrador::JsonValue& node);
rules::AiProfile load_ai_profile(const labrador::JsonValue& node);
std::vector<world::ClubDef> load_clubs(const labrador::JsonDocument& doc,
									   std::vector<world::PackDiagnostic>& diags);

// Defined in game/pack_loader_campaign.cpp
std::vector<world::PuzzleDef> load_puzzles(const labrador::JsonDocument& doc,
										   std::vector<world::PackDiagnostic>& diags);
std::vector<world::AchievementDef> load_achievements(const labrador::JsonDocument& doc,
													 std::vector<world::PackDiagnostic>& diags);
std::vector<world::BountyTemplateDef> load_bounties(const labrador::JsonDocument& doc,
													std::vector<world::PackDiagnostic>& diags);
std::vector<world::QuestDef> load_quests(const labrador::JsonDocument& doc,
										 std::vector<world::PackDiagnostic>& diags);
std::vector<world::RivalArcDef> load_rivals(const labrador::JsonDocument& doc,
											std::vector<world::PackDiagnostic>& diags);
world::TutorialDef load_tutorial(const labrador::JsonDocument& doc,
								 std::vector<world::PackDiagnostic>& diags);
std::vector<world::BeatSheetDef> load_beats(const labrador::JsonDocument& doc,
											std::vector<world::PackDiagnostic>& diags);
void load_spire(const labrador::JsonDocument& doc, std::vector<world::SpireRelicDef>& out_relics,
				std::vector<world::SpireEncounterDef>& out_encounters,
				std::vector<world::PackDiagnostic>& diags);
world::LocaleTable load_locale_table(const labrador::JsonDocument& doc,
									 const world::LocaleManifestEntry& entry);
} // namespace manaclub::game::pack_loader_detail
