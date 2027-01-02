#include "tests/rules_test_helpers.h"

#include <doctest/doctest.h>

#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace manaclub::rules;
using namespace manaclub::rules::test_helpers;

TEST_CASE("combat keywords: flying, haste, vigilance, first strike window, deathtouch multi-block")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("flying cannot be blocked by ground creature")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int owl = add_perm(match, 0, "owl");
		const int bear = add_perm(match, 1, "bear");
		const int blk_owl = add_perm(match, 1, "owl");
		const std::array<int, 1> atks = {owl};
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		CHECK_FALSE(
			can_block(match, *find_permanent(match, bear), *find_permanent(match, owl), catalog));
		CHECK(can_block(match, *find_permanent(match, blk_owl), *find_permanent(match, owl),
						catalog));
	}

	SUBCASE("haste attacks while sick and vigilance stays untapped")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int runner = add_perm(match, 0, "runner", true);
		const int guard = add_perm(match, 0, "guard", false);
		const std::array<int, 2> atks = {runner, guard};
		CHECK(declare_attackers(match, catalog, 0, atks));
		CHECK(find_permanent(match, runner)->tapped);
		CHECK_FALSE(find_permanent(match, guard)->tapped);
	}

	SUBCASE("first strike opens priority window before regular damage")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int knight = add_perm(match, 0, "knight");
		const int bear = add_perm(match, 1, "bear");
		const std::array<int, 1> atks = {knight};
		CHECK(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(match.phase == Phase::combat_blockers);
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{bear, knight}};
		CHECK(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		// Should pause at first strike damage step with bear already dead and knight unhurt.
		CHECK(match.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(match, bear) == nullptr);
		REQUIRE(find_permanent(match, knight) != nullptr);
		CHECK(find_permanent(match, knight)->damage == 0);
	}

	SUBCASE("deathtouch kills 2 blockers in multi-block with 1 damage each")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int viper = add_perm(match, 0, "viper");
		// Buff viper power to 2 so it can assign 1 lethal deathtouch to each blocker.
		find_permanent(match, viper)->temp_power = 1;
		const int g1 = add_perm(match, 1, "giant");
		const int g2 = add_perm(match, 1, "giant");
		const std::array<int, 1> atks = {viper};
		CHECK(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 2> blks = {
			BlockAssignment{g1, viper},
			BlockAssignment{g2, viper},
		};
		CHECK(declare_blockers(match, catalog, 1, blks));
		REQUIRE(order_blockers(match, catalog, 0, blks));
		pass_both(match, catalog);
		CHECK(find_permanent(match, g1) == nullptr);
		CHECK(find_permanent(match, g2) == nullptr);
		CHECK(find_permanent(match, viper) == nullptr);
	}

	SUBCASE("blocked attacker whose blocker dies deals 0 damage to defender")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int giant = add_perm(match, 0, "giant");
		const int runner = add_perm(match, 1, "runner");
		add_perm(match, 0, "mountain");
		match.players[0].hand = {"bolt"};
		const std::array<int, 1> atks = {giant};
		CHECK(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{runner, giant}};
		CHECK(declare_blockers(match, catalog, 1, blks));
		// Bolt the blocker before damage.
		CHECK(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, runner}));
		pass_both(match, catalog);
		CHECK(find_permanent(match, runner) == nullptr);
		pass_both(match, catalog);
		CHECK(match.players[1].life == 20);
	}
}

TEST_CASE("partial token stack combat and multi-block work authentically")
{
	const CardCatalog catalog = make_test_catalog();
	MatchState match;
	match.phase = Phase::combat_attackers;
	match.active_player = 0;
	match.priority_player = 0;

	std::vector<int> tok_ids;
	for (int i = 0; i < 4; ++i)
	{
		Permanent tok;
		tok.instance_id = match.next_instance_id++;
		tok.card_id = "tok_soldier";
		tok.controller = 0;
		tok.tapped = false;
		tok.summoning_sick = false;
		tok.is_token = true;
		match.battlefield.push_back(tok);
		tok_ids.push_back(tok.instance_id);
	}
	const int opp_bear = add_perm(match, 1, "bear");
	CHECK(occupied_creature_slots(match, catalog, 0) == 1);

	// Attack with only 3 of the 4 tokens.
	const std::array<int, 3> atks = {tok_ids[0], tok_ids[1], tok_ids[2]};
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	CHECK(find_permanent(match, tok_ids[0])->tapped);
	CHECK(find_permanent(match, tok_ids[1])->tapped);
	CHECK(find_permanent(match, tok_ids[2])->tapped);
	CHECK_FALSE(find_permanent(match, tok_ids[3])->tapped);

	pass_both(match, catalog);
	const std::array<BlockAssignment, 1> blks = {BlockAssignment{opp_bear, tok_ids[0]}};
	REQUIRE(declare_blockers(match, catalog, 1, blks));
	pass_both(match, catalog);

	// 1 token died to bear, 2 went through for 2 damage, 1 stayed back untouched.
	CHECK(find_permanent(match, tok_ids[0]) == nullptr);
	CHECK(match.players[1].life == 18);
	CHECK(find_permanent(match, tok_ids[3]) != nullptr);
	CHECK_FALSE(find_permanent(match, tok_ids[3])->tapped);
	CHECK(match.players[0].graveyard.empty());
}

TEST_CASE("v1.4 trample, lifelink, reach, when_attacks, and dual lands")
{
	const CardCatalog catalog = make_test_catalog();

	SUBCASE("reach blocks flying")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int owl = add_perm(match, 0, "owl");
		const int spider = add_perm(match, 1, "spider");
		const std::array<int, 1> atks = {owl};
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		CHECK(
			can_block(match, *find_permanent(match, spider), *find_permanent(match, owl), catalog));
	}

	SUBCASE("trample spills excess damage past blocker and through removed blocker")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int rhino = add_perm(match, 0, "rhino"); // 5/4 trample
		const int bear = add_perm(match, 1, "bear");   // 2/2
		const std::array<int, 1> atks = {rhino};
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{bear, rhino}};
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(match.players[1].life == 17); // 5 - 2 = 3 trample damage!

		// Removed blocker still tramples full 5 through.
		MatchState m2;
		m2.phase = Phase::combat_attackers;
		m2.active_player = 0;
		m2.priority_player = 0;
		const int r2 = add_perm(m2, 0, "rhino");
		const int run = add_perm(m2, 1, "runner");
		add_perm(m2, 0, "mountain");
		m2.players[0].hand = {"bolt"};
		const std::array<int, 1> atks2 = {r2};
		REQUIRE(declare_attackers(m2, catalog, 0, atks2));
		pass_both(m2, catalog);
		const std::array<BlockAssignment, 1> blks2 = {BlockAssignment{run, r2}};
		REQUIRE(declare_blockers(m2, catalog, 1, blks2));
		REQUIRE(cast_spell(m2, catalog, 0, 0, Target{TargetKind::permanent, run}));
		pass_both(m2, catalog);
		CHECK(find_permanent(m2, run) == nullptr);
		pass_both(m2, catalog);
		CHECK(m2.players[1].life == 15);
	}

	SUBCASE("lifelink heals controller simultaneously with combat damage")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].life = 2; // Taking 3 unblocked from bear would kill P1 without lifelink!
		const int bear = add_perm(match, 0, "bear");
		find_permanent(match, bear)->temp_power = 1;	   // 3/2
		const int paladin = add_perm(match, 1, "paladin"); // 3/2 lifelink
		const std::array<int, 1> atks = {bear};
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{paladin, bear}};
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 5); // Blocked + gained 3 from lifelink!
		CHECK_FALSE(match_over(match));
	}

	SUBCASE("when_attacks fires in declare_attackers in APNAP order")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int raider = add_perm(match, 0, "raider", true);
		const int bc = add_perm(match, 0, "battle_cry", false);
		const std::array<int, 2> atks = {raider, bc};
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		// battle_cry self-counter is non-targeted; raider needs a target.
		REQUIRE(needs_trigger_target(match));
		REQUIRE(choose_trigger_target(match, catalog, 0, Target{TargetKind::player, 1}));
		REQUIRE(match.stack.size() == 2);
		pass_both(match, catalog); // raider ping resolves
		pass_both(match, catalog); // battle_cry +1/+1 resolves
		CHECK(match.players[1].life == 19);
		CHECK(find_permanent(match, bc)->plus_one_counters == 1);
	}

	SUBCASE("dual lands enters_tapped, chosen_color tap/undo, and smart auto-tap")
	{
		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].hand = {"dual_wu", "dual_rg"};

		REQUIRE(play_land(match, 0, 0, catalog.require("dual_wu")));
		CHECK(match.battlefield.back().tapped); // enters_tapped = true

		untap_step(match, 0);
		REQUIRE(play_land(match, 0, 0, catalog.require("dual_rg")));
		CHECK_FALSE(match.battlefield.back().tapped); // enters_tapped = false

		const int wu_id = match.battlefield[0].instance_id;
		CHECK_FALSE(tap_land_for_mana(match, catalog, 0, wu_id, ManaColor::red));
		REQUIRE(tap_land_for_mana(match, catalog, 0, wu_id, ManaColor::blue));
		CHECK(match.players[0].mana_pool.colored[color_index(ManaColor::blue)] == 1);
		REQUIRE(undo_last_land_tap(match, catalog, 0));
		CHECK(match.players[0].mana_pool.colored[color_index(ManaColor::blue)] == 0);
		CHECK_FALSE(find_permanent(match, wu_id)->tapped);

		// Auto-tap puzzle: dual_wu {W,U} + dual_ub {U,B} paying WB!
		MatchState puz;
		puz.phase = Phase::main_1;
		puz.active_player = 0;
		puz.priority_player = 0;
		add_perm(puz, 0, "dual_wu");
		add_perm(puz, 0, "dual_ub");
		const auto plan = plan_auto_tap(puz, catalog, 0, parse_mana_cost("WB"));
		REQUIRE(plan.has_value());
		CHECK(plan->size() == 2);

		// Prefers basic land over dual land when basic covers the cost.
		const int basic_w = add_perm(puz, 0, "plains");
		const auto save_dual = plan_auto_tap(puz, catalog, 0, parse_mana_cost("W"));
		REQUIRE(save_dual.has_value());
		REQUIRE(save_dual->size() == 1);
		CHECK(save_dual->front() == basic_w);
	}
}

TEST_CASE("v2.0 keywords: defender, flash, hexproof, indestructible, menace")
{
	CardCatalog catalog;
	catalog.add(make_land("plains", "Plains", ManaColor::white));
	catalog.add(make_land("island", "Island", ManaColor::blue));

	CardDef wall;
	wall.id = "wall";
	wall.name = "Stone Wall";
	wall.type = CardType::creature;
	wall.power = 0;
	wall.toughness = 5;
	wall.keywords.add(Keyword::defender);
	catalog.add(wall);

	CardDef flasher;
	flasher.id = "flasher";
	flasher.name = "Flash Sprite";
	flasher.cost = parse_mana_cost("U");
	flasher.type = CardType::creature;
	flasher.power = 2;
	flasher.toughness = 1;
	flasher.keywords.add(Keyword::flash);
	catalog.add(flasher);

	CardDef hex_guy;
	hex_guy.id = "hex";
	hex_guy.name = "Ward Bear";
	hex_guy.type = CardType::creature;
	hex_guy.power = 2;
	hex_guy.toughness = 2;
	hex_guy.keywords.add(Keyword::hexproof);
	catalog.add(hex_guy);

	CardDef ind_guy;
	ind_guy.id = "ind";
	ind_guy.name = "Iron Golem";
	ind_guy.type = CardType::creature;
	ind_guy.power = 3;
	ind_guy.toughness = 3;
	ind_guy.keywords.add(Keyword::indestructible);
	catalog.add(ind_guy);

	CardDef menace_guy;
	menace_guy.id = "menace";
	menace_guy.name = "Grim Stalker";
	menace_guy.type = CardType::creature;
	menace_guy.power = 3;
	menace_guy.toughness = 2;
	menace_guy.keywords.add(Keyword::menace);
	catalog.add(menace_guy);

	CardDef doom;
	doom.id = "doom";
	doom.name = "Doom";
	doom.type = CardType::instant;
	if (doom.effects.empty())
		doom.effects.emplace_back();
	doom.effects[0].kind = EffectKind::destroy_creature;
	doom.effects[0].target = EffectTarget::creature;
	catalog.add(doom);

	CardDef wipe;
	wipe.id = "wipe";
	wipe.name = "Wrath";
	wipe.type = CardType::sorcery;
	if (wipe.effects.empty())
		wipe.effects.emplace_back();
	wipe.effects[0].kind = EffectKind::destroy_all_creatures;
	catalog.add(wipe);

	CardDef buff;
	buff.id = "buff";
	buff.name = "Shrink";
	buff.type = CardType::instant;
	if (buff.effects.empty())
		buff.effects.emplace_back();
	buff.effects[0].kind = EffectKind::buff_until_eot;
	buff.effects[0].power_delta = 0;
	buff.effects[0].toughness_delta = -3;
	buff.effects[0].target = EffectTarget::creature;
	catalog.add(buff);

	const std::vector<std::string> filler(10, "plains");
	MatchState match = create_match(filler, filler, 42);
	match.battlefield.clear();
	match.players[0].hand.clear();
	match.players[1].hand.clear();

	Permanent p_wall{1, "wall", 0, false, false};
	Permanent p_hex{2, "hex", 1, false, false};
	Permanent p_ind{3, "ind", 1, false, false};
	Permanent p_men{4, "menace", 0, false, false};
	Permanent p_blk1{5, "wall", 1, false, false};
	Permanent p_blk2{6, "wall", 1, false, false};
	Permanent p_land{7, "island", 1, false, false};
	match.next_instance_id = 10;
	match.battlefield = {p_wall, p_hex, p_ind, p_men, p_blk1, p_blk2, p_land};

	CHECK_FALSE(can_attack(match, *find_permanent(match, 1), catalog));
	CHECK(can_attack(match, *find_permanent(match, 4), catalog));

	CHECK_FALSE(is_valid_target(match, catalog, 0, doom, Target{TargetKind::permanent, 2}));
	CHECK(is_valid_target(match, catalog, 1, doom, Target{TargetKind::permanent, 2}));

	// Verify flash casting on opponent's turn with an open creature slot.
	match.config.max_creature_slots = 5;
	match.players[1].hand = {"flasher"};
	match.priority_player = 1;
	CHECK(can_cast_card(match, catalog, 1, 0));
	match.priority_player = 0;
	match.config.max_creature_slots = default_max_creature_slots;

	match.players[0].hand = {"wipe"};
	REQUIRE(cast_spell(match, catalog, 0, 0));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(find_permanent(match, 3) != nullptr);
	CHECK(find_permanent(match, 1) == nullptr);
	CHECK(find_permanent(match, 2) == nullptr);

	match.players[0].hand = {"buff"};
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, 3}));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	CHECK(find_permanent(match, 3) == nullptr);

	Permanent m_atk{20, "menace", 0, false, false};
	Permanent m_b1{21, "wall", 1, false, false};
	Permanent m_b2{22, "wall", 1, false, false};
	match.battlefield = {m_atk, m_b1, m_b2};
	match.phase = Phase::combat_attackers;
	match.combat = {};
	const int atks[] = {20};
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	REQUIRE(pass_priority(match, catalog, 0));
	REQUIRE(pass_priority(match, catalog, 1));
	REQUIRE(needs_blocker_declaration(match));
	const BlockAssignment one_blk[] = {{21, 20}};
	const BlockAssignment two_blk[] = {{21, 20}, {22, 20}};
	CHECK_FALSE(declare_blockers(match, catalog, 1, one_blk));
	CHECK(declare_blockers(match, catalog, 1, two_blk));
}

