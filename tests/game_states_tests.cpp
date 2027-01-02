#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "game/card_filter_sheet.h"
#include "game/duel_feedback_observer.h"
#include "game/duel_hud.h"
#include "game/duel_modals.h"
#include "game/duel_target_flow.h"
#include "game/duel_view_model.h"
#include "game/game_session.h"
#include "game/pack_loader.h"
#include "game/replay_io.h"
#include "game/spire_io.h"
#include "game/states/card_gallery_state.h"
#include "game/states/club_overworld_state.h"
#include "game/states/deck_builder_state.h"
#include "game/states/duel_state.h"
#include "game/states/pack_select_state.h"
#include "game/states/replay_state.h"
#include "game/states/settings_state.h"
#include "game/states/spire_state.h"
#include "game/states/starter_picker_state.h"
#include "game/states/title_state.h"
#include "rules/catalog.h"
#include "rules/events.h"
#include "rules/match.h"
#include "world/campaign.h"
#include "world/spire.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace manaclub;

namespace
{
std::shared_ptr<game::GameSession> make_headless_session()
{
	auto session = std::make_shared<game::GameSession>();
	session->enable_saves = false;
	session->pack_dir = MANACLUB_DEMO_PACK_DIR;
	session->active_pack_id = "demo";
	session->pack = game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	REQUIRE(!session->pack.starter_deck_ids.empty());
	session->save =
		world::make_new_game_save(session->pack, session->pack.starter_deck_ids.front());
	session->palette = game::build_palette(session->pack.palette);
	session->initialized = true;
	return session;
}

rules::MatchState make_demo_match(const world::PackData& pack, std::uint64_t seed)
{
	const std::string& deck_id = pack.starter_deck_ids.front();
	const world::DeckDef* deck = nullptr;
	for (const world::DeckDef& d : pack.decks)
	{
		if (d.id == deck_id)
		{
			deck = &d;
			break;
		}
	}
	REQUIRE(deck != nullptr);
	std::vector<std::string> cards;
	for (const world::DeckEntry& entry : deck->entries)
	{
		for (int i = 0; i < entry.count; ++i)
		{
			cards.push_back(entry.card_id);
		}
	}
	return rules::create_match(cards, cards, seed);
}
} // namespace

TEST_CASE("TitleState constructs and initializes cleanly with headless GameSession")
{
	auto session = make_headless_session();
	game::TitleState state(session);
	state.init();
	state.on_activated();
	state.on_deactivated();
	CHECK(state.covers_screen());
}

TEST_CASE("StarterPickerState constructs and exposes starter preview flow cleanly")
{
	auto session = make_headless_session();
	game::StarterPickerState state(session, true);
	state.init();
	state.on_activated();
	state.on_deactivated();
	CHECK(state.covers_screen());
	CHECK(!session->pack.starter_deck_ids.empty());
}

TEST_CASE("ClubOverworldState constructs with Modes drawer lifecycle")
{
	auto session = make_headless_session();
	game::ClubOverworldState state(session, false);
	state.on_activated();
	state.on_deactivated();
	CHECK(state.covers_screen());
}

TEST_CASE("DeckBuilderState constructs and CardSearchIndex filters demo pack cards")
{
	auto session = make_headless_session();
	game::DeckBuilderState state(session);
	state.init();
	state.on_activated();
	state.on_deactivated();
	CHECK(state.covers_screen());

	game::CardSearchIndex index;
	index.rebuild(session->pack, 1u);
	REQUIRE(!index.empty());

	game::CardFilterState filter;
	filter.type_mask = static_cast<std::uint8_t>(game::CardTypeFilterBit::creature);
	const auto creatures = index.query(session->pack, filter, &session->save);
	CHECK(!creatures.empty());
	for (const rules::CardDef* card : creatures)
	{
		REQUIRE(card != nullptr);
		CHECK(card->type == rules::CardType::creature);
	}

	game::CardFilterState land_filter;
	land_filter.type_mask = static_cast<std::uint8_t>(game::CardTypeFilterBit::land);
	const auto lands = index.query(session->pack, land_filter, nullptr);
	CHECK(!lands.empty());
	for (const rules::CardDef* card : lands)
	{
		REQUIRE(card != nullptr);
		CHECK(card->type == rules::CardType::land);
	}
}