TEST_CASE("v2.5 double_strike deals damage in both first-strike and regular steps")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("duelist", "Duelist", "2W", 2, 2, {Keyword::double_strike}));
	catalog.add(make_creature("duel_trmp", "Duelist Trample", "3R", 3, 3,
							  {Keyword::double_strike, Keyword::trample}));
	catalog.add(make_creature("saboteur", "Saboteur", "2U", 2, 2, {Keyword::double_strike}));
	CardDef& sab = const_cast<CardDef&>(catalog.require("saboteur"));
	sab.triggers.push_back(
		TriggerDef{TriggerEvent::when_deals_combat_damage,
				   {SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}});

	SUBCASE("unblocked double_strike hits twice and triggers when_deals_combat_damage twice")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].library = {"plains", "island", "mountain"};
		const int s = add_perm(match, 0, "saboteur");
		const std::array<int, 1> atks = {s};
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		CHECK(match.phase == Phase::combat_first_strike_damage);
		CHECK(match.players[1].life == 18);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog); // resolve first draw trigger
		CHECK(match.players[0].hand.size() == 1);
		pass_both(match, catalog); // advance to regular combat_damage
		CHECK(match.phase == Phase::combat_damage);
		CHECK(match.players[1].life == 16);
		REQUIRE(match.stack.size() == 1);
		pass_both(match, catalog); // resolve second draw trigger
		CHECK(match.players[0].hand.size() == 2);
	}

	SUBCASE(
		"blocked double_strike kills blocker in first strike and tramples full power in regular")
	{
		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int dt = add_perm(match, 0, "duel_trmp");
		const int bear = add_perm(match, 1, "bear");
		const std::array<int, 1> atks = {dt};
		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{bear, dt}};
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(match, bear) == nullptr);
		CHECK(match.players[1].life == 19); // 3 - 2 = 1 trample in first strike
		pass_both(match, catalog);
		CHECK(match.phase == Phase::combat_damage);
		CHECK(match.players[1].life == 16); // full 3 trample in regular step
	}
}

TEST_CASE("v2.5 cant_attack and cant_block enforced directly and via Aura")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("pacified_atk", "No Atk", "1W", 2, 2, {Keyword::cant_attack}));
	catalog.add(make_creature("pacified_blk", "No Blk", "1R", 2, 2, {Keyword::cant_block}));
	CardDef pacify;
	pacify.id = "pacify";
	pacify.name = "Pacify";
	pacify.cost = parse_mana_cost("1W");
	pacify.type = CardType::enchantment;
	pacify.is_aura = true;
	pacify.grants_keywords.add(Keyword::cant_attack);
	pacify.grants_keywords.add(Keyword::cant_block);
	catalog.add(pacify);

	MatchState match;
	match.phase = Phase::main_1;
	match.active_player = 0;
	match.priority_player = 0;
	add_perm(match, 0, "plains");
	add_perm(match, 0, "plains");
	const int bear = add_perm(match, 1, "bear");
	const int no_atk = add_perm(match, 0, "pacified_atk");
	const int no_blk = add_perm(match, 1, "pacified_blk");
	const int normal = add_perm(match, 0, "guard");

	CHECK_FALSE(can_attack(match, *find_permanent(match, no_atk), catalog));
	CHECK(can_attack(match, *find_permanent(match, normal), catalog));

	// Pacify enemy bear so it can neither attack nor block.
	match.players[0].hand = {"pacify"};
	REQUIRE(cast_spell(match, catalog, 0, 0, Target{TargetKind::permanent, bear}));
	pass_both(match, catalog);

	match.phase = Phase::combat_attackers;
	match.combat.attackers_declared = false;
	const std::array<int, 1> atks = {normal};
	REQUIRE(declare_attackers(match, catalog, 0, atks));
	CHECK_FALSE(
		can_block(match, *find_permanent(match, bear), *find_permanent(match, normal), catalog));
	CHECK_FALSE(
		can_block(match, *find_permanent(match, no_blk), *find_permanent(match, normal), catalog));

	match.active_player = 1;
	CHECK_FALSE(can_attack(match, *find_permanent(match, bear), catalog));
}

TEST_CASE("v2.5 preview_combat_outcomes matches double strike, deathtouch, trample, lifelink, "
		  "indestructible")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("ds_trmp_ll", "Apex Duelist", "3WR", 3, 3,
							  {Keyword::double_strike, Keyword::trample, Keyword::lifelink}));
	catalog.add(make_creature("dt_wall", "DT Wall", "1B", 1, 4, {Keyword::deathtouch}));
	catalog.add(make_creature("ind_blk", "Ind Blk", "2W", 1, 1, {Keyword::indestructible}));

	MatchState match;
	match.phase = Phase::combat_blockers;
	match.active_player = 0;
	match.priority_player = 1;
	const int atk_ds = add_perm(match, 0, "ds_trmp_ll");
	const int atk_unblk = add_perm(match, 0, "paladin");
	const int blk_ind = add_perm(match, 1, "ind_blk");
	const int blk_dt = add_perm(match, 1, "dt_wall");

	const std::array<int, 2> atks = {atk_ds, atk_unblk};
	const std::array<BlockAssignment, 2> blks = {
		BlockAssignment{blk_ind, atk_ds},
		BlockAssignment{blk_dt, atk_ds},
	};
	const auto previews = preview_combat_outcomes(match, catalog, atks, blks);
	REQUIRE(previews.size() == 2);

	// Double strike + trample (3) blocked by 1/1 ind (1 dmg in FS, 0 lethal left in reg) and 1/4 dt
	// (2 in FS, 2 in reg -> dies).
	CHECK(previews[0].attacker_id == atk_ds);
	CHECK(previews[0].attacker_dies); // dt_wall survives FS and kills attacker in regular step
	CHECK(previews[0].dead_blocker_ids == std::vector<int>{blk_dt});
	CHECK(previews[0].trample_damage_to_player ==
		  1); // 0 in FS (1 to ind, 2 to dt); 1 in reg (0 to ind, 2 to dt, 1 trample)
	CHECK(previews[0].attacker_lifelink_gain == 6);

	// Unblocked 3/2 lifelink paladin deals 3 unblocked & gains 3 life.
	CHECK(previews[1].attacker_id == atk_unblk);
	CHECK_FALSE(previews[1].attacker_dies);
	CHECK(previews[1].unblocked_damage_to_player == 3);
	CHECK(previews[1].attacker_lifelink_gain == 3);
}

TEST_CASE("wave1c combat lethality, draw SBA, and preview_combat_outcomes parity")
{
	CardCatalog catalog = make_test_catalog();

	SUBCASE("defender at 2 life blocking 5/5 trample with 3/3 lifelink survives at 3 life")
	{
		catalog.add(make_creature("trmp_55", "Stampeder", "3G", 5, 5, {Keyword::trample}));
		catalog.add(make_creature("ll_33", "Lifelinker", "2W", 3, 3, {Keyword::lifelink}));

		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].life = 2;
		const int atk = add_perm(match, 0, "trmp_55");
		const int blk = add_perm(match, 1, "ll_33");

		const std::array<int, 1> atks = {atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};
		const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
		REQUIRE(preview.size() == 1);
		CHECK(preview[0].trample_damage_to_player == 2);
		CHECK(preview[0].blocker_lifelink_gain == 3);
		CHECK_FALSE(preview[0].attacker_dies);
		CHECK(preview[0].dead_blocker_ids == std::vector<int>{blk});

		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 3);
		CHECK_FALSE(match_over(match));
		CHECK(find_permanent(match, atk) != nullptr);
		CHECK(find_permanent(match, blk) == nullptr);
	}

	SUBCASE("first-strike trample lethal kills defender before regular-step lifelink fires")
	{
		catalog.add(make_creature("fs_trmp_55", "Swift Trampler", "4R", 5, 5,
								  {Keyword::first_strike, Keyword::trample}));
		catalog.add(make_creature("ll_33", "Lifelinker", "2W", 3, 3, {Keyword::lifelink}));

		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[1].life = 2;
		const int atk = add_perm(match, 0, "fs_trmp_55");
		const int blk = add_perm(match, 1, "ll_33");

		const std::array<int, 1> atks = {atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};
		const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
		REQUIRE(preview.size() == 1);
		CHECK(preview[0].trample_damage_to_player == 2);
		CHECK(preview[0].blocker_lifelink_gain == 0);
		CHECK_FALSE(preview[0].attacker_dies);
		CHECK(preview[0].dead_blocker_ids == std::vector<int>{blk});

		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog);
		CHECK(match.players[1].life == 0);
		CHECK(match_over(match));
		REQUIRE(match.winner.has_value());
		CHECK(*match.winner == 0);
		CHECK_FALSE(match.is_draw);
	}

	SUBCASE("deal_damage_all dropping both players to <= 0 sets is_draw with no winner")
	{
		CardDef quake =
			make_spell("quake", "Quake", "2R", CardType::sorcery, EffectKind::deal_damage_all, 4);
		if (quake.effects.empty())
			quake.effects.emplace_back();
		quake.effects[0].target = EffectTarget::any;
		catalog.add(quake);

		MatchState match;
		match.phase = Phase::main_1;
		match.active_player = 0;
		match.priority_player = 0;
		match.players[0].life = 3;
		match.players[1].life = 4;
		add_perm(match, 0, "mountain");
		add_perm(match, 0, "mountain");
		add_perm(match, 0, "mountain");
		match.players[0].hand = {"quake"};

		REQUIRE(cast_spell(match, catalog, 0, 0));
		pass_both(match, catalog);
		CHECK(match.players[0].life == -1);
		CHECK(match.players[1].life == 0);
		CHECK(match_over(match));
		CHECK(match.is_draw);
		CHECK_FALSE(match.winner.has_value());
	}

	SUBCASE("double_strike + deathtouch + trample matches preview across 5/5, multi-block, and "
			"indestructible")
	{
		catalog.add(make_creature("ds_dt_trmp", "Apex Viper", "4BG", 3, 3,
								  {Keyword::double_strike, Keyword::deathtouch, Keyword::trample}));
		catalog.add(make_creature("big_55", "Goliath", "4G", 5, 5));
		catalog.add(make_creature("wall_24", "Bulwark", "2W", 2, 4));
		catalog.add(
			make_creature("ind_25", "Eternal Guard", "4W", 2, 5, {Keyword::indestructible}));

		auto run_and_verify = [&](const std::vector<const char*>& blocker_cards,
								  int expected_trample, bool expected_atk_dies,
								  std::size_t expected_dead_blockers)
		{
			MatchState match;
			match.phase = Phase::combat_attackers;
			match.active_player = 0;
			match.priority_player = 0;
			const int atk = add_perm(match, 0, "ds_dt_trmp");
			std::vector<BlockAssignment> blks;
			for (const char* cid : blocker_cards)
			{
				blks.push_back(BlockAssignment{add_perm(match, 1, cid), atk});
			}
			const std::array<int, 1> atks = {atk};
			const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
			REQUIRE(preview.size() == 1);
			CHECK(preview[0].trample_damage_to_player == expected_trample);
			CHECK(preview[0].attacker_dies == expected_atk_dies);
			CHECK(preview[0].dead_blocker_ids.size() == expected_dead_blockers);

			REQUIRE(declare_attackers(match, catalog, 0, atks));
			pass_both(match, catalog);
			REQUIRE(declare_blockers(match, catalog, 1, blks));
			if (needs_blocker_order(match))
			{
				REQUIRE(order_blockers(match, catalog, 0, blks));
			}
			pass_both(match, catalog); // first strike damage
			if (!match_over(match) && match.phase == Phase::combat_first_strike_damage)
			{
				pass_both(match, catalog); // regular damage
			}
			CHECK(20 - match.players[1].life == preview[0].trample_damage_to_player);
			CHECK((find_permanent(match, atk) == nullptr) == preview[0].attacker_dies);
			for (const BlockAssignment& b : blks)
			{
				const bool expected_dead =
					std::find(preview[0].dead_blocker_ids.begin(),
							  preview[0].dead_blocker_ids.end(),
							  b.blocker_id) != preview[0].dead_blocker_ids.end();
				CHECK((find_permanent(match, b.blocker_id) == nullptr) == expected_dead);
			}
		};

		// vs 5/5: FS deals 1 DT + tramples 2 (5/5 dies); Reg tramples 3 -> total 5.
		run_and_verify({"big_55"}, 5, false, 1);
		// vs two 2/4s: FS deals 1 DT each + tramples 1 (both die); Reg tramples 3 -> total 4.
		run_and_verify({"wall_24", "wall_24"}, 4, false, 2);
		// vs 2/5 indestructible: FS deals 1 DT + tramples 2; SBA clears DT flag while keeping 1
		// marked damage, so Reg assigns 1 DT + tramples 2 -> total 4 (CR 704.5h / 702.2c /
		// 702.19b).
		run_and_verify({"ind_25"}, 4, false, 0);
	}

	SUBCASE("preview_combat_outcomes cascades lord death between first strike and regular steps")
	{
		CardDef lord = make_creature("fs_lord", "War Lord", "2W", 2, 2);
		lord.static_buffs.push_back(
			StaticBuffDef{StaticBuffScope::other_friendly_creatures, "", 0, 1, {}});
		catalog.add(lord);
		catalog.add(make_creature("ally_21", "Squire", "1W", 2, 1));
		catalog.add(make_creature("fs_22", "Duelist", "1R", 2, 2, {Keyword::first_strike}));

		MatchState match;
		match.phase = Phase::combat_attackers;
		match.active_player = 0;
		match.priority_player = 0;
		const int atk_lord = add_perm(match, 0, "fs_lord");
		const int atk_squire = add_perm(match, 0, "ally_21");
		const int blk_fs = add_perm(match, 1, "fs_22");
		const int blk_bear = add_perm(match, 1, "bear");
		find_permanent(match, atk_squire)->damage = 1; // survives only with lord's +0/+1

		const std::array<int, 2> atks = {atk_lord, atk_squire};
		const std::array<BlockAssignment, 2> blks = {
			BlockAssignment{blk_fs, atk_lord},
			BlockAssignment{blk_bear, atk_squire},
		};
		const auto preview = preview_combat_outcomes(match, catalog, atks, blks);
		REQUIRE(preview.size() == 2);
		CHECK(preview[0].attacker_dies); // fs_22 kills lord in FS
		CHECK(preview[1].attacker_dies); // lord death removes +0/+1 -> squire dies to 1 marked dmg
										 // before reg step
		CHECK(preview[1].dead_blocker_ids.empty()); // squire died before dealing regular damage

		REQUIRE(declare_attackers(match, catalog, 0, atks));
		pass_both(match, catalog);
		REQUIRE(declare_blockers(match, catalog, 1, blks));
		pass_both(match, catalog); // FS step kills lord and cascades to squire
		CHECK(find_permanent(match, atk_lord) == nullptr);
		CHECK(find_permanent(match, atk_squire) == nullptr);
		pass_both(match, catalog); // regular step
		CHECK(find_permanent(match, blk_bear) != nullptr);
	}
}

TEST_CASE("wave1c mid-combat preview parity after first-strike damage and 3+ blocker overflow")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("fs_ll_33", "Swift Saint", "2W", 3, 3,
							  {Keyword::first_strike, Keyword::lifelink}));
	catalog.add(make_creature("ds_33", "Twin Blade", "2W", 3, 3, {Keyword::double_strike}));
	catalog.add(make_creature("ds_trmp_33", "Twin Trampler", "3G", 3, 3,
							  {Keyword::double_strike, Keyword::trample}));
	catalog.add(make_creature("wall_25", "Iron Wall", "2W", 2, 5));
	catalog.add(make_creature("ds_dt_trmp", "Apex Viper", "4BG", 3, 3,
							  {Keyword::double_strike, Keyword::deathtouch, Keyword::trample}));
	catalog.add(make_creature("wall_24", "Bulwark", "2W", 2, 4));

	SUBCASE("first-strike lifelink attacker with cleared blocker does not double-count in preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "fs_ll_33");
		const int blk = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = {atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog); // resolves first-strike damage; enters combat_first_strike_damage

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(m, blk) == nullptr);
		CHECK(m.players[0].life == 23);

		const auto mid_preview =
			preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].unblocked_damage_to_player == 0);
		CHECK(mid_preview[0].trample_damage_to_player == 0);
		CHECK(mid_preview[0].attacker_lifelink_gain == 0);
		CHECK_FALSE(mid_preview[0].attacker_dies);

		pass_both(m, catalog); // regular damage step
		CHECK(m.players[0].life == 23);
		CHECK(m.players[1].life == 20);
		CHECK(find_permanent(m, atk) != nullptr);
	}

	SUBCASE("double_strike without trample and cleared blocker previews 0 unblocked damage")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "ds_33");
		const int blk = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = {atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		CHECK(find_permanent(m, blk) == nullptr);
		const auto mid_preview =
			preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].unblocked_damage_to_player == 0);
		CHECK(mid_preview[0].trample_damage_to_player == 0);
		CHECK_FALSE(mid_preview[0].attacker_dies);

		pass_both(m, catalog);
		CHECK(m.players[1].life == 20);
		CHECK(find_permanent(m, atk) != nullptr);
	}

	SUBCASE("double_strike trample with cleared blocker previews only regular step damage")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "ds_trmp_33");
		const int blk = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = {atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		const int life_after_fs = m.players[1].life;
		CHECK(life_after_fs == 19); // 1 trample left after killing 2/2
		const auto mid_preview =
			preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].unblocked_damage_to_player == 0);
		CHECK(mid_preview[0].trample_damage_to_player == 3);
		CHECK_FALSE(mid_preview[0].attacker_dies);

		pass_both(m, catalog);
		CHECK(life_after_fs - m.players[1].life == 3);
	}

	SUBCASE(
		"first-strike attacker vs surviving wall does not double-hit wall in mid-combat preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "knight"); // 2/2 first_strike
		const int blk = add_perm(m, 1, "wall_25");
		const std::array<int, 1> atks = {atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(m.phase == Phase::combat_first_strike_damage);
		REQUIRE(find_permanent(m, blk) != nullptr);
		CHECK(find_permanent(m, blk)->damage == 2);
		const auto mid_preview =
			preview_combat_outcomes(m, catalog, m.combat.attackers, m.combat.blocks);
		REQUIRE(mid_preview.size() == 1);
		CHECK(mid_preview[0].attacker_dies);
		CHECK(mid_preview[0].dead_blocker_ids.empty());

		pass_both(m, catalog);
		CHECK(find_permanent(m, atk) == nullptr);
		REQUIRE(find_permanent(m, blk) != nullptr);
		CHECK(find_permanent(m, blk)->damage == 2);
	}

	SUBCASE("3-blocker and 4-blocker gang blocks overflow inline preview storage cleanly")
	{
		auto verify_gang = [&](const char* atk_id, const std::vector<const char*>& blk_ids,
							   int expected_trample, bool expected_atk_dies,
							   std::size_t expected_dead_blks)
		{
			MatchState m;
			m.phase = Phase::combat_attackers;
			m.active_player = 0;
			m.priority_player = 0;
			const int atk = add_perm(m, 0, atk_id);
			std::vector<BlockAssignment> blks;
			for (const char* cid : blk_ids)
			{
				blks.push_back(BlockAssignment{add_perm(m, 1, cid), atk});
			}
			const std::array<int, 1> atks = {atk};
			const auto preview = preview_combat_outcomes(m, catalog, atks, blks);
			REQUIRE(preview.size() == 1);
			CHECK(preview[0].trample_damage_to_player == expected_trample);
			CHECK(preview[0].attacker_dies == expected_atk_dies);
			CHECK(preview[0].dead_blocker_ids.size() == expected_dead_blks);

			REQUIRE(declare_attackers(m, catalog, 0, atks));
			pass_both(m, catalog);
			REQUIRE(declare_blockers(m, catalog, 1, blks));
			if (needs_blocker_order(m))
			{
				REQUIRE(order_blockers(m, catalog, 0, blks));
			}
			pass_both(m, catalog);
			if (!match_over(m) && m.phase == Phase::combat_first_strike_damage)
			{
				pass_both(m, catalog);
			}
			CHECK(20 - m.players[1].life == preview[0].trample_damage_to_player);
			CHECK((find_permanent(m, atk) == nullptr) == preview[0].attacker_dies);
			for (const BlockAssignment& b : blks)
			{
				const bool expected_dead =
					std::find(preview[0].dead_blocker_ids.begin(),
							  preview[0].dead_blocker_ids.end(),
							  b.blocker_id) != preview[0].dead_blocker_ids.end();
				CHECK((find_permanent(m, b.blocker_id) == nullptr) == expected_dead);
			}
		};

		// 3x 2/4s vs 3/3 double_strike deathtouch trample: FS assigns 1 DT each (all 3 die); Reg
		// tramples 3.
		verify_gang("ds_dt_trmp", {"wall_24", "wall_24", "wall_24"}, 3, false, 3);
		// 4x 2/2 bears vs 5/4 trample rhino: rhino kills first 2 bears, dies to 8 damage, tramples
		// 0.
		verify_gang("rhino", {"bear", "bear", "bear", "bear"}, 0, true, 2);
	}
}

TEST_CASE("wave1d: blocker ordering and buff_until_eot temporary keywords")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("wall_23", "Wall 2/3", "1W", 2, 3));
	catalog.add(make_creature("chump_12", "Chump 1/2", "1W", 1, 2));
	catalog.add(make_creature("brute_33", "Brute 3/3", "2G", 3, 3));

	SUBCASE("attacker orders multi-blockers, rejects invalid calls, and changes combat deaths")
	{
		auto setup_multiblock = [&](MatchState& m, int& atk, int& blk_big, int& blk_small)
		{
			m.phase = Phase::combat_attackers;
			m.active_player = 0;
			m.priority_player = 0;
			atk = add_perm(m, 0, "brute_33");
			blk_big = add_perm(m, 1, "wall_23");
			blk_small = add_perm(m, 1, "chump_12");
			REQUIRE(declare_attackers(m, catalog, 0, std::array<int, 1>{atk}));
			pass_both(m, catalog);
			REQUIRE(
				declare_blockers(m, catalog, 1,
								 std::array<BlockAssignment, 2>{BlockAssignment{blk_big, atk},
																BlockAssignment{blk_small, atk}}));
			REQUIRE(needs_blocker_order(m));
		};

		MatchState m1;
		int atk1 = 0, big1 = 0, small1 = 0;
		setup_multiblock(m1, atk1, big1, small1);
		// Defender cannot order; invalid permutation rejected; pass_priority blocked while
		// ordering.
		CHECK_FALSE(order_blockers(m1, catalog, 1, atk1, std::array<int, 2>{big1, small1}));
		CHECK_FALSE(order_blockers(m1, catalog, 0, atk1, std::array<int, 2>{big1, big1}));
		CHECK_FALSE(pass_priority(m1, catalog, 0));

		// Ordering 2/3 first kills 2/3 and leaves 1/2 alive.
		REQUIRE(order_blockers(m1, catalog, 0, atk1, std::array<int, 2>{big1, small1}));
		CHECK_FALSE(needs_blocker_order(m1));
		pass_both(m1, catalog); // resolves combat damage
		CHECK(find_permanent(m1, big1) == nullptr);
		CHECK(find_permanent(m1, small1) != nullptr);
		CHECK(find_permanent(m1, atk1) == nullptr);

		// Ordering 1/2 first using BlockAssignment overload kills 1/2 and leaves 2/3 alive.
		MatchState m2;
		int atk2 = 0, big2 = 0, small2 = 0;
		setup_multiblock(m2, atk2, big2, small2);
		REQUIRE(order_blockers(m2, catalog, 0,
							   std::array<BlockAssignment, 2>{BlockAssignment{small2, atk2},
															  BlockAssignment{big2, atk2}}));
		CHECK_FALSE(needs_blocker_order(m2));
		pass_both(m2, catalog);
		CHECK(find_permanent(m2, small2) == nullptr);
		CHECK(find_permanent(m2, big2) != nullptr);
		CHECK(find_permanent(m2, atk2) == nullptr);
	}

	SUBCASE("buff_until_eot grants temp_keywords that apply immediately and clear at cleanup")
	{
		CardDef shield_trick = make_spell("shield_trick", "Aegis Veil", "W", CardType::instant,
										  EffectKind::buff_until_eot, 0, 0, 1);
		if (shield_trick.effects.empty())
			shield_trick.effects.emplace_back();
		shield_trick.effects[0].target = EffectTarget::friendly_creature;
		shield_trick.effects[0].grants_keywords.add(Keyword::indestructible);
		shield_trick.effects[0].grants_keywords.add(Keyword::flying);
		catalog.add(shield_trick);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		const int bear_id = add_perm(m, 0, "bear");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"shield_trick", "bolt"};
		m.players[0].library = {"plains"};
		m.players[1].library = {"plains"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bear_id}));
		pass_both(m, catalog);
		const Permanent* bear = find_permanent(m, bear_id);
		REQUIRE(bear != nullptr);
		CHECK(bear->temp_keywords.has(Keyword::indestructible));
		CHECK(bear->temp_keywords.has(Keyword::flying));
		CHECK(effective_keywords(m, *bear, catalog).has(Keyword::indestructible));
		CHECK(effective_keywords(m, *bear, catalog).has(Keyword::flying));

		// Lethal damage does not kill the buffed bear while indestructible is active.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bear_id}));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bear_id) != nullptr);

		// Pass through turn end into player 1's turn: temp_keywords and damage clear.
		pass_both(m, catalog); // main_1 -> combat_attackers
		REQUIRE(declare_attackers(m, catalog, 0, std::span<const int>{})); // -> main_2
		pass_both(m, catalog);											   // main_2 -> end
		pass_both(m, catalog); // end -> cleanup -> next turn main_1
		REQUIRE(m.turn_number == 2);
		bear = find_permanent(m, bear_id);
		REQUIRE(bear != nullptr);
		CHECK(bear->temp_keywords.empty());
		CHECK(bear->damage == 0);
		CHECK_FALSE(effective_keywords(m, *bear, catalog).has(Keyword::indestructible));
		CHECK_FALSE(effective_keywords(m, *bear, catalog).has(Keyword::flying));
	}
}