TEST_CASE("DuelState construction, DuelModalHost ability_picker/show_exile, DuelFeedbackObserver, "
		  "and DuelViewCache")
{
	auto session = make_headless_session();
	REQUIRE(!session->pack.clubs.empty());
	REQUIRE(!session->pack.clubs.front().npcs.empty());

	const auto& club = session->pack.clubs.front();
	const auto& npc = club.npcs.front();

	game::DuelState state(session, club.id, npc, 12345ULL,
						  [](int) { return world::DuelRewardSummary{}; });
	CHECK(state.covers_screen());
	CHECK(state.modals().empty());
	CHECK(state.modals().top_kind() == game::DuelModalKind::none);
	CHECK(!state.is_spectator_mode());
	state.set_safe_area_insets(8.0f, 12.0f);
	state.set_left_handed(true);
	CHECK(state.left_handed());
	const game::DuelLayoutRects layout = state.current_layout();
	CHECK(layout.left_handed);

	// Verify DuelModalHost owns ability_picker and graveyard show_exile cleanly.
	game::DuelModalHost host;
	auto& gy = host.open_graveyard(0, true);
	CHECK(host.top_kind() == game::DuelModalKind::graveyard);
	CHECK(gy.show_exile);
	CHECK(gy.list.owner == 0);

	auto& ap = host.open_ability_picker(42, {0u, 2u});
	CHECK(host.top_kind() == game::DuelModalKind::ability_picker);
	CHECK(host.ability_picker() == &ap);
	CHECK(ap.perm_id == 42);
	CHECK(ap.indices.size() == 2u);
	// Opening ability_picker replaces utility graveyard modal cleanly.
	CHECK(!host.has(game::DuelModalKind::graveyard));

	host.close_kind(game::DuelModalKind::ability_picker);
	CHECK(host.empty());
	CHECK(host.ability_picker() == nullptr);

	// Verify DuelFeedbackObserver consumes typed match_.events (no English string scraping).
	rules::CardCatalog catalog;
	for (const rules::CardDef& card : session->pack.cards)
	{
		catalog.add(card);
	}
	rules::MatchState match = make_demo_match(session->pack, 4242ULL);
	game::DuelFeedbackObserver observer;
	observer.reset(match);

	rules::MatchEvent lifelink_ev;
	lifelink_ev.seq = match.next_event_seq++;
	lifelink_ev.kind = rules::MatchEventKind::life_changed;
	lifelink_ev.life_cause = rules::LifeChangeCause::lifelink;
	lifelink_ev.delta = 3;
	match.events.push_back(lifelink_ev);

	rules::MatchEvent counter_ev;
	counter_ev.seq = match.next_event_seq++;
	counter_ev.kind = rules::MatchEventKind::stack_resolved;
	counter_ev.countered_by_stack_id = 7;
	match.events.push_back(counter_ev);

	rules::MatchEvent bounce_ev;
	bounce_ev.seq = match.next_event_seq++;
	bounce_ev.kind = rules::MatchEventKind::zone_changed;
	bounce_ev.zone_reason = rules::ZoneChangeReason::bounce;
	bounce_ev.from_zone = rules::MatchZone::battlefield;
	bounce_ev.to_zone = rules::MatchZone::hand;
	match.events.push_back(bounce_ev);

	rules::MatchEvent trig_ev;
	trig_ev.seq = match.next_event_seq++;
	trig_ev.kind = rules::MatchEventKind::trigger_queued;
	trig_ev.source_permanent_id = 11;
	trig_ev.turn_number = match.turn_number;
	trig_ev.phase = match.phase;
	match.events.push_back(trig_ev);
	match.action_log.emplace_back("Opaque entry without keyword");

	const game::DuelFeedbackSignals signals = observer.consume(match);
	CHECK(signals.has_lifelink_gain);
	CHECK(signals.has_counter_spell);
	CHECK(signals.has_bounce);
	CHECK(signals.has_trigger_queued);
	CHECK(observer.has_trigger_event_for_log_highlight(match.action_log.size() - 1u));
	CHECK(game::DuelFeedbackObserver::has_trigger_event_for_permanent(match, 11));

	// Second consume with no new events returns clean signals.
	const game::DuelFeedbackSignals idle_signals = observer.consume(match);
	CHECK(!idle_signals.any_signal());

	// Verify compute_duel_view_cache_hash + build_duel_view_cache + compute_duel_mana_sources.
	game::DuelTargetFlow target_flow;
	game::DuelViewBuildInput input;
	input.match = &match;
	input.catalog = &catalog;
	input.pack = &session->pack;
	input.save = &session->save;
	input.palette = &session->palette;
	input.target_flow = &target_flow;
	input.modals = &host;
	input.sync_wrapped_log = false;

	const std::uint64_t hash_a = game::compute_duel_view_cache_hash(input);
	game::DuelViewCache cache;
	game::build_duel_view_cache(input, cache);
	CHECK(cache.valid);
	CHECK(cache.state_hash == hash_a);

	host.open_ability_picker(99, {0u, 1u});
	input.ability_picker_perm_id = 99;
	input.ability_picker_count = 2u;
	const std::uint64_t hash_b = game::compute_duel_view_cache_hash(input);
	CHECK(hash_b != hash_a);

	const game::DuelManaSources sources = game::compute_duel_mana_sources(match, catalog, 0, {});
	CHECK(sources.totals.total >= 0);
	CHECK(sources.totals.untapped <= sources.totals.total);
}