TEST_CASE("wave1c: replacement effects, prevent_combat_damage, shield_counters, protection, "
		  "cast/leaves triggers, and prowess")
{
	SUBCASE("enum codecs and ManaColorFlags helpers")
	{
		CHECK(to_string(ReplacementKind::none) == "none");
		CHECK(to_string(ReplacementKind::enters_with_plus_counters) == "enters_with_plus_counters");
		CHECK(to_string(ReplacementKind::exile_instead_of_graveyard) ==
			  "exile_instead_of_graveyard");
		CHECK(to_string(ReplacementKind::prevent_next_damage) == "prevent_next_damage");
		CHECK(to_string(ReplacementKind::double_tokens) == "double_tokens");
		CHECK(parse_replacement_kind("enters_with_plus_counters") ==
			  ReplacementKind::enters_with_plus_counters);
		CHECK(parse_replacement_kind("exile_instead_of_graveyard") ==
			  ReplacementKind::exile_instead_of_graveyard);
		CHECK(parse_replacement_kind("prevent_next_damage") ==
			  ReplacementKind::prevent_next_damage);
		CHECK(parse_replacement_kind("double_tokens") == ReplacementKind::double_tokens);
		CHECK_THROWS_AS(parse_replacement_kind("bogus_rep"), std::invalid_argument);

		CHECK(parse_trigger_event(to_string(TriggerEvent::when_cast_self)) ==
			  TriggerEvent::when_cast_self);
		CHECK(parse_trigger_event(to_string(TriggerEvent::when_cast_creature)) ==
			  TriggerEvent::when_cast_creature);
		CHECK(parse_trigger_event(to_string(TriggerEvent::when_leaves_battlefield)) ==
			  TriggerEvent::when_leaves_battlefield);

		CHECK(parse_effect_kind(to_string(EffectKind::prevent_combat_damage)) ==
			  EffectKind::prevent_combat_damage);
		CHECK(parse_effect_kind(to_string(EffectKind::add_shield_counters)) ==
			  EffectKind::add_shield_counters);
		CHECK(parse_effect_kind(to_string(EffectKind::add_minus_counters)) ==
			  EffectKind::add_minus_counters);
		CHECK(parse_effect_kind(to_string(EffectKind::add_keyword_counter)) ==
			  EffectKind::add_keyword_counter);
		CHECK(parse_effect_kind(to_string(EffectKind::add_stun_counters)) ==
			  EffectKind::add_stun_counters);
		CHECK(parse_effect_kind(to_string(EffectKind::add_charge_counters)) ==
			  EffectKind::add_charge_counters);

		ManaColorFlags flags;
		CHECK(flags.empty());
		CHECK(flags.count() == 0);
		flags.add(ManaColor::red);
		flags.add(ManaColor::white);
		flags.add(ManaColor::red);
		CHECK(flags.has(ManaColor::red));
		CHECK(flags.has(ManaColor::white));
		CHECK_FALSE(flags.has(ManaColor::blue));
		CHECK(flags.count() == 2);
		flags.remove(ManaColor::red);
		CHECK_FALSE(flags.has(ManaColor::red));
		CHECK(flags.count() == 1);
		flags.clear();
		CHECK(flags.empty());

		CardDef multi_spell =
			make_spell("rw_spell", "RW Spell", "RW", CardType::instant, EffectKind::gain_life, 1);
		const ManaColorFlags spell_colors = card_color_flags(multi_spell);
		CHECK(spell_colors.has(ManaColor::red));
		CHECK(spell_colors.has(ManaColor::white));
		CHECK(spell_colors.count() == 2);

		ManaColorFlags prot_red;
		prot_red.add(ManaColor::red);
		CHECK(source_matches_protection(prot_red, &multi_spell));
		CHECK_FALSE(source_matches_protection(prot_red, nullptr));
		ManaColorFlags prot_blue;
		prot_blue.add(ManaColor::blue);
		CHECK_FALSE(source_matches_protection(prot_blue, &multi_spell));
	}

	SUBCASE("enters_with_plus_counters saves 0/0 creatures before SBAs and honors scoping")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef self_zero = make_creature("self_zero", "Hydra Hatchling", "G", 0, 0);
		self_zero.replacements.push_back(
			ReplacementDef{ReplacementKind::enters_with_plus_counters, 2, true, true});
		catalog.add(self_zero);

		CardDef bare_zero = make_creature("bare_zero", "Blank Construct", "G", 0, 0);
		catalog.add(bare_zero);

		CardDef ally_anthem = make_spell("ally_anthem", "Growth Banner", "1G",
										 CardType::enchantment, EffectKind::none);
		ally_anthem.replacements.push_back(
			ReplacementDef{ReplacementKind::enters_with_plus_counters, 1, true, false});
		catalog.add(ally_anthem);

		CardDef global_anthem = make_spell("global_anthem", "Shared Banner", "1G",
										   CardType::enchantment, EffectKind::none);
		global_anthem.replacements.push_back(
			ReplacementDef{ReplacementKind::enters_with_plus_counters, 1, false, false});
		catalog.add(global_anthem);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "ally_anthem");
		m.players[0].hand = {"self_zero"};

		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);

		// Enters with 2 (self) + 1 (ally anthem) = 3 +1/+1 counters and survives SBAs.
		const Permanent* entered = nullptr;
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "self_zero")
			{
				entered = &p;
			}
		}
		REQUIRE(entered != nullptr);
		CHECK(entered->plus_one_counters == 3);
		CHECK(effective_power(m, *entered, catalog) == 3);
		CHECK(effective_toughness(m, *entered, catalog) == 3);

		// controller_only = true does NOT save opponent's 0/0.
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "forest");
		m.players[1].hand = {"bare_zero"};
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		CHECK(std::find(m.players[1].graveyard.begin(), m.players[1].graveyard.end(),
						"bare_zero") != m.players[1].graveyard.end());

		// controller_only = false saves opponent's 0/0.
		add_perm(m, 0, "global_anthem");
		add_perm(m, 1, "forest");
		m.players[1].hand = {"bare_zero"};
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		const Permanent* opp_zero = nullptr;
		for (const Permanent& p : m.battlefield)
		{
			if (p.controller == 1 && p.card_id == "bare_zero")
			{
				opp_zero = &p;
			}
		}
		REQUIRE(opp_zero != nullptr);
		CHECK(opp_zero->plus_one_counters == 1);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);
	}

	SUBCASE(
		"exile_instead_of_graveyard suppresses death triggers but keeps when_leaves_battlefield")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef leaf_martyr = make_creature("leaf_martyr", "Rift Martyr", "B", 1, 1);
		leaf_martyr.triggers.push_back(TriggerDef{
			TriggerEvent::when_dies,
			{SpellEffect{EffectKind::gain_life, 5, 0, 0, EffectTarget::default_target}}});
		leaf_martyr.triggers.push_back(TriggerDef{
			TriggerEvent::when_leaves_battlefield,
			{SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
		catalog.add(leaf_martyr);

		CardDef watcher = make_creature("death_watcher", "Soul Watcher", "B", 1, 1);
		watcher.triggers.push_back(TriggerDef{
			TriggerEvent::when_any_creature_dies,
			{SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::default_target}}});
		catalog.add(watcher);

		CardDef rip_ench =
			make_spell("rip_ench", "Rest Seal", "1W", CardType::enchantment, EffectKind::none);
		rip_ench.replacements.push_back(
			ReplacementDef{ReplacementKind::exile_instead_of_graveyard, 0, false, false});
		catalog.add(rip_ench);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "rip_ench");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int martyr_id = add_perm(m, 0, "leaf_martyr");
		add_perm(m, 0, "death_watcher");
		m.players[0].hand = {"destroy"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, martyr_id}));
		pass_both(m, catalog);
		// Resolve when_leaves_battlefield trigger.
		REQUIRE_FALSE(m.stack.empty());
		pass_both(m, catalog);

		CHECK(std::find(m.players[0].exile.begin(), m.players[0].exile.end(), "leaf_martyr") !=
			  m.players[0].exile.end());
		CHECK(std::find(m.players[0].graveyard.begin(), m.players[0].graveyard.end(),
						"leaf_martyr") == m.players[0].graveyard.end());
		CHECK(m.players[0].life == 22); // +2 from when_leaves_battlefield, NOT +5 from when_dies
		CHECK(m.players[1].life == 20); // when_any_creature_dies suppressed

		// Global replacement redirects opponent's death_ping to exile and suppresses its when_dies
		// trigger.
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int opp_dp = add_perm(m, 1, "death_ping");
		m.players[0].hand = {"destroy"};
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, opp_dp}));
		pass_both(m, catalog);
		REQUIRE(m.players[1].exile.size() == 1);
		CHECK(m.players[1].exile[0] == "death_ping");
		CHECK(m.players[1].graveyard.empty());
		CHECK(m.stack.empty());
		CHECK(m.pending_triggers.empty());
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		// controller_only=true, self_only=false exiles controller permanents while opponent
		// permanents die normally.
		CardDef ctrl_rip =
			make_spell("ctrl_rip", "One-Sided Seal", "1W", CardType::enchantment, EffectKind::none);
		ctrl_rip.replacements.push_back(
			ReplacementDef{ReplacementKind::exile_instead_of_graveyard, 0, true, false});
		catalog.add(ctrl_rip);

		MatchState mc;
		mc.phase = Phase::main_1;
		mc.active_player = 0;
		mc.priority_player = 0;
		add_perm(mc, 0, "ctrl_rip");
		for (int i = 0; i < 6; ++i)
		{
			add_perm(mc, 0, "swamp");
		}
		const int own_martyr = add_perm(mc, 0, "leaf_martyr");
		const int opp_death_ping = add_perm(mc, 1, "death_ping");
		mc.players[0].hand = {"destroy", "destroy"};

		REQUIRE(cast_spell(mc, catalog, 0, 0, Target{TargetKind::permanent, own_martyr}));
		pass_both(mc, catalog);
		REQUIRE_FALSE(mc.stack.empty()); // when_leaves_battlefield only
		pass_both(mc, catalog);
		// controller_only=true, self_only=false also exiles player 0's resolved sorcery
		// ("destroy").
		CHECK(mc.players[0].exile == std::vector<std::string>{"leaf_martyr", "destroy"});
		CHECK(std::find(mc.players[0].graveyard.begin(), mc.players[0].graveyard.end(),
						"leaf_martyr") == mc.players[0].graveyard.end());
		CHECK(mc.players[0].life == 22); // +2 from when_leaves_battlefield, NOT +5 from when_dies

		REQUIRE(cast_spell(mc, catalog, 0, 0, Target{TargetKind::permanent, opp_death_ping}));
		pass_both(mc, catalog);
		REQUIRE(mc.players[1].graveyard == std::vector<std::string>{"death_ping"});
		CHECK(mc.players[1].exile.empty());
		REQUIRE(needs_trigger_target(mc));
		REQUIRE(choose_trigger_target(mc, catalog, 1, Target{TargetKind::player, 0}));
		pass_both(mc, catalog);
		CHECK(mc.players[0].life == 20); // opponent's when_dies fired normally
		err.clear();
		CHECK_MESSAGE(check_match_invariants(mc, catalog, &err), err);
	}

	SUBCASE("prevent_next_damage absorbs spell and combat damage and updates preview")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef warded_bear = make_creature("warded_bear", "Warded Bear", "1G", 2, 2);
		warded_bear.replacements.push_back(
			ReplacementDef{ReplacementKind::prevent_next_damage, 3, true, true});
		catalog.add(warded_bear);

		CardDef aura_prev =
			make_spell("aura_prev", "Mist Screen", "1W", CardType::enchantment, EffectKind::none);
		aura_prev.replacements.push_back(
			ReplacementDef{ReplacementKind::prevent_next_damage, 2, true, false});
		catalog.add(aura_prev);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "forest");
		add_perm(m, 0, "forest");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"warded_bear", "bolt", "bolt"};

		// Cast warded_bear so enter_battlefield populates perm.replacements.
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		int wb_id = 0;
		for (const Permanent& p : m.battlefield)
		{
			if (p.card_id == "warded_bear")
			{
				wb_id = p.instance_id;
			}
		}
		REQUIRE(wb_id > 0);
		REQUIRE(find_permanent(m, wb_id)->replacements.size() == 1);
		CHECK(find_permanent(m, wb_id)->replacements[0].amount == 3);

		// First Bolt (2 damage) completely prevented, 1 prevention remains.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, wb_id}));
		pass_both(m, catalog);
		CHECK(find_permanent(m, wb_id)->damage == 0);
		REQUIRE(find_permanent(m, wb_id)->replacements.size() == 1);
		CHECK(find_permanent(m, wb_id)->replacements[0].amount == 1);

		// Second Bolt (2 damage): 1 prevented, 1 marked, replacement exhausted and removed.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, wb_id}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, wb_id) != nullptr);
		CHECK(find_permanent(m, wb_id)->damage == 1);
		CHECK(find_permanent(m, wb_id)->replacements.empty());

		// Self-only prevent_next_damage (3) is reflected in preview_combat_outcomes.
		MatchState spm;
		spm.phase = Phase::main_1;
		spm.active_player = 1;
		spm.priority_player = 1;
		add_perm(spm, 1, "forest");
		add_perm(spm, 1, "forest");
		spm.players[1].hand = {"warded_bear"};
		REQUIRE(cast_spell(spm, catalog, 1, 0));
		pass_both(spm, catalog);
		int wb_blk = 0;
		for (const Permanent& p : spm.battlefield)
		{
			if (p.card_id == "warded_bear")
			{
				wb_blk = p.instance_id;
			}
		}
		REQUIRE(wb_blk > 0);
		spm.phase = Phase::combat_attackers;
		spm.active_player = 0;
		spm.priority_player = 0;
		const int satk = add_perm(spm, 0, "bear");
		const auto self_preview = preview_combat_outcomes(
			spm, catalog, std::vector<int>{satk}, std::vector<BlockAssignment>{{wb_blk, satk}});
		REQUIRE(self_preview.size() == 1);
		CHECK(self_preview[0].attacker_dies);
		CHECK(self_preview[0].dead_blocker_ids.empty());
		// Execute actual combat and verify parity with preview_combat_outcomes.
		REQUIRE(declare_attackers(spm, catalog, 0, std::vector<int>{satk}));
		pass_both(spm, catalog);
		REQUIRE(declare_blockers(spm, catalog, 1, std::vector<BlockAssignment>{{wb_blk, satk}}));
		pass_both(spm, catalog);
		CHECK((find_permanent(spm, satk) == nullptr) == self_preview[0].attacker_dies);
		CHECK((find_permanent(spm, wb_blk) == nullptr) ==
			  !self_preview[0].dead_blocker_ids.empty());
		REQUIRE(find_permanent(spm, wb_blk) != nullptr);
		CHECK(find_permanent(spm, wb_blk)->damage == 0);
		std::string spm_err;
		CHECK_MESSAGE(check_match_invariants(spm, catalog, &spm_err), spm_err);

		// Non-self prevent_next_damage (2) prevents combat damage during resolution.
		MatchState cm;
		cm.phase = Phase::main_1;
		cm.active_player = 1;
		cm.priority_player = 1;
		const int atk = add_perm(cm, 0, "bear");
		const int blk = add_perm(cm, 1, "bear");
		cm.players[1].hand = {"aura_prev"};
		add_perm(cm, 1, "plains");
		add_perm(cm, 1, "plains");
		REQUIRE(cast_spell(cm, catalog, 1, 0));
		pass_both(cm, catalog);
		cm.phase = Phase::combat_attackers;
		cm.active_player = 0;
		cm.priority_player = 0;

		const std::vector<int> attackers{atk};
		const std::vector<BlockAssignment> blocks{BlockAssignment{blk, atk}};
		REQUIRE(declare_attackers(cm, catalog, 0, attackers));
		pass_both(cm, catalog);
		REQUIRE(declare_blockers(cm, catalog, 1, blocks));
		pass_both(cm, catalog);

		CHECK(find_permanent(cm, atk) == nullptr);
		REQUIRE(find_permanent(cm, blk) != nullptr);
		CHECK(find_permanent(cm, blk)->damage == 0);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(cm, catalog, &err), err);
	}

	SUBCASE("double_tokens multiplies, scopes, stacks, and respects max_tokens_per_effect")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef make_two = make_spell("make_two", "Twin Call", "1W", CardType::sorcery,
									  EffectKind::create_tokens, 2);
		if (make_two.effects.empty())
			make_two.effects.emplace_back();
		make_two.effects[0].token_card_id = "tok_soldier";
		catalog.add(make_two);

		CardDef make_twelve = make_spell("make_twelve", "Legion Call", "1W", CardType::sorcery,
										 EffectKind::create_tokens, 12);
		if (make_twelve.effects.empty())
			make_twelve.effects.emplace_back();
		make_twelve.effects[0].token_card_id = "tok_soldier";
		catalog.add(make_twelve);

		CardDef doubler =
			make_spell("doubler", "Token Loom", "1W", CardType::enchantment, EffectKind::none);
		doubler.replacements.push_back(
			ReplacementDef{ReplacementKind::double_tokens, 2, true, false});
		catalog.add(doubler);

		auto count_tokens = [](const MatchState& s, int controller)
		{
			int n = 0;
			for (const Permanent& p : s.battlefield)
			{
				if (p.controller == controller && p.is_token && p.card_id == "tok_soldier")
				{
					++n;
				}
			}
			return n;
		};

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "doubler");
		m.players[0].hand = {"make_two"};
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		CHECK(count_tokens(m, 0) == 4);

		// Opponent does not get doubled tokens when controller_only = true.
		m.active_player = 1;
		m.priority_player = 1;
		add_perm(m, 1, "plains");
		add_perm(m, 1, "plains");
		m.players[1].hand = {"make_two"};
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		CHECK(count_tokens(m, 1) == 2);

		// Two doublers stack (2 * 2 * 2 = 8).
		MatchState m2;
		m2.phase = Phase::main_1;
		m2.active_player = 0;
		m2.priority_player = 0;
		add_perm(m2, 0, "plains");
		add_perm(m2, 0, "plains");
		add_perm(m2, 0, "doubler");
		add_perm(m2, 0, "doubler");
		m2.players[0].hand = {"make_two"};
		REQUIRE(cast_spell(m2, catalog, 0, 0));
		pass_both(m2, catalog);
		CHECK(count_tokens(m2, 0) == 8);

		// 12 * 2 capped at max_tokens_per_effect (20).
		MatchState m3;
		m3.phase = Phase::main_1;
		m3.active_player = 0;
		m3.priority_player = 0;
		add_perm(m3, 0, "plains");
		add_perm(m3, 0, "plains");
		add_perm(m3, 0, "doubler");
		m3.players[0].hand = {"make_twelve"};
		REQUIRE(cast_spell(m3, catalog, 0, 0));
		pass_both(m3, catalog);
		CHECK(count_tokens(m3, 0) == max_tokens_per_effect);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m3, catalog, &err), err);
	}

	SUBCASE("prevent_combat_damage stops combat damage only and resets next turn")
	{
		CardCatalog catalog = make_test_catalog();
		catalog.add(
			make_spell("fog", "Fog", "G", CardType::instant, EffectKind::prevent_combat_damage));

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "giant");  // 3/4 (blocked)
		const int unblk = add_perm(m, 0, "bear"); // 2/2 (unblocked)
		const int blk = add_perm(m, 1, "bear");	  // 2/2
		add_perm(m, 1, "forest");
		add_perm(m, 0, "mountain");
		m.players[1].hand = {"fog"};
		m.players[0].hand = {"bolt"};
		m.players[0].library = {"plains", "plains"};
		m.players[1].library = {"plains", "plains"};

		const std::vector<int> attackers{atk, unblk};
		REQUIRE(declare_attackers(m, catalog, 0, attackers));
		pass_both(m, catalog);
		const std::vector<BlockAssignment> blocks{BlockAssignment{blk, atk}};
		REQUIRE(declare_blockers(m, catalog, 1, blocks));
		// Seat 0 passes, Seat 1 casts Fog.
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0));
		pass_both(m, catalog);
		REQUIRE(m.combat.prevent_combat_damage);
		while (m.phase != Phase::main_2)
		{
			pass_both(m, catalog);
		}

		CHECK(m.phase == Phase::main_2);
		CHECK(m.combat.prevent_combat_damage); // persists past clear_combat()
		CHECK(find_permanent(m, atk) != nullptr);
		CHECK(find_permanent(m, unblk) != nullptr);
		CHECK(find_permanent(m, blk) != nullptr);
		CHECK(find_permanent(m, atk)->damage == 0);
		CHECK(find_permanent(m, blk)->damage == 0);
		CHECK(m.players[1].life == 20); // verifies unblocked bear combat damage was prevented
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		// Non-combat Bolt still deals damage.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::player, 1}));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 18);

		// Advancing to next turn resets prevent_combat_damage.
		while (m.turn_number == 1)
		{
			pass_both(m, catalog);
		}
		CHECK_FALSE(m.combat.prevent_combat_damage);
	}

	SUBCASE("shield_counters absorb lethal damage, destroy, deathtouch, and grouped combat damage")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef shield_spell = make_spell("shield_spell", "Aegis Veil", "W", CardType::instant,
										  EffectKind::add_shield_counters, 1);
		if (shield_spell.effects.empty())
			shield_spell.effects.emplace_back();
		shield_spell.effects[0].target = EffectTarget::friendly_creature;
		catalog.add(shield_spell);

		CardDef ping =
			make_spell("ping", "Spark", "R", CardType::instant, EffectKind::deal_damage, 1);
		catalog.add(ping);

		CardDef self_shield = make_creature("self_shield", "Guard Bot", "1W", 2, 2);
		ActivatedAbilityDef ab;
		ab.label = "Shield Up";
		ab.mana_cost = parse_mana_cost("W");
		ab.effects = {SpellEffect{EffectKind::add_shield_counters, 1, 0, 0, EffectTarget::self}};
		self_shield.activated_abilities.push_back(ab);
		catalog.add(self_shield);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		add_perm(m, 0, "swamp");
		const int bot_id = add_perm(m, 0, "self_shield");
		m.players[0].hand = {"shield_spell", "ping", "bolt", "destroy"};

		// Grant 1 shield via spell and 1 via EffectTarget::self ability.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bot_id}));
		pass_both(m, catalog);
		REQUIRE(activate_ability(m, catalog, 0, bot_id, 0));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bot_id)->shield_counters == 2);

		// Non-lethal 1 damage does NOT consume a shield counter.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bot_id}));
		pass_both(m, catalog);
		CHECK(find_permanent(m, bot_id)->damage == 1);
		CHECK(find_permanent(m, bot_id)->shield_counters == 2);

		// Lethal 2 damage (1+2 >= 2) consumes 1 shield counter and marks 0 extra damage.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bot_id}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, bot_id) != nullptr);
		CHECK(find_permanent(m, bot_id)->damage == 1);
		CHECK(find_permanent(m, bot_id)->shield_counters == 1);

		// Destroy consumes the remaining shield counter without destroying the creature.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, bot_id}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, bot_id) != nullptr);
		CHECK(find_permanent(m, bot_id)->shield_counters == 0);

		// Deathtouch combat damage consumes 1 shield counter.
		MatchState dt;
		dt.phase = Phase::combat_attackers;
		dt.active_player = 0;
		dt.priority_player = 0;
		const int giant = add_perm(dt, 0, "giant"); // 3/4
		find_permanent(dt, giant)->shield_counters = 1;
		const int viper = add_perm(dt, 1, "viper"); // 1/1 deathtouch
		REQUIRE(declare_attackers(dt, catalog, 0, std::vector<int>{giant}));
		pass_both(dt, catalog);
		REQUIRE(declare_blockers(dt, catalog, 1, std::vector<BlockAssignment>{{viper, giant}}));
		pass_both(dt, catalog);
		REQUIRE(find_permanent(dt, giant) != nullptr);
		CHECK(find_permanent(dt, giant)->shield_counters == 0);
		CHECK(find_permanent(dt, giant)->damage == 0);
		CHECK(find_permanent(dt, viper) == nullptr);

		// Simultaneous combat damage from two 2/2 blockers consumes only 1 shield counter on a 4/4.
		CardDef brute = make_creature("brute4", "Brute", "4", 4, 4);
		catalog.add(brute);
		MatchState sim;
		sim.phase = Phase::combat_attackers;
		sim.active_player = 0;
		sim.priority_player = 0;
		const int br = add_perm(sim, 0, "brute4");
		find_permanent(sim, br)->shield_counters = 2;
		const int b1 = add_perm(sim, 1, "bear");
		const int b2 = add_perm(sim, 1, "bear");
		REQUIRE(declare_attackers(sim, catalog, 0, std::vector<int>{br}));
		pass_both(sim, catalog);
		REQUIRE(
			declare_blockers(sim, catalog, 1, std::vector<BlockAssignment>{{b1, br}, {b2, br}}));
		REQUIRE(order_blockers(sim, catalog, 0, br, std::vector<int>{b1, b2}));
		pass_both(sim, catalog);
		REQUIRE(find_permanent(sim, br) != nullptr);
		CHECK(find_permanent(sim, br)->shield_counters == 1);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(sim, catalog, &err), err);
	}

	SUBCASE("ManaColorFlags protection blocks targeting, blocking, equip, aura SBA, and damage")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef prot_rw = make_creature("prot_rw", "Prism Knight", "2", 2, 2);
		prot_rw.protection_colors.add(ManaColor::red);
		prot_rw.protection_colors.add(ManaColor::white);
		catalog.add(prot_rw);

		CardDef red_blade =
			make_spell("red_blade", "Ember Blade", "1R", CardType::artifact, EffectKind::none);
		red_blade.is_equipment = true;
		red_blade.equip_cost = parse_mana_cost("1");
		red_blade.grants_power = 2;
		catalog.add(red_blade);

		CardDef white_blade =
			make_spell("white_blade", "Dawn Blade", "1W", CardType::artifact, EffectKind::none);
		white_blade.is_equipment = true;
		white_blade.equip_cost = parse_mana_cost("1");
		white_blade.grants_power = 1;
		catalog.add(white_blade);

		CardDef white_aura =
			make_spell("white_aura", "Light Halo", "W", CardType::enchantment, EffectKind::none);
		white_aura.is_aura = true;
		white_aura.grants_toughness = 1;
		catalog.add(white_aura);

		CardDef white_lord = make_creature("white_lord", "Dawn Warder", "1W", 1, 1);
		StaticBuffDef prot_buff;
		prot_buff.scope = StaticBuffScope::friendly_creatures;
		prot_buff.protection_colors.add(ManaColor::white);
		white_lord.static_buffs.push_back(prot_buff);
		catalog.add(white_lord);

		CardDef red_sweep = make_spell("red_sweep", "Pyro Wave", "1R", CardType::sorcery,
									   EffectKind::deal_damage_all, 3);
		catalog.add(red_sweep);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "mountain");
		add_perm(m, 0, "island");
		add_perm(m, 0, "plains");
		const int pk = add_perm(m, 0, "prot_rw");
		const int rb = add_perm(m, 0, "red_blade");
		const int b0 = add_perm(m, 0, "bear");
		const int runner1 = add_perm(m, 1, "runner"); // red
		const int bear1 = add_perm(m, 1, "bear");	  // green

		// Targeting: red Bolt blocked, blue Freeze allowed.
		CHECK_FALSE(is_valid_target(m, catalog, 0, *catalog.find("bolt"),
									Target{TargetKind::permanent, pk}));
		CHECK(is_valid_target(m, catalog, 0, *catalog.find("freeze"),
							  Target{TargetKind::permanent, pk}));

		// Equipping: red equipment blocked on prot_rw, allowed on bear.
		CHECK_FALSE(can_activate_equip(m, catalog, 0, rb, pk));
		CHECK(can_activate_equip(m, catalog, 0, rb, b0));

		// Blocking: declare pk as attacker, then red runner blocked, green bear allowed.
		m.phase = Phase::combat_attackers;
		REQUIRE(declare_attackers(m, catalog, 0, std::vector<int>{pk}));
		CHECK_FALSE(can_block(m, *find_permanent(m, runner1), *find_permanent(m, pk), catalog));
		CHECK(can_block(m, *find_permanent(m, bear1), *find_permanent(m, pk), catalog));
		m.combat.attackers.clear();
		m.combat.attackers_declared = false;
		m.phase = Phase::main_1;

		// Non-targeted red damage prevented on prot_rw, kills green bear.
		m.players[0].hand = {"red_sweep"};
		REQUIRE(cast_spell(m, catalog, 0, 0));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, pk) != nullptr);
		CHECK(find_permanent(m, pk)->damage == 0);
		CHECK(find_permanent(m, b0) == nullptr);

		// Combat damage from red attacker/blocker prevented.
		MatchState cm;
		cm.phase = Phase::combat_attackers;
		cm.active_player = 0;
		cm.priority_player = 0;
		const int red_atk = add_perm(cm, 0, "runner");
		const int pk_blk = add_perm(cm, 1, "prot_rw");
		REQUIRE(declare_attackers(cm, catalog, 0, std::vector<int>{red_atk}));
		pass_both(cm, catalog);
		REQUIRE(declare_blockers(cm, catalog, 1, std::vector<BlockAssignment>{{pk_blk, red_atk}}));
		pass_both(cm, catalog);
		REQUIRE(find_permanent(cm, pk_blk) != nullptr);
		CHECK(find_permanent(cm, pk_blk)->damage == 0);
		CHECK(find_permanent(cm, red_atk) == nullptr);

		// SBA detaches white equipment and drops white aura when host gains protection from white.
		MatchState sba;
		sba.phase = Phase::main_1;
		sba.active_player = 0;
		sba.priority_player = 0;
		const int host = add_perm(sba, 0, "bear");
		const int wb = add_perm(sba, 0, "white_blade");
		const int wa = add_perm(sba, 0, "white_aura");
		find_permanent(sba, wb)->attached_to = host;
		find_permanent(sba, wa)->attached_to = host;
		add_perm(sba, 0, "white_lord");
		check_state_based_actions(sba, catalog);
		REQUIRE(find_permanent(sba, wb) != nullptr);
		CHECK(find_permanent(sba, wb)->attached_to == 0);
		CHECK(find_permanent(sba, wa) == nullptr);
		CHECK(std::find(sba.players[0].graveyard.begin(), sba.players[0].graveyard.end(),
						"white_aura") != sba.players[0].graveyard.end());
		std::string err;
		CHECK_MESSAGE(check_match_invariants(sba, catalog, &err), err);
	}

	SUBCASE("when_cast_self, when_cast_creature, and when_leaves_battlefield")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef counter_spell =
			make_spell("cspell", "Negate", "1U", CardType::instant, EffectKind::counter_spell);
		catalog.add(counter_spell);

		CardDef cast_self = make_creature("cast_self", "Omen Drake", "1U", 2, 2);
		cast_self.triggers.push_back(TriggerDef{
			TriggerEvent::when_cast_self,
			{SpellEffect{EffectKind::gain_life, 3, 0, 0, EffectTarget::default_target}}});
		catalog.add(cast_self);

		CardDef cast_watcher = make_creature("cast_watch", "Hearth Caller", "1G", 1, 2);
		cast_watcher.triggers.push_back(TriggerDef{
			TriggerEvent::when_cast_creature,
			{SpellEffect{EffectKind::draw_cards, 1, 0, 0, EffectTarget::default_target}}});
		catalog.add(cast_watcher);

		CardDef leaves_dude = make_creature("leaves_dude", "Echo Spirit", "1W", 1, 1);
		leaves_dude.triggers.push_back(TriggerDef{
			TriggerEvent::when_leaves_battlefield,
			{SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}});
		catalog.add(leaves_dude);

		catalog.add(
			make_spell("exile_sp", "Banish", "W", CardType::sorcery, EffectKind::exile_creature));
		catalog.add(make_spell("bounce_sp", "Unsummon", "U", CardType::instant,
							   EffectKind::bounce_creature));
		catalog.add(make_spell("edict_sp", "Edict", "B", CardType::sorcery,
							   EffectKind::opponent_sacrifices, 1));

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "island");
		add_perm(m, 0, "island");
		add_perm(m, 0, "mountain");
		add_perm(m, 1, "island");
		add_perm(m, 1, "island");
		add_perm(m, 0, "cast_watch");
		m.players[0].hand = {"bolt", "cast_self"};
		m.players[0].library = {"plains", "plains"};
		m.players[1].hand = {"cspell"};

		// Noncreature Bolt does NOT trigger when_cast_creature.
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::player, 1}));
		CHECK(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(m.players[0].library.size() == 2);

		// Casting cast_self queues BOTH when_cast_self and when_cast_creature above the spell.
		REQUIRE(cast_spell(m, catalog, 0, 0));
		REQUIRE(m.stack.size() == 3);
		const int spell_stack_id = m.stack[0].stack_id;
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		// Opponent counters the creature spell; cast triggers STILL resolve!
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{TargetKind::stack_item, spell_stack_id}));
		pass_both(m, catalog); // counterspell resolves
		pass_both(m, catalog); // top cast trigger resolves
		pass_both(m, catalog); // bottom cast trigger resolves
		CHECK(m.stack.empty());
		CHECK(m.players[0].life == 23);
		CHECK(m.players[0].library.size() == 1);

		// when_leaves_battlefield fires on destroy, exile, bounce, and sacrifice.
		MatchState lv;
		lv.phase = Phase::main_1;
		lv.active_player = 0;
		lv.priority_player = 0;
		for (int i = 0; i < 6; ++i)
			add_perm(lv, 0, "swamp");
		for (int i = 0; i < 2; ++i)
			add_perm(lv, 0, "plains");
		for (int i = 0; i < 2; ++i)
			add_perm(lv, 0, "island");
		const int d1 = add_perm(lv, 0, "leaves_dude");
		lv.players[0].hand = {"destroy", "exile_sp", "bounce_sp"};
		REQUIRE(cast_spell(lv, catalog, 0, 0, Target{TargetKind::permanent, d1}));
		pass_both(lv, catalog);
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 22);

		const int d2 = add_perm(lv, 0, "leaves_dude");
		REQUIRE(cast_spell(lv, catalog, 0, 0, Target{TargetKind::permanent, d2}));
		pass_both(lv, catalog);
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 24);

		const int d3 = add_perm(lv, 0, "leaves_dude");
		REQUIRE(cast_spell(lv, catalog, 0, 0, Target{TargetKind::permanent, d3}));
		pass_both(lv, catalog);
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 26);

		// Sacrifice via opponent's Edict (2 creatures so PendingSacrifice prompts choice).
		lv.active_player = 1;
		lv.priority_player = 1;
		add_perm(lv, 1, "swamp");
		lv.players[1].hand = {"edict_sp"};
		const int d4 = add_perm(lv, 0, "leaves_dude");
		(void)add_perm(lv, 0, "bear");
		REQUIRE(cast_spell(lv, catalog, 1, 0));
		pass_both(lv, catalog);
		REQUIRE(resolve_forced_sacrifice(lv, catalog, 0, d4));
		pass_both(lv, catalog);
		CHECK(lv.players[0].life == 28);
		err.clear();
		CHECK_MESSAGE(check_match_invariants(lv, catalog, &err), err);
	}

	SUBCASE("prowess queues through enqueue_triggers, honors trigger cap, and respects APNAP")
	{
		CardCatalog catalog = make_test_catalog();
		CardDef prowess_dude = make_creature("prow_dude", "Monk", "1R", 2, 2, {Keyword::prowess});
		catalog.add(prowess_dude);

		CardDef nc_watch = make_creature("nc_watch", "Spell Watcher", "1U", 1, 2);
		nc_watch.triggers.push_back(TriggerDef{
			TriggerEvent::when_cast_noncreature,
			{SpellEffect{EffectKind::gain_life, 1, 0, 0, EffectTarget::default_target}}});
		catalog.add(nc_watch);

		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		add_perm(m, 0, "plains");
		const int pd = add_perm(m, 0, "prow_dude");
		add_perm(m, 0, "nc_watch");
		m.players[0].hand = {"heal", "heal"};

		// Casting noncreature queues prowess + when_cast_noncreature on stack (not immediate buff).
		REQUIRE(cast_spell(m, catalog, 0, 0));
		REQUIRE(m.stack.size() == 3);
		CHECK(m.triggers_queued_this_turn == 2);
		CHECK(effective_power(m, *find_permanent(m, pd), catalog) == 2);
		bool saw_prowess_item = false;
		for (const StackItem& si : m.stack)
		{
			if (si.kind == StackItemKind::triggered_ability && si.source_permanent_id == pd)
			{
				saw_prowess_item = true;
			}
		}
		CHECK(saw_prowess_item);
		std::string err;
		CHECK_MESSAGE(check_match_invariants(m, catalog, &err), err);

		pass_both(m, catalog);
		pass_both(m, catalog);
		pass_both(m, catalog);
		CHECK(effective_power(m, *find_permanent(m, pd), catalog) == 3);
		CHECK(effective_toughness(m, *find_permanent(m, pd), catalog) == 3);

		// At max_triggers_per_turn, prowess no longer queues.
		m.triggers_queued_this_turn = max_triggers_per_turn;
		REQUIRE(cast_spell(m, catalog, 0, 0));
		CHECK(m.stack.size() == 1);
		pass_both(m, catalog);
		CHECK(effective_power(m, *find_permanent(m, pd), catalog) == 3);

		// APNAP order check: active player's trigger resolves second (pushed first), non-active
		// first.
		MatchState ap;
		ap.phase = Phase::main_1;
		ap.active_player = 0;
		ap.priority_player = 0;
		ap.config.overrides.sides[0].emblems.push_back(EmblemDef{
			"emb_0",
			"Active Emblem",
			{},
			{TriggerDef{
				TriggerEvent::when_any_creature_dies,
				{SpellEffect{EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target}}}}});
		ap.config.overrides.sides[1].emblems.push_back(EmblemDef{
			"emb_1",
			"NonActive Emblem",
			{},
			{TriggerDef{
				TriggerEvent::when_any_creature_dies,
				{SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}}}});
		add_perm(ap, 0, "swamp");
		add_perm(ap, 0, "swamp");
		add_perm(ap, 0, "swamp");
		const int victim = add_perm(ap, 1, "bear");
		ap.players[0].hand = {"destroy"};
		REQUIRE(cast_spell(ap, catalog, 0, 0, Target{TargetKind::permanent, victim}));
		pass_both(ap, catalog);
		REQUIRE(ap.stack.size() == 2);
		CHECK(ap.stack[0].controller == 0); // active player on bottom
		CHECK(ap.stack[1].controller == 1); // non-active player on top (resolves first)
		err.clear();
		CHECK_MESSAGE(check_match_invariants(ap, catalog, &err), err);
		pass_both(ap, catalog); // player 1 gains 2 -> 22
		CHECK(ap.players[1].life == 22);
		pass_both(ap, catalog); // player 0 drains 1 -> p1 21, p0 21
		CHECK(ap.players[1].life == 21);
		CHECK(ap.players[0].life == 21);

		// Symmetric APNAP check with active_player == 1: player 1 on bottom, player 0 on top
		// (resolves first).
		MatchState ap2;
		ap2.phase = Phase::main_1;
		ap2.active_player = 1;
		ap2.priority_player = 1;
		ap2.config.overrides.sides[0].emblems.push_back(EmblemDef{
			"emb_0",
			"NonActive Emblem",
			{},
			{TriggerDef{
				TriggerEvent::when_any_creature_dies,
				{SpellEffect{EffectKind::drain_life, 1, 0, 0, EffectTarget::default_target}}}}});
		ap2.config.overrides.sides[1].emblems.push_back(EmblemDef{
			"emb_1",
			"Active Emblem",
			{},
			{TriggerDef{
				TriggerEvent::when_any_creature_dies,
				{SpellEffect{EffectKind::gain_life, 2, 0, 0, EffectTarget::default_target}}}}});
		add_perm(ap2, 1, "swamp");
		add_perm(ap2, 1, "swamp");
		add_perm(ap2, 1, "swamp");
		const int victim2 = add_perm(ap2, 0, "bear");
		ap2.players[1].hand = {"destroy"};
		REQUIRE(cast_spell(ap2, catalog, 1, 0, Target{TargetKind::permanent, victim2}));
		pass_both(ap2, catalog);
		REQUIRE(ap2.stack.size() == 2);
		CHECK(ap2.stack[0].controller == 1); // active player on bottom
		CHECK(ap2.stack[1].controller == 0); // non-active player on top (resolves first)
		pass_both(ap2, catalog);			 // player 0 drains 1 -> p0 21, p1 19
		CHECK(ap2.players[0].life == 21);
		CHECK(ap2.players[1].life == 19);
		pass_both(ap2, catalog); // player 1 gains 2 -> p1 21
		CHECK(ap2.players[1].life == 21);
	}
}

TEST_CASE("d4a: LKI preserves granted lifelink and deathtouch after source leaves battlefield "
		  "(F0046 F0126)")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("f0046_wall", "Tall Wall", "2", 0, 5));
	catalog.add(
		make_spell("f0046_kill", "Doom", "B", CardType::instant, EffectKind::destroy_creature));
	catalog.add(make_spell("f0046_bounce", "Snap Back", "U", CardType::instant,
						   EffectKind::bounce_creature));

	CardDef aura;
	aura.id = "f0046_aura";
	aura.name = "Venom Blessing";
	aura.cost = parse_mana_cost("W");
	aura.type = CardType::enchantment;
	aura.is_aura = true;
	aura.grants_keywords.add(Keyword::lifelink);
	aura.grants_keywords.add(Keyword::deathtouch);
	catalog.add(aura);

	CardDef dies_ping = make_creature("f0046_dies", "Pyre Acolyte", "R", 1, 1);
	dies_ping.triggers.push_back(
		TriggerDef{TriggerEvent::when_dies,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	catalog.add(dies_ping);

	CardDef leaves_ping = make_creature("f0046_leaves", "Ember Warden", "R", 1, 1);
	leaves_ping.triggers.push_back(
		TriggerDef{TriggerEvent::when_leaves_battlefield,
				   {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}}});
	catalog.add(leaves_ping);

	CardDef sac_ping = make_creature("f0046_sac", "Cinder Zealot", "R", 1, 1);
	ActivatedAbilityDef sac_ab;
	sac_ab.label = "Sac ping";
	sac_ab.sacrifice_self = true;
	sac_ab.effects = {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}};
	sac_ping.activated_abilities.push_back(sac_ab);
	catalog.add(sac_ping);

	CardDef tap_ping = make_creature("f0046_tap", "Spark Mage", "R", 1, 1);
	ActivatedAbilityDef tap_ab;
	tap_ab.label = "Tap ping";
	tap_ab.tap = true;
	tap_ab.effects = {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::any}};
	tap_ping.activated_abilities.push_back(tap_ab);
	catalog.add(tap_ping);

	SUBCASE("when_dies inherits aura-granted lifelink and deathtouch")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int src_id = add_perm(m, 0, "f0046_dies");
		const int aura_id = add_perm(m, 0, "f0046_aura");
		find_permanent(m, aura_id)->attached_to = src_id;
		const int wall_id = add_perm(m, 1, "f0046_wall");
		add_perm(m, 0, "swamp");
		m.players[0].hand = {"f0046_kill"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, src_id}));
		pass_both(m, catalog);
		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::permanent, wall_id}));
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}

	SUBCASE("when_leaves_battlefield inherits keyword_counters")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int src_id = add_perm(m, 0, "f0046_leaves");
		find_permanent(m, src_id)->keyword_counters.add(Keyword::lifelink);
		find_permanent(m, src_id)->keyword_counters.add(Keyword::deathtouch);
		const int wall_id = add_perm(m, 1, "f0046_wall");
		add_perm(m, 0, "island");
		m.players[0].hand = {"f0046_bounce"};

		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, src_id}));
		pass_both(m, catalog);
		REQUIRE(needs_trigger_target(m));
		REQUIRE(choose_trigger_target(m, catalog, 0, Target{TargetKind::permanent, wall_id}));
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}

	SUBCASE("sacrifice_self ability inherits EmblemDef static_buff keywords")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		EmblemDef emb;
		emb.id = "f0046_emblem";
		emb.label = "Venom Crest";
		StaticBuffDef buff;
		buff.scope = StaticBuffScope::friendly_creatures;
		buff.keywords.add(Keyword::lifelink);
		buff.keywords.add(Keyword::deathtouch);
		emb.static_buffs.push_back(buff);
		m.config.overrides.sides[0].emblems.push_back(emb);

		const int src_id = add_perm(m, 0, "f0046_sac");
		const int wall_id = add_perm(m, 1, "f0046_wall");

		REQUIRE(activate_ability(m, catalog, 0, src_id, 0, Target{TargetKind::permanent, wall_id}));
		CHECK(find_permanent(m, src_id) == nullptr);
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}

	SUBCASE("activated ability killed in response keeps temp_keywords")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int src_id = add_perm(m, 0, "f0046_tap");
		find_permanent(m, src_id)->temp_keywords.add(Keyword::lifelink);
		find_permanent(m, src_id)->temp_keywords.add(Keyword::deathtouch);
		const int wall_id = add_perm(m, 1, "f0046_wall");
		add_perm(m, 1, "swamp");
		m.players[1].hand = {"f0046_kill"};

		REQUIRE(activate_ability(m, catalog, 0, src_id, 0, Target{TargetKind::permanent, wall_id}));
		REQUIRE(pass_priority(m, catalog, 0));
		REQUIRE(cast_spell(m, catalog, 1, 0, Target{TargetKind::permanent, src_id}));
		pass_both(m, catalog);
		CHECK(find_permanent(m, src_id) == nullptr);
		pass_both(m, catalog);

		CHECK(m.players[0].life == 11);
		CHECK(find_permanent(m, wall_id) == nullptr);
	}
}