TEST_CASE("SettingsState and CardGalleryState construct cleanly with v5 locale, mood, adaptive "
		  "BGM, and multi-face cards")
{
	auto session = make_headless_session();
	game::SettingsState settings(session);
	settings.init();
	settings.on_activated();
	settings.on_deactivated();
	CHECK(settings.covers_screen());

	// Verify session APIs backing SettingsState toggles work cleanly.
	session->set_adaptive_bgm_enabled(false);
	CHECK_FALSE(session->save.adaptive_bgm_enabled);
	CHECK_FALSE(session->audio.adaptive_enabled());
	session->set_adaptive_bgm_enabled(true);
	CHECK(session->save.adaptive_bgm_enabled);
	CHECK(session->audio.adaptive_enabled());

	session->set_active_mood("astral_spire");
	CHECK(session->save.active_mood_id == "astral_spire");
	CHECK(session->effective_mood_id() == "astral_spire");
	session->set_active_mood("");
	CHECK(session->save.active_mood_id.empty());

	REQUIRE(session->pack.locales.contains("es"));
	session->set_active_locale("es");
	REQUIRE(session->active_locale_table() != nullptr);
	CHECK(session->active_locale_table()->code == "es");
	CHECK(session->theme_ctx().tr("title.settings", "SETTINGS") == "Ajustes");
	session->set_active_locale("");
	CHECK(session->active_locale_table() == nullptr);
	CHECK(session->theme_ctx().tr("title.settings", "SETTINGS") == "SETTINGS");

	// Verify demo pack has multi-face cards whose back faces resolve cleanly.
	int multi_face_count = 0;
	for (const rules::CardDef& card : session->pack.cards)
	{
		if (card.multi_face_kind != rules::MultiFaceKind::none && card.back_face.has_value())
		{
			const rules::CardDef back = rules::make_face_card_def(card, *card.back_face);
			CHECK(!back.name.empty());
			++multi_face_count;
		}
	}
	CHECK(multi_face_count >= 1);

	game::CardGalleryState gallery(session);
	gallery.on_activated();
	gallery.on_deactivated();
	CHECK(gallery.covers_screen());
}