TEST_CASE("d4a: indestructible creature does not consume shield counter on lethal or deathtouch "
		  "damage (F0111)")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("f0111_ind", "Iron Saint", "2W", 2, 2, {Keyword::indestructible}));
	catalog.add(make_creature("f0111_mortal", "Shield Guard", "1W", 2, 2));
	catalog.add(make_creature("f0111_ll", "Sun Knight", "2W", 3, 3, {Keyword::lifelink}));
	catalog.add(make_creature("f0111_dtll", "Bane Fang", "1B", 1, 1,
							  {Keyword::deathtouch, Keyword::lifelink}));

	CardDef ping_src =
		make_creature("f0111_pinger", "Soul Lancer", "1R", 1, 1, {Keyword::lifelink});
	ActivatedAbilityDef ping3;
	ping3.label = "Ping 3";
	ping3.effects = {SpellEffect{EffectKind::deal_damage, 3, 0, 0, EffectTarget::creature}};
	ping_src.activated_abilities.push_back(ping3);
	catalog.add(ping_src);

	CardDef dt_ping_src = make_creature("f0111_dtpinger", "Fang Lancer", "1B", 1, 1,
										{Keyword::deathtouch, Keyword::lifelink});
	ActivatedAbilityDef ping1;
	ping1.label = "Ping 1";
	ping1.effects = {SpellEffect{EffectKind::deal_damage, 1, 0, 0, EffectTarget::creature}};
	dt_ping_src.activated_abilities.push_back(ping1);
	catalog.add(dt_ping_src);

	SUBCASE("non-combat lethal and deathtouch damage keep shield and grant lifelink")
	{
		MatchState m;
		m.phase = Phase::main_1;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		const int ind_id = add_perm(m, 1, "f0111_ind");
		find_permanent(m, ind_id)->shield_counters = 1;
		const int pinger_id = add_perm(m, 0, "f0111_pinger");
		const int dt_id = add_perm(m, 0, "f0111_dtpinger");

		REQUIRE(
			activate_ability(m, catalog, 0, pinger_id, 0, Target{TargetKind::permanent, ind_id}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, ind_id) != nullptr);
		CHECK(find_permanent(m, ind_id)->shield_counters == 1);
		CHECK(m.players[0].life == 13);

		REQUIRE(activate_ability(m, catalog, 0, dt_id, 0, Target{TargetKind::permanent, ind_id}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, ind_id) != nullptr);
		CHECK(find_permanent(m, ind_id)->shield_counters == 1);
		CHECK(m.players[0].life == 14);
	}

	SUBCASE("combat damage and preview keep shield and grant lifelink for indestructible")
	{
		for (const char* atk_card : {"f0111_ll", "f0111_dtll"})
		{
			const int expected_gain = (std::string(atk_card) == "f0111_ll") ? 3 : 1;
			MatchState m;
			m.phase = Phase::combat_attackers;
			m.active_player = 0;
			m.priority_player = 0;
			m.players[0].life = 10;
			m.players[1].life = 20;
			const int atk_id = add_perm(m, 0, atk_card);
			const int blk_id = add_perm(m, 1, "f0111_ind");
			find_permanent(m, blk_id)->shield_counters = 1;

			const std::array<int, 1> atks = {atk_id};
			const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk_id, atk_id}};
			const auto previews = preview_combat_outcomes(m, catalog, atks, blks);
			REQUIRE(previews.size() == 1);
			CHECK(previews[0].dead_blocker_ids.empty());
			CHECK(previews[0].attacker_lifelink_gain == expected_gain);

			REQUIRE(declare_attackers(m, catalog, 0, atks));
			pass_both(m, catalog);
			REQUIRE(declare_blockers(m, catalog, 1, blks));
			pass_both(m, catalog);

			REQUIRE(find_permanent(m, blk_id) != nullptr);
			CHECK(find_permanent(m, blk_id)->shield_counters == 1);
			CHECK(m.players[0].life == 10 + expected_gain);
		}
	}

	SUBCASE("control: mortal shielded creature consumes shield and stops lifelink")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 10;
		m.players[1].life = 20;
		const int atk_id = add_perm(m, 0, "f0111_ll");
		const int blk_id = add_perm(m, 1, "f0111_mortal");
		find_permanent(m, blk_id)->shield_counters = 1;

		const std::array<int, 1> atks = {atk_id};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk_id, atk_id}};
		const auto previews = preview_combat_outcomes(m, catalog, atks, blks);
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].dead_blocker_ids.empty());
		CHECK(previews[0].attacker_lifelink_gain == 0);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);

		REQUIRE(find_permanent(m, blk_id) != nullptr);
		CHECK(find_permanent(m, blk_id)->shield_counters == 0);
		CHECK(m.players[0].life == 10);
	}

	SUBCASE(
		"AI blocker scoring credits first-strike lifelink against indestructible shielded attacker")
	{
		CardDef fs_ll = make_creature("f0111_fsll", "Dawn Duelist", "2W", 3, 3,
									  {Keyword::first_strike, Keyword::lifelink});
		catalog.add(fs_ll);

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		m.players[0].life = 20;
		m.players[1].life = 1;
		const int ind_atk = add_perm(m, 0, "f0111_ind");
		find_permanent(m, ind_atk)->shield_counters = 1;
		const int mortal_atk = add_perm(m, 0, "f0111_mortal");
		find_permanent(m, mortal_atk)->shield_counters = 1;
		const int blk_id = add_perm(m, 1, "f0111_fsll");

		const std::array<int, 2> atks = {ind_atk, mortal_atk};
		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(needs_blocker_declaration(m));

		const AiDecision d = choose_ai_action(m, catalog, 1, AiDifficulty::master);
		REQUIRE(d.kind == AiActionKind::declare_blockers);
		REQUIRE(d.blocks.size() == 1);
		CHECK(d.blocks[0].blocker_id == blk_id);
		CHECK(d.blocks[0].attacker_id == ind_atk);
	}
}

TEST_CASE("M12.3a combat damage preview first_strike_player_damage parity and empty live_blockers")
{
	CardCatalog catalog = make_test_catalog();
	catalog.add(make_creature("m12_fs_guy", "First Striker", "1R", 3, 2, {Keyword::first_strike}));
	catalog.add(
		make_creature("m12_ds_guy", "Double Striker", "1RW", 2, 2, {Keyword::double_strike}));
	catalog.add(make_creature("m12_fs_tramp", "Blitz Rhino", "2RG", 5, 4,
							  {Keyword::first_strike, Keyword::trample}));
	catalog.add(make_creature("m12_ds_tramp", "Twin Rhino", "2RG", 3, 3,
							  {Keyword::double_strike, Keyword::trample}));

	SUBCASE("unblocked first strike matches preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "m12_fs_guy");
		const std::array<int, 1> atks = {atk};
		const auto previews = preview_combat_outcomes(m, catalog, atks, {});
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].first_strike_player_damage == 3);
		CHECK(previews[0].unblocked_damage_to_player == 3);
		CHECK(previews[0].total_player_damage == 3);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		if (needs_blocker_declaration(m))
		{
			REQUIRE(declare_blockers(m, catalog, 1, {}));
			pass_both(m, catalog);
		}
		CHECK(m.phase == Phase::combat_first_strike_damage);
		CHECK(20 - m.players[1].life == previews[0].first_strike_player_damage);
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].total_player_damage);
	}

	SUBCASE("unblocked double strike matches first strike and total preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "m12_ds_guy");
		const std::array<int, 1> atks = {atk};
		const auto previews = preview_combat_outcomes(m, catalog, atks, {});
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].has_double_strike);
		CHECK(previews[0].strike_count == 2);
		CHECK(previews[0].first_strike_player_damage == 2);
		CHECK(previews[0].total_player_damage == 4);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		if (needs_blocker_declaration(m))
		{
			REQUIRE(declare_blockers(m, catalog, 1, {}));
			pass_both(m, catalog);
		}
		CHECK(m.phase == Phase::combat_first_strike_damage);
		CHECK(20 - m.players[1].life == previews[0].first_strike_player_damage);
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].total_player_damage);
	}

	SUBCASE("blocked first-strike and double-strike tramplers match preview")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int fs_atk = add_perm(m, 0, "m12_fs_tramp");
		const int bear = add_perm(m, 1, "bear");
		const std::array<int, 1> atks = {fs_atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{bear, fs_atk}};
		const auto previews = preview_combat_outcomes(m, catalog, atks, blks);
		REQUIRE(previews.size() == 1);
		CHECK(previews[0].first_strike_player_damage == 3);
		CHECK(previews[0].trample_damage_to_player == 3);
		CHECK(previews[0].total_player_damage == 3);

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].first_strike_player_damage);
		pass_both(m, catalog);
		CHECK(20 - m.players[1].life == previews[0].total_player_damage);

		MatchState m2;
		m2.phase = Phase::combat_attackers;
		m2.active_player = 0;
		m2.priority_player = 0;
		const int ds_atk = add_perm(m2, 0, "m12_ds_tramp");
		const int bear2 = add_perm(m2, 1, "bear");
		const std::array<int, 1> atks2 = {ds_atk};
		const std::array<BlockAssignment, 1> blks2 = {BlockAssignment{bear2, ds_atk}};
		const auto p2 = preview_combat_outcomes(m2, catalog, atks2, blks2);
		REQUIRE(p2.size() == 1);
		CHECK(p2[0].first_strike_player_damage == 1);
		CHECK(p2[0].trample_damage_to_player == 4);
		CHECK(p2[0].total_player_damage == 4);

		REQUIRE(declare_attackers(m2, catalog, 0, atks2));
		pass_both(m2, catalog);
		REQUIRE(declare_blockers(m2, catalog, 1, blks2));
		pass_both(m2, catalog);
		CHECK(20 - m2.players[1].life == p2[0].first_strike_player_damage);
		pass_both(m2, catalog);
		CHECK(20 - m2.players[1].life == p2[0].total_player_damage);
	}

	SUBCASE("blocked non-trample attacker with empty live_blockers deals 0 face damage")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int giant = add_perm(m, 0, "giant");
		const int runner = add_perm(m, 1, "runner");
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"bolt"};

		const std::array<int, 1> atks = {giant};
		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{runner, giant}};
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, runner}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, runner) == nullptr);
		pass_both(m, catalog);
		CHECK(m.players[1].life == 20);

		// Directly verify empty live_blockers (already marked blocked, zero remaining blocks)
		// deals 0 face damage for non-trample, while trample still hits face for full power.
		MatchState direct;
		direct.phase = Phase::combat_blockers;
		direct.active_player = 0;
		direct.priority_player = 0;
		const int g2 = add_perm(direct, 0, "giant");
		const int r2 = add_perm(direct, 0, "rhino");
		direct.combat.attackers_declared = true;
		direct.combat.blockers_declared = true;
		direct.combat.attackers = {g2, r2};
		direct.combat.blocked_attackers = {g2, r2};
		direct.combat.blocks.clear();
		pass_both(direct, catalog);
		CHECK(direct.players[1].life == 15);
	}
}