TEST_CASE("GameSession locale, mood, override, and adaptive BGM APIs stay synchronized")
{
	auto session = make_headless_session();

	// Default English fallback keeps exact literal text (golden parity).
	session->set_active_locale("");
	CHECK(session->active_locale_table() == nullptr);
	CHECK(session->theme_ctx().tr("title.settings", "SETTINGS") == "SETTINGS");
	CHECK(session->theme_ctx().tr("title.packs", "PACKS") == "PACKS");
	const std::size_t baseline_glyphs = session->glyph_atlas().glyph_count();

	// Switching to Spanish resolves pack locale table & records code points.
	REQUIRE(session->pack.locales.contains("es"));
	session->set_active_locale("es");
	REQUIRE(session->active_locale_table() != nullptr);
	CHECK(session->active_locale_table()->code == "es");
	CHECK(session->theme_ctx().tr("title.settings", "SETTINGS") == "Ajustes");
	CHECK(session->theme_ctx().tr("title.packs", "PACKS") == "Paquetes");
	CHECK(session->theme_ctx().tr("missing.key", "FALLBACK") == "FALLBACK");
	CHECK(session->glyph_atlas().glyph_count() > baseline_glyphs);

	// Synthetic Japanese locale expands dynamic glyph atlas above baseline with
	// non-ASCII code points while resetting prior Spanish-only glyphs cleanly.
	// (Demo pack ships en + es only; CJK fallback remains supported via pack locales.)
	world::LocaleTable synth_ja;
	synth_ja.code = "ja";
	synth_ja.display_name = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
	synth_ja.ui_strings["title.settings"] = "\xE8\xA8\xAD\xE5\xAE\x9A";
	session->pack.locales["ja"] = synth_ja;
	const std::size_t pre_ja_glyphs = session->glyph_atlas().glyph_count();
	session->set_active_locale("ja");
	REQUIRE(session->active_locale_table() != nullptr);
	CHECK(session->active_locale_table()->code == "ja");
	CHECK(session->glyph_atlas().glyph_count() > baseline_glyphs);
	CHECK(session->glyph_atlas().glyph_count() < pre_ja_glyphs);

	// Unknown locale clears table cleanly without throwing.
	session->set_active_locale("zz_nonexistent");
	CHECK(session->active_locale_table() == nullptr);
	CHECK(session->theme_ctx().tr("title.settings", "SETTINGS") == "SETTINGS");

	// Mood selection and temporary override precedence.
	session->set_active_mood("dusk_warm");
	CHECK(session->save.active_mood_id == "dusk_warm");
	CHECK(session->effective_mood_id() == "dusk_warm");
	CHECK(session->theme_ctx().active_mood_id == "dusk_warm");

	session->set_mood_override("astral_spire");
	CHECK(session->mood_override() == "astral_spire");
	CHECK(session->effective_mood_id() == "astral_spire");
	CHECK(session->theme_ctx().active_mood_id == "astral_spire");
	CHECK(session->save.active_mood_id == "dusk_warm");

	session->clear_mood_override();
	CHECK(session->mood_override().empty());
	CHECK(session->effective_mood_id() == "dusk_warm");

	// Adaptive BGM toggle updates save and AudioManager live.
	CHECK(session->save.adaptive_bgm_enabled);
	session->set_adaptive_bgm_enabled(false);
	CHECK_FALSE(session->save.adaptive_bgm_enabled);
	CHECK_FALSE(session->audio.adaptive_enabled());
	session->set_adaptive_bgm_enabled(true);
	CHECK(session->save.adaptive_bgm_enabled);
	CHECK(session->audio.adaptive_enabled());

	// High contrast overrides mood grading to neutral.
	const game::MoodParams neutral_hc =
		game::resolve_mood_params(&session->pack, "dusk_warm", true);
	CHECK_FALSE(neutral_hc.active());
	const game::MoodParams warm = game::resolve_mood_params(&session->pack, "dusk_warm", false);
	CHECK(warm.active());
	CHECK(warm.id == "dusk_warm");
}

TEST_CASE("ReplayState validates direct envelope and enters browser cleanly on invalid input")
{
	auto session = make_headless_session();
	game::ReplayEnvelope bad;
	bad.meta.pack_id = "wrong_pack_id";
	bad.meta.replay_id = "invalid_test";
	game::ReplayState state(session, bad);
	state.init();
	CHECK(state.is_browser_mode());
	CHECK(state.total_commands() == 0u);
	CHECK(state.checkpoint_count() == 0u);

	const std::string& deck_id = session->pack.starter_deck_ids.front();
	const world::DeckDef* deck = world::find_deck(session->pack, deck_id);
	REQUIRE(deck != nullptr);
	const std::vector<std::string> cards = world::expand_deck(*deck);

	game::ReplayEnvelope good;
	good.meta.replay_id = "valid_test";
	good.meta.pack_id = session->pack.id;
	good.seed = 42u;
	good.with_mulligan = true;
	good.deck_0 = cards;
	good.deck_1 = cards;
	rules::MatchCommand keep0;
	keep0.kind = rules::CommandKind::keep_hand;
	keep0.player = 0;
	rules::MatchCommand keep1;
	keep1.kind = rules::CommandKind::keep_hand;
	keep1.player = 1;
	good.commands.push_back(keep0);
	good.commands.push_back(keep1);
	good.meta.command_count = good.commands.size();

	game::ReplayState viewer(session, good);
	viewer.init();
	CHECK_FALSE(viewer.is_browser_mode());
	CHECK(viewer.total_commands() == 2u);
	CHECK(viewer.checkpoint_count() == 1u);
}

TEST_CASE("SpireState manages mood override in init/on_resume, not focus callbacks")
{
	auto session = make_headless_session();
	game::SpireState state(session);
	state.on_activated();
	CHECK(session->mood_override().empty());
	state.init();
	CHECK(session->mood_override() == "astral_spire");
	state.on_deactivated();
	// Window-focus deactivation must NOT clear the active scene mood override.
	CHECK(session->mood_override() == "astral_spire");

	// A draw result on resume must NOT end or wipe an active run.
	game::DuelState::set_pending_spire_duel(game::SpireDuelLaunchConfig{});
	(void)game::DuelState::consume_pending_spire_duel();
	state.on_resume();
	CHECK(session->mood_override() == "astral_spire");
}

TEST_CASE("ClubOverworldState mood lifecycle ignores window focus callbacks")
{
	auto session = make_headless_session();
	game::ClubOverworldState state(session, false);
	session->set_mood_override("crimson_tension");
	state.on_activated();
	// Focus activation must NOT clobber an unrelated override.
	CHECK(session->mood_override() == "crimson_tension");
	state.on_deactivated();
	// Focus deactivation must NOT clear the override.
	CHECK(session->mood_override() == "crimson_tension");
	session->clear_mood_override();
}

TEST_CASE("SettingsState clears scene mood override on init for live MOOD preview")
{
	auto session = make_headless_session();
	session->set_mood_override("astral_spire");
	game::SettingsState state(session, false, {}, false, {});
	state.init();
	CHECK(session->mood_override().empty());
	state.on_activated();
	state.on_deactivated();
	CHECK(state.covers_screen());
}

TEST_CASE("PackSelectState constructs and initializes cleanly with M13 pack manifest keys")
{
	auto session = make_headless_session();
	game::PackSelectState state(session, {});
	state.init();
	state.on_activated();
	state.on_deactivated();
	CHECK(state.covers_screen());
}