TEST_CASE("m13 v5: combat targeting loyalty allies, trample excess, and removed ally")
{
	CardCatalog catalog = make_test_catalog();
	CardDef ally;
	ally.id = "test_ally";
	ally.name = "Shield Ally";
	ally.cost = parse_mana_cost("2W");
	ally.type = CardType::ally;
	ally.starting_loyalty = 3;
	catalog.add(ally);

	CardDef trampler = make_creature("tramp_5", "Trampling Beast", "3G", 5, 5);
	trampler.keywords.add(Keyword::trample);
	catalog.add(trampler);

	CardDef life_atk = make_creature("life_2", "Sun Lancer", "1W", 2, 2);
	life_atk.keywords.add(Keyword::lifelink);
	catalog.add(life_atk);

	SUBCASE(
		"unblocked attacker damages ally loyalty instead of defender life and triggers lifelink")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "life_2");
		const int ally_id = add_perm(m, 1, "test_ally");
		find_permanent(m, ally_id)->loyalty_counters = 3;

		const std::array<int, 1> atks = {atk};
		const std::array<AttackerTarget, 1> tgts = {AttackerTarget{atk, ally_id}};
		const MatchState initial = m;
		REQUIRE(declare_attackers(m, catalog, 0, atks, tgts));
		CHECK(attacker_target_ally(m.combat, atk) == ally_id);

		const auto preview = preview_combat_outcomes(m, catalog, atks, {});
		REQUIRE(preview.size() == 1);
		CHECK(preview[0].total_player_damage == 0);
		CHECK(preview[0].attacker_lifelink_gain == 2);

		pass_both(m, catalog); // combat_attackers -> combat_damage (no legal blocker)
		CHECK(m.players[1].life == 20);
		CHECK(m.players[0].life == 22);
		REQUIRE(find_permanent(m, ally_id) != nullptr);
		CHECK(find_permanent(m, ally_id)->loyalty_counters == 1);

		MatchState replayed;
		const ReplayResult rr = replay_commands(initial, catalog, m.command_log, replayed, true);
		CHECK(rr.ok);
		CHECK(replayed.players[1].life == 20);
		CHECK(find_permanent(replayed, ally_id)->loyalty_counters == 1);
	}

	SUBCASE("trample excess hits targeted ally and kills it via SBA at 0 loyalty")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "tramp_5");
		const int blk = add_perm(m, 1, "bear");
		const int ally_id = add_perm(m, 1, "test_ally");
		find_permanent(m, ally_id)->loyalty_counters = 3;

		const std::array<int, 1> atks = {atk};
		const std::array<AttackerTarget, 1> tgts = {AttackerTarget{atk, ally_id}};
		REQUIRE(declare_attackers(m, catalog, 0, atks, tgts));
		pass_both(m, catalog);
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);
		CHECK(m.players[1].life == 20);
		CHECK(find_permanent(m, blk) == nullptr);
		CHECK(find_permanent(m, ally_id) == nullptr);
		CHECK(std::find(m.players[1].graveyard.begin(), m.players[1].graveyard.end(),
						"test_ally") != m.players[1].graveyard.end());
	}

	SUBCASE("removing targeted ally before combat damage does not redirect to defender")
	{
		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "bear");
		const int ally_id = add_perm(m, 1, "test_ally");
		find_permanent(m, ally_id)->loyalty_counters = 2;
		add_perm(m, 0, "mountain");
		m.players[0].hand = {"bolt"};

		const std::array<int, 1> atks = {atk};
		const std::array<AttackerTarget, 1> tgts = {AttackerTarget{atk, ally_id}};
		REQUIRE(declare_attackers(m, catalog, 0, atks, tgts));
		REQUIRE(cast_spell(m, catalog, 0, 0, Target{TargetKind::permanent, ally_id}));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, ally_id) == nullptr);
		pass_both(m, catalog); // combat_attackers -> combat_damage
		CHECK(m.players[1].life == 20);
	}

	SUBCASE("transformed DFC shield counter absorbs lethal combat damage and prevents lifelink")
	{
		CardDef dfc_lantern;
		dfc_lantern.id = "test_dfc_lantern";
		dfc_lantern.name = "Dormant Lantern";
		dfc_lantern.type = CardType::artifact;
		dfc_lantern.multi_face_kind = MultiFaceKind::transform_dfc;
		CardFaceDef back;
		back.name = "Awakened Lantern";
		back.type = CardType::creature;
		back.power = 2;
		back.toughness = 2;
		dfc_lantern.back_face = back;
		catalog.add(dfc_lantern);

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "life_2");
		const int blk = add_perm(m, 1, "test_dfc_lantern");
		find_permanent(m, blk)->transformed = true;
		find_permanent(m, blk)->shield_counters = 1;

		const std::array<int, 1> atks = {atk};
		const std::array<BlockAssignment, 1> blks = {BlockAssignment{blk, atk}};
		const auto preview = preview_combat_outcomes(m, catalog, atks, blks);
		REQUIRE(preview.size() == 1);
		CHECK(preview[0].attacker_lifelink_gain == 0);
		CHECK(preview[0].dead_blocker_ids.empty());

		REQUIRE(declare_attackers(m, catalog, 0, atks));
		pass_both(m, catalog);
		REQUIRE(declare_blockers(m, catalog, 1, blks));
		pass_both(m, catalog);
		REQUIRE(find_permanent(m, blk) != nullptr);
		CHECK(find_permanent(m, blk)->shield_counters == 0);
		CHECK(m.players[0].life == 20); // zero phantom lifelink!
	}

	SUBCASE("combat preview respects ally damage prevention and removes ally dead in first strike")
	{
		catalog.add(make_creature("fs_ll_33_ally", "Swift Lifelinker", "2W", 3, 3,
								  {Keyword::first_strike, Keyword::lifelink}));
		CardDef prev_ward;
		prev_ward.id = "prev_ward_2";
		prev_ward.name = "Ward Totem";
		prev_ward.type = CardType::enchantment;
		prev_ward.replacements.push_back(
			ReplacementDef{ReplacementKind::prevent_next_damage, 2, true, false});
		catalog.add(prev_ward);

		MatchState m;
		m.phase = Phase::combat_attackers;
		m.active_player = 0;
		m.priority_player = 0;
		const int atk = add_perm(m, 0, "fs_ll_33_ally");
		const int ally_id = add_perm(m, 1, "test_ally");
		find_permanent(m, ally_id)->loyalty_counters = 3;
		Permanent* ward = find_permanent(m, add_perm(m, 1, "prev_ward_2"));
		ward->replacements.push_back(
			ReplacementDef{ReplacementKind::prevent_next_damage, 2, true, false});

		const std::array<int, 1> atks = {atk};
		const std::array<AttackerTarget, 1> tgts = {AttackerTarget{atk, ally_id}};
		REQUIRE(declare_attackers(m, catalog, 0, atks, tgts));

		const auto preview = preview_combat_outcomes(m, catalog, atks, {});
		REQUIRE(preview.size() == 1);
		CHECK(preview[0].attacker_lifelink_gain == 1); // 3 damage - 2 prevented = 1 lifelink

		pass_both(m, catalog); // FS step
		CHECK(m.players[0].life == 21);
		REQUIRE(find_permanent(m, ally_id) != nullptr);
		CHECK(find_permanent(m, ally_id)->loyalty_counters == 2);

		// Two attackers: first-strike removes ally (loyalty 3), regular attacker gets 0 lifelink.
		MatchState m2;
		m2.phase = Phase::combat_attackers;
		m2.active_player = 0;
		m2.priority_player = 0;
		const int atk_fs = add_perm(m2, 0, "fs_ll_33_ally");
		const int atk_reg = add_perm(m2, 0, "life_2");
		const int ally2 = add_perm(m2, 1, "test_ally");
		find_permanent(m2, ally2)->loyalty_counters = 3;
		const std::array<int, 2> atks2 = {atk_fs, atk_reg};
		const std::array<AttackerTarget, 2> tgts2 = {AttackerTarget{atk_fs, ally2},
													 AttackerTarget{atk_reg, ally2}};
		REQUIRE(declare_attackers(m2, catalog, 0, atks2, tgts2));
		const auto prev2 = preview_combat_outcomes(m2, catalog, atks2, {});
		REQUIRE(prev2.size() == 2);
		CHECK(prev2[0].attacker_lifelink_gain == 3);
		CHECK(prev2[1].attacker_lifelink_gain == 0);
		pass_both(m2, catalog); // FS kills ally2
		CHECK(find_permanent(m2, ally2) == nullptr);
		pass_both(m2, catalog); // regular step
		CHECK(m2.players[0].life == 23);
	}
}
