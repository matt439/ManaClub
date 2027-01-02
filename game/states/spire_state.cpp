#include "game/states/spire_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/spire_io.h"
#include "game/states/duel_state.h"
#include "rules/card.h"
#include "rules/mana.h"
#include "world/campaign.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	template <std::size_t Cap>
	struct FixedBuf
	{
		char data[Cap]{};
		std::size_t len = 0;

		void push(std::string_view s) noexcept
		{
			const std::size_t n = std::min(s.size(), Cap - this->len);
			if (n > 0u)
			{
				std::memcpy(this->data + this->len, s.data(), n);
				this->len += n;
			}
		}

		template <typename Int>
		void push_int(Int v) noexcept
		{
			const auto res = std::to_chars(this->data + this->len, this->data + Cap, v);
			if (res.ec == std::errc{})
			{
				this->len = static_cast<std::size_t>(res.ptr - this->data);
			}
		}

		std::string_view view() const noexcept
		{
			return std::string_view(this->data, this->len);
		}
	};

	constexpr float toast_duration_sec = 2.4f;
	constexpr std::size_t decks_per_page = 4;
	constexpr std::size_t trim_cards_per_page = 6;
	constexpr int map_lanes = 3;

	SpireBattleLauncher& global_default_battle_launcher()
	{
		static SpireBattleLauncher launcher;
		return launcher;
	}

	const labrador::RectangleF hud_rect(8.0f, 4.0f, 272.0f, 46.0f);
	const labrador::RectangleF back_btn(10.0f, 456.0f, 130.0f, 42.0f);
	const labrador::RectangleF end_run_btn(148.0f, 456.0f, 130.0f, 42.0f);
	const labrador::RectangleF full_back_btn(12.0f, 456.0f, 264.0f, 42.0f);
	const labrador::RectangleF toast_rect(12.0f, 422.0f, 264.0f, 26.0f);

	// Deck picker rects.
	const labrador::RectangleF picker_header_rect(10.0f, 10.0f, 268.0f, 64.0f);
	const labrador::RectangleF picker_prev_btn(14.0f, 82.0f, 34.0f, 24.0f);
	const labrador::RectangleF picker_next_btn(240.0f, 82.0f, 34.0f, 24.0f);
	const labrador::RectangleF picker_start_btn(12.0f, 404.0f, 264.0f, 44.0f);

	labrador::RectangleF deck_row_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(12.0f, 114.0f + static_cast<float>(slot) * 68.0f, 264.0f,
									60.0f);
	}

	// Overlay base panel.
	const labrador::RectangleF modal_panel_rect(12.0f, 60.0f, 264.0f, 386.0f);
	const labrador::RectangleF modal_bottom_btn(26.0f, 394.0f, 236.0f, 40.0f);

	// Map layout geometry (floors 0..8).

	labrador::RectangleF relic_pill_rect(std::size_t slot) noexcept
	{
		return labrador::RectangleF(14.0f + static_cast<float>(slot) * 31.0f, 29.0f, 28.0f, 17.0f);
	}

	float spire_node_center_x(int lane) noexcept
	{
		const int clamped = std::clamp(lane, 0, map_lanes - 1);
		return 50.0f + static_cast<float>(clamped) * 94.0f;
	}

	labrador::RectangleF spire_node_rect(int floor, int lane, int total_floors, float eh) noexcept
	{
		const int tf = std::max(2, total_floors);
		if (floor >= tf - 1)
		{
			return labrador::RectangleF(14.0f, 54.0f, 260.0f, 30.0f);
		}
		const float top_y = 106.0f;
		const float bottom_y = 408.0f + std::floor(eh * 0.75f);
		const int non_boss = std::max(1, tf - 1);
		const float row_span = bottom_y - top_y;
		const float step_y = (non_boss > 1) ? (row_span / static_cast<float>(non_boss - 1)) : 0.0f;
		const float cy = bottom_y - static_cast<float>(floor) * step_y;
		const float w = 68.0f;
		const float h = 28.0f;
		return labrador::RectangleF(std::floor(spire_node_center_x(lane) - w * 0.5f),
									std::floor(cy - h * 0.5f), w, h);
	}

	labrador::Vector2F rect_center(const labrador::RectangleF& r) noexcept
	{
		return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
	}

	void draw_connector(labrador::DrawList& list, const labrador::Vector2F& a,
						const labrador::Vector2F& b, float half_width,
						const labrador::Colour& colour)
	{
		const float dx = b.x - a.x;
		const float dy = b.y - a.y;
		const float len = std::sqrt(dx * dx + dy * dy);
		if (len <= 0.5f)
		{
			return;
		}
		const float nx = (-dy / len) * half_width;
		const float ny = (dx / len) * half_width;
		const std::array<labrador::Vector2F, 4> quad = {{
			labrador::Vector2F(a.x + nx, a.y + ny),
			labrador::Vector2F(b.x + nx, b.y + ny),
			labrador::Vector2F(b.x - nx, b.y - ny),
			labrador::Vector2F(a.x - nx, a.y - ny),
		}};
		list.draw_polygon(quad, colour);
	}

	const char* node_short_label(world::SpireNodeKind kind) noexcept
	{
		switch (kind)
		{
		case world::SpireNodeKind::battle:
			return "DUEL";
		case world::SpireNodeKind::elite:
			return "ELITE";
		case world::SpireNodeKind::rest_camp:
			return "CAMP";
		case world::SpireNodeKind::relic_shrine:
			return "RELIC";
		case world::SpireNodeKind::card_draft:
			return "DRAFT";
		case world::SpireNodeKind::merchant:
			return "SHOP";
		case world::SpireNodeKind::boss:
			return "BOSS";
		}
		return "DUEL";
	}

	const char* node_icon_glyph(world::SpireNodeKind kind) noexcept
	{
		switch (kind)
		{
		case world::SpireNodeKind::battle:
			return "!";
		case world::SpireNodeKind::elite:
			return "*";
		case world::SpireNodeKind::rest_camp:
			return "+";
		case world::SpireNodeKind::relic_shrine:
			return "^";
		case world::SpireNodeKind::card_draft:
			return "#";
		case world::SpireNodeKind::merchant:
			return "$";
		case world::SpireNodeKind::boss:
			return "X";
		}
		return "!";
	}

	labrador::Colour node_accent_colour(world::SpireNodeKind kind,
										const PaletteColours& pal) noexcept
	{
		switch (kind)
		{
		case world::SpireNodeKind::battle:
			return pal.mana_colors[3];
		case world::SpireNodeKind::elite:
			return pal.danger;
		case world::SpireNodeKind::rest_camp:
			return pal.success;
		case world::SpireNodeKind::relic_shrine:
			return pal.accent;
		case world::SpireNodeKind::card_draft:
			return pal.mana_colors[1];
		case world::SpireNodeKind::merchant:
			return pal.mana_colors[0];
		case world::SpireNodeKind::boss:
			return pal.mana_colors[2];
		}
		return pal.accent;
	}

	const char* rarity_label(rules::CardRarity rarity) noexcept
	{
		switch (rarity)
		{
		case rules::CardRarity::common:
			return "COMMON";
		case rules::CardRarity::uncommon:
			return "UNCOMMON";
		case rules::CardRarity::rare:
			return "RARE";
		}
		return "COMMON";
	}

	const char* card_type_short(rules::CardType type) noexcept
	{
		switch (type)
		{
		case rules::CardType::land:
			return "Land";
		case rules::CardType::creature:
			return "Creature";
		case rules::CardType::sorcery:
			return "Sorcery";
		case rules::CardType::instant:
			return "Instant";
		case rules::CardType::artifact:
			return "Artifact";
		case rules::CardType::enchantment:
			return "Enchant";
		case rules::CardType::ally:
			return "Ally";
		}
		return "Card";
	}

	bool is_battle_node_kind(world::SpireNodeKind kind) noexcept
	{
		return kind == world::SpireNodeKind::battle || kind == world::SpireNodeKind::elite ||
			   kind == world::SpireNodeKind::boss;
	}

	std::string relic_initials(std::string_view name)
	{
		if (name.empty())
		{
			return "R";
		}
		std::string out;
		out.push_back(name[0]);
		for (std::size_t i = 1; i < name.size() && out.size() < 2; ++i)
		{
			if (name[i - 1] == ' ' && name[i] != ' ')
			{
				out.push_back(name[i]);
			}
		}
		return out;
	}

	const std::vector<world::SpireRelicDef>&
	resolve_relic_pool(const world::PackData& pack) noexcept
	{
		if (!pack.spire_relics.empty())
		{
			return pack.spire_relics;
		}
		return world::default_spire_relics();
	}

	std::vector<world::SpireEncounterDef> resolve_encounter_pool(const world::PackData& pack)
	{
		if (!pack.spire_encounters.empty())
		{
			return pack.spire_encounters;
		}
		return world::default_spire_encounters(pack);
	}
} // namespace

SpireState::SpireState(std::shared_ptr<GameSession> session) : session_(std::move(session))
{
	if (this->session_ == nullptr)
	{
		throw std::invalid_argument("SpireState requires a non-null GameSession.");
	}
}

void SpireState::set_battle_launcher(SpireBattleLauncher launcher)
{
	this->battle_launcher_ = std::move(launcher);
}

void SpireState::set_default_battle_launcher(SpireBattleLauncher launcher)
{
	global_default_battle_launcher() = std::move(launcher);
}

std::optional<PendingSpireDuel> SpireState::take_pending_spire_duel() noexcept
{
	std::optional<PendingSpireDuel> out = std::move(this->pending_duel_);
	this->pending_duel_.reset();
	return out;
}

bool SpireState::handle_pending_battle_result(GameSession& session, bool won, int ending_player_hp,
											  bool* out_run_finished, bool* out_run_cleared)
{
	if (out_run_finished != nullptr)
	{
		*out_run_finished = false;
	}
	if (out_run_cleared != nullptr)
	{
		*out_run_cleared = false;
	}
	std::optional<world::SpireRunState> loaded = load_spire_run(session.pack);
	if (!loaded.has_value() || loaded->finished || loaded->active_node_index < 0)
	{
		return false;
	}
	const std::vector<world::SpireRelicDef>& relics = resolve_relic_pool(session.pack);
	const std::vector<world::SpireEncounterDef> encounters = resolve_encounter_pool(session.pack);
	if (!world::complete_spire_battle(*loaded, session.pack, won, ending_player_hp, relics,
									  encounters))
	{
		return false;
	}
	save_spire_run(*loaded);
	if (out_run_finished != nullptr)
	{
		*out_run_finished = loaded->finished;
	}
	if (out_run_cleared != nullptr)
	{
		*out_run_cleared = loaded->won;
	}
	return true;
}

const std::vector<world::SpireRelicDef>& SpireState::active_relic_pool() const noexcept
{
	return resolve_relic_pool(this->session_->pack);
}

const std::vector<world::SpireEncounterDef>& SpireState::active_encounter_pool() const
{
	if (!this->session_->pack.spire_encounters.empty())
	{
		return this->session_->pack.spire_encounters;
	}
	return this->fallback_encounters_;
}

void SpireState::init()
{
	this->toast_text_.clear();
	this->toast_timer_ = 0.0f;
	this->anim_time_ = 0.0f;
	this->abandon_confirm_ = false;
	this->progress_recorded_ = false;
	this->last_unlock_summary_ = {};
	this->pending_duel_.reset();
	this->last_reload_generation_ = this->session_->reload_generation();
	this->fallback_encounters_ = world::default_spire_encounters(this->session_->pack);
	this->session_->stop_rumble();
	this->load_or_reset_state();
	this->refresh_view();
	this->session_->set_mood_override("astral_spire");
	this->session_->audio.request_bgm(BgmTrack::spire);
	this->announce_status();
}

void SpireState::on_resume()
{
	this->abandon_confirm_ = false;
	this->last_reload_generation_ = this->session_->reload_generation();
	this->fallback_encounters_ = world::default_spire_encounters(this->session_->pack);
	this->session_->stop_rumble();
	if (const auto battle_res = DuelState::consume_pending_spire_result())
	{
		if (battle_res->is_draw)
		{
			this->show_toast("Draw! Retry the battle.", false);
		}
		else
		{
			bool should_apply = true;
			std::optional<world::SpireRunState> loaded = load_spire_run(this->session_->pack);
			if (!loaded.has_value() || loaded->finished || loaded->awaiting_reward ||
				loaded->active_node_index < 0 ||
				static_cast<std::size_t>(loaded->active_node_index) >= loaded->nodes.size())
			{
				// Already persisted by DuelState (or no active run left).
				should_apply = false;
			}
			else
			{
				const world::SpireNodeDef& active =
					loaded->nodes[static_cast<std::size_t>(loaded->active_node_index)];
				if (!is_battle_node_kind(active.kind) || active.cleared)
				{
					should_apply = false;
				}
				else if (!battle_res->spire_encounter_id.empty())
				{
					world::SpireEncounterDef fallback;
					const world::SpireEncounterDef* enc = world::resolve_spire_node_encounter(
						*loaded, loaded->active_node_index, this->session_->pack,
						this->active_encounter_pool(), fallback);
					if (enc != nullptr && !enc->id.empty() &&
						enc->id != battle_res->spire_encounter_id)
					{
						should_apply = false;
					}
				}
			}
			if (should_apply)
			{
				bool run_finished = false;
				bool run_cleared = false;
				SpireState::handle_pending_battle_result(*this->session_, battle_res->won,
														 battle_res->ending_player_hp, &run_finished,
														 &run_cleared);
			}
		}
	}
	this->load_or_reset_state();
	this->refresh_view();
	this->session_->set_mood_override("astral_spire");
	this->session_->audio.request_bgm(BgmTrack::spire);
	this->announce_status();
}

void SpireState::on_activated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(false);
	}
}

void SpireState::on_deactivated()
{
	if (this->session_ != nullptr)
	{
		this->session_->set_focus_muted(true);
	}
}

void SpireState::refresh_view()
{
	const PortraitView view = this->session_->portrait_view();
	this->viewport_ = view.viewport;
	this->camera_ = view.camera;
	this->view_height_ = view.logical_h;
}

void SpireState::rebuild_deck_choices()
{
	this->deck_choices_.clear();
	const world::PackData& pack = this->session_->pack;
	const world::CampaignSave& save = this->session_->save;

	for (const std::string& deck_id : pack.starter_deck_ids)
	{
		const world::DeckDef* deck = world::find_deck(pack, deck_id);
		if (deck == nullptr)
		{
			continue;
		}
		std::vector<std::string> cards = world::expand_deck(*deck);
		if (cards.empty())
		{
			continue;
		}
		DeckChoice choice;
		choice.label = deck->name.empty() ? deck->id : deck->name;
		choice.subtitle = "Starter - " + std::to_string(cards.size()) + " cards";
		choice.cards = std::move(cards);
		this->deck_choices_.push_back(std::move(choice));
	}

	for (std::size_t i = 0; i < save.custom_decks.size(); ++i)
	{
		const world::CustomDeck& custom = save.custom_decks[i];
		const world::DeckValidationResult val = world::validate_custom_deck(custom, save, pack);
		if (!val.valid)
		{
			continue;
		}
		std::vector<std::string> cards;
		for (const world::DeckEntry& entry : custom.entries)
		{
			for (int k = 0; k < entry.count; ++k)
			{
				cards.push_back(entry.card_id);
			}
		}
		if (cards.empty())
		{
			continue;
		}
		DeckChoice choice;
		choice.label = custom.name.empty() ? ("Custom " + std::to_string(i + 1)) : custom.name;
		choice.subtitle = "Custom - " + std::to_string(cards.size()) + " cards";
		choice.cards = std::move(cards);
		this->deck_choices_.push_back(std::move(choice));
	}

	if (this->deck_choices_.empty())
	{
		std::string fallback_name;
		std::vector<std::string> cards =
			world::resolve_active_player_deck(save, pack, &fallback_name);
		if (!cards.empty())
		{
			DeckChoice choice;
			choice.label = fallback_name.empty() ? "Active Deck" : fallback_name;
			choice.subtitle = std::to_string(cards.size()) + " cards";
			choice.cards = std::move(cards);
			this->deck_choices_.push_back(std::move(choice));
		}
	}

	if (this->selected_deck_ >= this->deck_choices_.size())
	{
		this->selected_deck_ = 0;
	}
	const std::size_t pages = this->total_deck_pages();
	if (this->deck_page_ >= pages)
	{
		this->deck_page_ = pages - 1;
	}
}

void SpireState::load_or_reset_state()
{
	this->rebuild_deck_choices();
	std::optional<world::SpireRunState> loaded = load_spire_run(this->session_->pack);
	if (loaded.has_value() && !loaded->nodes.empty())
	{
		this->run_ = std::move(*loaded);
		this->has_run_ = true;
		this->progress_recorded_ = false;
		this->sync_overlay_from_run();
		if (this->run_.finished)
		{
			this->finalize_finished_run_if_needed();
		}
	}
	else
	{
		this->run_ = {};
		this->has_run_ = false;
		this->overlay_ = OverlayMode::none;
		this->progress_recorded_ = false;
		this->map_focus_pos_ = 0;
	}
}

void SpireState::sync_overlay_from_run()
{
	this->overlay_focus_ = 0;
	if (!this->has_run_)
	{
		this->overlay_ = OverlayMode::none;
		return;
	}
	if (this->run_.finished)
	{
		this->overlay_ = OverlayMode::run_finished;
		return;
	}
	if (this->run_.awaiting_reward)
	{
		if (!this->run_.reward_relic_choices.empty())
		{
			this->overlay_ = OverlayMode::relic_reward;
		}
		else if (!this->run_.reward_card_choices.empty())
		{
			this->overlay_ = OverlayMode::card_reward;
		}
		else
		{
			this->overlay_ = OverlayMode::none;
		}
		return;
	}
	if (this->run_.active_node_index >= 0 &&
		static_cast<std::size_t>(this->run_.active_node_index) < this->run_.nodes.size())
	{
		const world::SpireNodeKind kind =
			this->run_.nodes[static_cast<std::size_t>(this->run_.active_node_index)].kind;
		if (kind == world::SpireNodeKind::rest_camp)
		{
			this->overlay_ = OverlayMode::rest_camp;
			return;
		}
		if (kind == world::SpireNodeKind::merchant)
		{
			this->overlay_ = OverlayMode::merchant;
			return;
		}
	}
	this->overlay_ = OverlayMode::none;
	this->map_focus_pos_ = 0;
}

void SpireState::finalize_finished_run_if_needed()
{
	if (!this->has_run_ || !this->run_.finished || this->progress_recorded_)
	{
		return;
	}
	const int floor_reached = std::clamp(this->run_.current_floor + 1, 1,
										 std::max(1, this->run_.total_floors));
	this->last_unlock_summary_ = world::record_spire_run_progress(
		this->session_->save, this->session_->pack, floor_reached, true, this->run_.won);
	this->session_->persist_save();
	clear_spire_run(this->session_->pack.id);
	this->progress_recorded_ = true;
	this->overlay_ = OverlayMode::run_finished;
	this->session_->audio.play_sfx(this->run_.won ? SfxId::trophy_fanfare : SfxId::defeat_sting);
}

void SpireState::persist_run() const
{
	if (this->has_run_ && !this->run_.finished)
	{
		save_spire_run(this->run_);
	}
}

void SpireState::start_new_run_with_deck(std::size_t choice_index)
{
	if (choice_index >= this->deck_choices_.size())
	{
		this->show_toast("No valid deck available", false);
		return;
	}
	const std::uint64_t seed = this->session_->next_rng_seed();
	this->run_ = world::start_spire_run(this->session_->pack,
										this->deck_choices_[choice_index].cards, seed,
										this->active_encounter_pool(), 9);
	this->has_run_ = true;
	this->progress_recorded_ = false;
	this->abandon_confirm_ = false;
	this->last_unlock_summary_ = {};
	this->overlay_ = OverlayMode::none;
	this->map_focus_pos_ = 0;
	this->trim_page_ = 0;
	this->pending_duel_.reset();
	this->persist_run();
	this->session_->audio.play_sfx(SfxId::modal_select);
	this->show_toast("Floor 1: choose your path!", true);
}

void SpireState::abandon_active_run()
{
	if (!this->has_run_)
	{
		return;
	}
	const int floor_reached = std::clamp(this->run_.current_floor + 1, 1,
										 std::max(1, this->run_.total_floors));
	world::record_spire_run_progress(this->session_->save, this->session_->pack, floor_reached,
									 false, false);
	this->session_->persist_save();
	clear_spire_run(this->session_->pack.id);
	this->run_ = {};
	this->has_run_ = false;
	this->overlay_ = OverlayMode::none;
	this->abandon_confirm_ = false;
	this->progress_recorded_ = false;
	this->pending_duel_.reset();
	this->rebuild_deck_choices();
	this->session_->audio.play_sfx(SfxId::ui_back);
	this->show_toast("Run ended", false);
}

void SpireState::enter_node(int node_index)
{
	if (!this->has_run_ || node_index < 0 ||
		static_cast<std::size_t>(node_index) >= this->run_.nodes.size())
	{
		return;
	}
	if (!world::enter_spire_node(this->run_, this->session_->pack, node_index,
								 this->active_relic_pool()))
	{
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	this->abandon_confirm_ = false;
	this->persist_run();
	const world::SpireNodeKind kind =
		this->run_.nodes[static_cast<std::size_t>(node_index)].kind;
	if (is_battle_node_kind(kind))
	{
		this->launch_battle_for_node(node_index);
		return;
	}
	this->session_->audio.play_sfx(SfxId::modal_select);
	this->sync_overlay_from_run();
	this->announce_status();
}

void SpireState::launch_battle_for_node(int node_index)
{
	if (node_index < 0 || static_cast<std::size_t>(node_index) >= this->run_.nodes.size())
	{
		return;
	}
	const world::SpireNodeDef& node = this->run_.nodes[static_cast<std::size_t>(node_index)];
	world::SpireEncounterDef fallback;
	const world::SpireEncounterDef* enc = world::resolve_spire_node_encounter(
		this->run_, node_index, this->session_->pack, this->active_encounter_pool(), fallback);

	PendingSpireDuel req;
	req.node_index = node_index;
	req.node_kind = node.kind;
	if (enc != nullptr)
	{
		req.encounter = *enc;
	}
	req.rule_overrides =
		world::build_spire_match_overrides(this->run_, enc, this->active_relic_pool());
	req.player_deck_cards = this->run_.deck_cards;
	req.seed = this->run_.seed ^ (static_cast<std::uint64_t>(node.floor + 1) * 0x9E3779B97F4A7C15ULL) ^
			   static_cast<std::uint64_t>(node.lane + 17);

	this->pending_duel_ = req;
	this->session_->audio.play_sfx(SfxId::spell_cast);

	SpireBattleLauncher launcher = this->battle_launcher_;
	if (!launcher)
	{
		launcher = global_default_battle_launcher();
	}
	if (launcher && this->context() != nullptr)
	{
		launcher(*this->context(), this->session_, req);
	}
	else if (this->context() != nullptr)
	{
		SpireDuelLaunchConfig cfg;
		cfg.spire_encounter_id = req.encounter.id;
		cfg.spire_mood_id = req.encounter.mood_id.empty() ? "astral_spire" : req.encounter.mood_id;
		cfg.npc.id = req.encounter.id;
		cfg.npc.name = req.encounter.name.empty() ? std::string(node_short_label(node.kind))
												  : req.encounter.name;
		cfg.npc.title = req.encounter.title;
		cfg.npc.portrait = req.encounter.portrait;
		cfg.npc.deck_id = req.encounter.deck_id;
		cfg.npc.ai_tier = req.encounter.ai_tier;
		cfg.npc.ai_profile = req.encounter.ai_profile;
		cfg.player_deck_cards = req.player_deck_cards;
		if (const world::DeckDef* opp_deck =
				world::find_deck(this->session_->pack, req.encounter.deck_id))
		{
			cfg.opp_deck_cards = world::expand_deck(*opp_deck);
		}
		else if (!this->session_->pack.starter_deck_ids.empty())
		{
			if (const world::DeckDef* fallback_deck =
					world::find_deck(this->session_->pack, this->session_->pack.starter_deck_ids[0]))
			{
				cfg.opp_deck_cards = world::expand_deck(*fallback_deck);
			}
		}
		cfg.seed = req.seed;
		cfg.modifiers = req.encounter.modifiers;
		cfg.rule_overrides = req.rule_overrides;
		cfg.ai_tier = req.encounter.ai_tier;
		cfg.boss_bgm = (node.kind == world::SpireNodeKind::boss);
		DuelState::set_pending_spire_duel(std::move(cfg));
		if (auto pending = DuelState::consume_pending_spire_duel())
		{
			this->context()->push(DuelState::create_spire(this->session_, std::move(*pending)));
		}
	}
	else
	{
		const std::string name =
			req.encounter.name.empty() ? std::string(node_short_label(node.kind)) : req.encounter.name;
		this->show_toast("Ready: " + name + " (duel hook pending)", true);
	}
}

std::size_t SpireState::total_deck_pages() const noexcept
{
	if (this->deck_choices_.empty())
	{
		return 1;
	}
	return (this->deck_choices_.size() + decks_per_page - 1) / decks_per_page;
}

std::size_t SpireState::total_trim_pages() const noexcept
{
	if (this->run_.deck_cards.empty())
	{
		return 1;
	}
	return (this->run_.deck_cards.size() + trim_cards_per_page - 1) / trim_cards_per_page;
}

void SpireState::show_toast(std::string message, bool is_success)
{
	this->toast_text_ = std::move(message);
	this->toast_timer_ = toast_duration_sec;
	this->toast_is_success_ = is_success;
	this->session_->announce_accessibility(this->toast_text_, !is_success);
}

void SpireState::announce_status() const
{
	if (!this->has_run_)
	{
		this->session_->announce_accessibility(
			"Relic Spire. Choose a deck to start a 9-floor run.", false);
		return;
	}
	if (this->overlay_ == OverlayMode::run_finished)
	{
		this->session_->announce_accessibility(
			this->run_.won ? "Relic Spire Victory!" : "Relic Spire Run Ended.", false);
		return;
	}
	const std::string msg = "Relic Spire floor " + std::to_string(this->run_.current_floor + 1) +
							" of " + std::to_string(this->run_.total_floors) + ". HP " +
							std::to_string(this->run_.player_hp) + " of " +
							std::to_string(this->run_.max_hp) + ". Gold " +
							std::to_string(this->run_.spire_gold) + ".";
	this->session_->announce_accessibility(msg, false);
}

void SpireState::handle_relic_strip_tap(const labrador::Vector2F& pos)
{
	const std::size_t shown = std::min<std::size_t>(this->run_.relic_ids.size(), 8u);
	for (std::size_t i = 0; i < shown; ++i)
	{
		if (contains(relic_pill_rect(i), pos))
		{
			this->inspect_relic_id_ = this->run_.relic_ids[i];
			this->overlay_ = OverlayMode::relic_inspect;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
	}
}

void SpireState::handle_deck_picker_input(const PointerSnapshot& ptr, bool tap_released,
										  const UiInputSnapshot& ui, float eh)
{
	if (ui.is_pressed(UiNavAction::cancel))
	{
		this->session_->clear_mood_override();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	const std::size_t count = this->deck_choices_.size();
	if (ui.is_pressed(UiNavAction::up) && count > 0)
	{
		this->selected_deck_ = (this->selected_deck_ + count - 1) % count;
		this->deck_page_ = this->selected_deck_ / decks_per_page;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	if (ui.is_pressed(UiNavAction::down) && count > 0)
	{
		this->selected_deck_ = (this->selected_deck_ + 1) % count;
		this->deck_page_ = this->selected_deck_ / decks_per_page;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		return;
	}
	if (ui.is_pressed(UiNavAction::confirm) && count > 0)
	{
		this->start_new_run_with_deck(this->selected_deck_);
		return;
	}
	if (!tap_released)
	{
		return;
	}
	if (contains(offset_rect_y(full_back_btn, eh), ptr.pos))
	{
		this->session_->clear_mood_override();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	if (this->total_deck_pages() > 1)
	{
		if (contains(picker_prev_btn, ptr.pos))
		{
			const std::size_t pages = this->total_deck_pages();
			this->deck_page_ = (this->deck_page_ + pages - 1) % pages;
			this->selected_deck_ = this->deck_page_ * decks_per_page;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(picker_next_btn, ptr.pos))
		{
			this->deck_page_ = (this->deck_page_ + 1) % this->total_deck_pages();
			this->selected_deck_ = this->deck_page_ * decks_per_page;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
	}
	if (contains(offset_rect_y(picker_start_btn, eh), ptr.pos))
	{
		this->start_new_run_with_deck(this->selected_deck_);
		return;
	}
	const std::size_t start = this->deck_page_ * decks_per_page;
	const std::size_t vis = (count > start) ? std::min(decks_per_page, count - start) : 0;
	for (std::size_t i = 0; i < vis; ++i)
	{
		if (contains(deck_row_rect(i), ptr.pos))
		{
			this->selected_deck_ = start + i;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
	}
}

void SpireState::handle_map_input(const PointerSnapshot& ptr, bool tap_released,
								  const UiInputSnapshot& ui, float eh)
{
	if (ui.is_pressed(UiNavAction::cancel))
	{
		this->persist_run();
		this->session_->clear_mood_override();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	const std::vector<int> legal = world::available_next_nodes(this->run_);
	if (!legal.empty())
	{
		if (this->map_focus_pos_ >= legal.size())
		{
			this->map_focus_pos_ = 0;
		}
		if (ui.is_pressed(UiNavAction::left) || ui.is_pressed(UiNavAction::up))
		{
			this->map_focus_pos_ = (this->map_focus_pos_ + legal.size() - 1) % legal.size();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (ui.is_pressed(UiNavAction::right) || ui.is_pressed(UiNavAction::down))
		{
			this->map_focus_pos_ = (this->map_focus_pos_ + 1) % legal.size();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			this->enter_node(legal[this->map_focus_pos_]);
			return;
		}
	}
	if (!tap_released)
	{
		return;
	}
	if (contains(offset_rect_y(back_btn, eh), ptr.pos))
	{
		this->persist_run();
		this->session_->clear_mood_override();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->context()->pop();
		return;
	}
	if (contains(offset_rect_y(end_run_btn, eh), ptr.pos))
	{
		if (this->abandon_confirm_)
		{
			this->abandon_active_run();
		}
		else
		{
			this->abandon_confirm_ = true;
			this->show_toast("Tap END RUN again to abandon", false);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		return;
	}
	this->abandon_confirm_ = false;
	if (contains(hud_rect, ptr.pos))
	{
		this->handle_relic_strip_tap(ptr.pos);
		return;
	}
	for (const int idx : legal)
	{
		const world::SpireNodeDef& node = this->run_.nodes[static_cast<std::size_t>(idx)];
		const labrador::RectangleF r =
			spire_node_rect(node.floor, node.lane, this->run_.total_floors, eh);
		if (contains(r, ptr.pos))
		{
			this->enter_node(idx);
			return;
		}
	}
	// If player has an active battle node (e.g. launcher was not bound yet), tapping it retries.
	if (this->run_.active_node_index >= 0 &&
		static_cast<std::size_t>(this->run_.active_node_index) < this->run_.nodes.size())
	{
		const world::SpireNodeDef& active =
			this->run_.nodes[static_cast<std::size_t>(this->run_.active_node_index)];
		if (is_battle_node_kind(active.kind))
		{
			const labrador::RectangleF r =
				spire_node_rect(active.floor, active.lane, this->run_.total_floors, eh);
			if (contains(r, ptr.pos))
			{
				this->launch_battle_for_node(this->run_.active_node_index);
			}
		}
	}
}

void SpireState::handle_overlay_input(const PointerSnapshot& ptr, bool tap_released,
									  const UiInputSnapshot& ui, float eh)
{
	const float my = std::floor(eh * 0.5f);
	const labrador::RectangleF bottom_btn = offset_rect_y(modal_bottom_btn, my);

	if (this->overlay_ == OverlayMode::relic_inspect)
	{
		if (ui.is_pressed(UiNavAction::cancel) || ui.is_pressed(UiNavAction::confirm) ||
			(tap_released && (contains(bottom_btn, ptr.pos) ||
							  !contains(offset_rect_y(modal_panel_rect, my), ptr.pos))))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->sync_overlay_from_run();
		}
		return;
	}

	if (this->overlay_ == OverlayMode::run_finished)
	{
		const labrador::RectangleF new_btn(26.0f, 344.0f + my, 236.0f, 40.0f);
		const labrador::RectangleF hub_btn(26.0f, 392.0f + my, 236.0f, 40.0f);
		if (ui.is_pressed(UiNavAction::cancel) || (tap_released && contains(hub_btn, ptr.pos)))
		{
			this->session_->clear_mood_override();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
		{
			this->overlay_focus_ = (this->overlay_focus_ + 1u) % 2u;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if ((ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ == 1u))
		{
			this->session_->clear_mood_override();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm) || (tap_released && contains(new_btn, ptr.pos)))
		{
			this->has_run_ = false;
			this->run_ = {};
			this->overlay_ = OverlayMode::none;
			this->progress_recorded_ = false;
			this->rebuild_deck_choices();
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
		return;
	}

	if (tap_released && contains(hud_rect, ptr.pos))
	{
		this->handle_relic_strip_tap(ptr.pos);
		return;
	}

	if (this->overlay_ == OverlayMode::rest_camp)
	{
		const labrador::RectangleF heal_btn(26.0f, 176.0f + my, 236.0f, 64.0f);
		const labrador::RectangleF trim_btn(26.0f, 258.0f + my, 236.0f, 64.0f);
		const bool can_trim = this->run_.deck_cards.size() > 1u;
		const std::size_t focus_count = can_trim ? 2u : 1u;
		if (this->overlay_focus_ >= focus_count)
		{
			this->overlay_focus_ = 0u;
		}
		if (ui.is_pressed(UiNavAction::up) || ui.is_pressed(UiNavAction::down))
		{
			this->overlay_focus_ = (this->overlay_focus_ + 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if ((ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ == 0u) ||
			(tap_released && contains(heal_btn, ptr.pos)))
		{
			if (world::apply_spire_camp_heal(this->run_))
			{
				this->persist_run();
				this->sync_overlay_from_run();
				this->session_->audio.play_sfx(SfxId::scry_chime);
				this->show_toast("Rested! HP restored.", true);
			}
			return;
		}
		if (((ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ == 1u) ||
			 (tap_released && contains(trim_btn, ptr.pos))) &&
			can_trim)
		{
			this->trim_page_ = 0;
			this->overlay_focus_ = 0;
			this->overlay_ = OverlayMode::rest_trim;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (ui.is_pressed(UiNavAction::cancel))
		{
			this->persist_run();
			this->session_->clear_mood_override();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->context()->pop();
		}
		return;
	}

	if (this->overlay_ == OverlayMode::rest_trim)
	{
		const labrador::RectangleF prev_btn(26.0f, 356.0f + my, 52.0f, 28.0f);
		const labrador::RectangleF next_btn(210.0f, 356.0f + my, 52.0f, 28.0f);
		const std::size_t pages = this->total_trim_pages();
		const std::size_t start = this->trim_page_ * trim_cards_per_page;
		const std::size_t vis = (this->run_.deck_cards.size() > start)
									? std::min(trim_cards_per_page,
											   this->run_.deck_cards.size() - start)
									: 0u;
		const std::size_t focus_count = vis + 1u; // rows + BACK
		if (this->overlay_focus_ >= focus_count)
		{
			this->overlay_focus_ = 0u;
		}
		if (ui.is_pressed(UiNavAction::cancel) || (tap_released && contains(bottom_btn, ptr.pos)))
		{
			this->overlay_ = OverlayMode::rest_camp;
			this->overlay_focus_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->overlay_focus_ = (this->overlay_focus_ + focus_count - 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->overlay_focus_ = (this->overlay_focus_ + 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (pages > 1u && ui.is_pressed(UiNavAction::left))
		{
			this->trim_page_ = (this->trim_page_ + pages - 1u) % pages;
			this->overlay_focus_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1u && ui.is_pressed(UiNavAction::right))
		{
			this->trim_page_ = (this->trim_page_ + 1u) % pages;
			this->overlay_focus_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			if (this->overlay_focus_ < vis)
			{
				if (world::apply_spire_camp_trim(this->run_, start + this->overlay_focus_))
				{
					this->persist_run();
					this->sync_overlay_from_run();
					this->session_->audio.play_sfx(SfxId::exile_whoosh);
					this->show_toast("Card trimmed from deck", true);
				}
			}
			else
			{
				this->overlay_ = OverlayMode::rest_camp;
				this->overlay_focus_ = 0;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}
		if (tap_released && pages > 1u)
		{
			if (contains(prev_btn, ptr.pos))
			{
				this->trim_page_ = (this->trim_page_ + pages - 1u) % pages;
				this->overlay_focus_ = 0;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
			if (contains(next_btn, ptr.pos))
			{
				this->trim_page_ = (this->trim_page_ + 1u) % pages;
				this->overlay_focus_ = 0;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
		}
		if (tap_released)
		{
			for (std::size_t i = 0; i < vis; ++i)
			{
				const labrador::RectangleF row(24.0f, 114.0f + my + static_cast<float>(i) * 39.0f,
											   240.0f, 34.0f);
				if (contains(row, ptr.pos))
				{
					if (world::apply_spire_camp_trim(this->run_, start + i))
					{
						this->persist_run();
						this->sync_overlay_from_run();
						this->session_->audio.play_sfx(SfxId::exile_whoosh);
						this->show_toast("Card trimmed from deck", true);
					}
					return;
				}
			}
		}
		return;
	}

	if (this->overlay_ == OverlayMode::card_reward)
	{
		const std::size_t n = std::min<std::size_t>(this->run_.reward_card_choices.size(), 3u);
		const std::size_t focus_count = n + 1u; // choices + SKIP
		if (this->overlay_focus_ >= focus_count)
		{
			this->overlay_focus_ = 0u;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->overlay_focus_ = (this->overlay_focus_ + focus_count - 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->overlay_focus_ = (this->overlay_focus_ + 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::cancel) || (tap_released && contains(bottom_btn, ptr.pos)) ||
			(ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ >= n))
		{
			world::skip_spire_reward(this->run_);
			this->persist_run();
			this->sync_overlay_from_run();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (tap_released)
		{
			for (std::size_t i = 0; i < n; ++i)
			{
				const labrador::RectangleF card_box(
					24.0f, 116.0f + my + static_cast<float>(i) * 88.0f, 240.0f, 80.0f);
				if (contains(card_box, ptr.pos))
				{
					const std::string cid = this->run_.reward_card_choices[i];
					if (world::pick_spire_card_reward(this->run_, i))
					{
						const rules::CardDef* def = world::find_card(this->session_->pack, cid);
						this->persist_run();
						this->sync_overlay_from_run();
						this->session_->audio.play_sfx(SfxId::badge_jingle);
						this->show_toast("Added " + (def != nullptr ? def->name : cid), true);
					}
					return;
				}
			}
		}
		if (ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ < n)
		{
			const std::size_t pick = this->overlay_focus_;
			const std::string cid = this->run_.reward_card_choices[pick];
			if (world::pick_spire_card_reward(this->run_, pick))
			{
				const rules::CardDef* def = world::find_card(this->session_->pack, cid);
				this->persist_run();
				this->sync_overlay_from_run();
				this->session_->audio.play_sfx(SfxId::badge_jingle);
				this->show_toast("Added " + (def != nullptr ? def->name : cid), true);
			}
		}
		return;
	}

	if (this->overlay_ == OverlayMode::relic_reward)
	{
		const std::size_t n = std::min<std::size_t>(this->run_.reward_relic_choices.size(), 3u);
		const std::size_t focus_count = n + 1u; // choices + SKIP
		if (this->overlay_focus_ >= focus_count)
		{
			this->overlay_focus_ = 0u;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->overlay_focus_ = (this->overlay_focus_ + focus_count - 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->overlay_focus_ = (this->overlay_focus_ + 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::cancel) || (tap_released && contains(bottom_btn, ptr.pos)) ||
			(ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ >= n))
		{
			// If a battle also awarded card choices, keep them when skipping only the relic.
			if (!this->run_.reward_card_choices.empty())
			{
				this->run_.reward_relic_choices.clear();
			}
			else
			{
				world::skip_spire_reward(this->run_);
			}
			this->persist_run();
			this->sync_overlay_from_run();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (tap_released)
		{
			for (std::size_t i = 0; i < n; ++i)
			{
				const labrador::RectangleF box(24.0f, 116.0f + my + static_cast<float>(i) * 88.0f,
											   240.0f, 80.0f);
				if (contains(box, ptr.pos))
				{
					const std::string rid = this->run_.reward_relic_choices[i];
					if (world::pick_spire_relic_reward(this->run_, i, this->active_relic_pool()))
					{
						const world::SpireRelicDef* rel =
							world::find_spire_relic(this->active_relic_pool(), rid);
						this->persist_run();
						this->sync_overlay_from_run();
						this->session_->audio.play_sfx(SfxId::rare_reveal);
						this->show_toast("Relic: " + (rel != nullptr ? rel->name : rid), true);
					}
					return;
				}
			}
		}
		if (ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ < n)
		{
			const std::size_t pick = this->overlay_focus_;
			const std::string rid = this->run_.reward_relic_choices[pick];
			if (world::pick_spire_relic_reward(this->run_, pick, this->active_relic_pool()))
			{
				const world::SpireRelicDef* rel =
					world::find_spire_relic(this->active_relic_pool(), rid);
				this->persist_run();
				this->sync_overlay_from_run();
				this->session_->audio.play_sfx(SfxId::rare_reveal);
				this->show_toast("Relic: " + (rel != nullptr ? rel->name : rid), true);
			}
		}
		return;
	}

	if (this->overlay_ == OverlayMode::merchant)
	{
		const std::size_t rel_n = std::min<std::size_t>(this->run_.merchant_relic_ids.size(), 2u);
		const std::size_t card_n = std::min<std::size_t>(this->run_.merchant_card_ids.size(), 3u);
		const std::size_t focus_count = rel_n + card_n + 1u; // relics + cards + LEAVE
		if (this->overlay_focus_ >= focus_count)
		{
			this->overlay_focus_ = 0u;
		}
		if (ui.is_pressed(UiNavAction::up))
		{
			this->overlay_focus_ = (this->overlay_focus_ + focus_count - 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::down))
		{
			this->overlay_focus_ = (this->overlay_focus_ + 1u) % focus_count;
			this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
			return;
		}
		if (ui.is_pressed(UiNavAction::cancel) || (tap_released && contains(bottom_btn, ptr.pos)) ||
			(ui.is_pressed(UiNavAction::confirm) && this->overlay_focus_ >= rel_n + card_n))
		{
			world::leave_spire_merchant(this->run_);
			this->persist_run();
			this->sync_overlay_from_run();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (ui.is_pressed(UiNavAction::confirm))
		{
			const bool is_relic = (this->overlay_focus_ < rel_n);
			const std::size_t idx =
				is_relic ? this->overlay_focus_ : (this->overlay_focus_ - rel_n);
			if (world::buy_spire_merchant_item(this->run_, this->session_->pack, is_relic, idx,
											   this->active_relic_pool()))
			{
				this->persist_run();
				this->session_->audio.play_sfx(is_relic ? SfxId::rare_reveal : SfxId::card_draw);
				this->show_toast(is_relic ? "Bought relic!" : "Bought card!", true);
			}
			else
			{
				this->show_toast("Not enough gold", false);
			}
			return;
		}
		if (!tap_released)
		{
			return;
		}
		for (std::size_t i = 0; i < rel_n; ++i)
		{
			const labrador::RectangleF row(24.0f, 128.0f + my + static_cast<float>(i) * 44.0f,
										   240.0f, 38.0f);
			if (contains(row, ptr.pos))
			{
				if (world::buy_spire_merchant_item(this->run_, this->session_->pack, true, i,
												   this->active_relic_pool()))
				{
					this->persist_run();
					this->session_->audio.play_sfx(SfxId::rare_reveal);
					this->show_toast("Bought relic!", true);
				}
				else
				{
					this->show_toast("Not enough gold", false);
				}
				return;
			}
		}
		const float cards_y = 240.0f + my;
		for (std::size_t i = 0; i < card_n; ++i)
		{
			const labrador::RectangleF row(24.0f, cards_y + static_cast<float>(i) * 42.0f, 240.0f,
										   36.0f);
			if (contains(row, ptr.pos))
			{
				if (world::buy_spire_merchant_item(this->run_, this->session_->pack, false, i,
												   this->active_relic_pool()))
				{
					this->persist_run();
					this->session_->audio.play_sfx(SfxId::card_draw);
					this->show_toast("Bought card!", true);
				}
				else
				{
					this->show_toast("Not enough gold", false);
				}
				return;
			}
		}
	}
}

void SpireState::update(float dt)
{
	this->session_->poll_audio(dt);
	if (this->session_->save.reduce_motion)
	{
		this->anim_time_ = 0.0f;
	}
	else
	{
		this->anim_time_ += dt;
	}
	if (this->toast_timer_ > 0.0f)
	{
		this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		if (this->toast_timer_ == 0.0f)
		{
			this->toast_text_.clear();
		}
	}
	if (this->session_->reload_generation() != this->last_reload_generation_)
	{
		this->last_reload_generation_ = this->session_->reload_generation();
		this->fallback_encounters_ = world::default_spire_encounters(this->session_->pack);
		this->load_or_reset_state();
		this->refresh_view();
	}

	const PointerSnapshot ptr =
		this->pointer_.update(dt, *this->session_->app->mouse(), *this->session_->app->touch(),
							  this->camera_, this->viewport_);
	const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
	const bool tap_released =
		ptr.tap_released || (this->session_->save.tap_only_mode && ptr.drag_released);
	const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	if (!this->has_run_)
	{
		this->handle_deck_picker_input(ptr, tap_released, ui, eh);
		return;
	}
	if (this->overlay_ != OverlayMode::none)
	{
		this->handle_overlay_input(ptr, tap_released, ui, eh);
		return;
	}
	this->handle_map_input(ptr, tap_released, ui, eh);
}

void SpireState::on_window_size_changed(int width, int height)
{
	if (this->session_ != nullptr)
	{
		this->session_->on_window_size_changed(width, height);
	}
	this->refresh_view();
}

void SpireState::draw_top_hud(labrador::DrawList& list, const labrador::RenderResources& resources,
							  const PaletteColours& pal) const
{
	draw_panel(list, hud_rect, pal.accent, pal.panel, 1.5f);
	const labrador::FontHandle small_font = this->session_->small_font;

	// HP bar.
	const labrador::RectangleF hp_bg(14.0f, 10.0f, 114.0f, 14.0f);
	draw_panel(list, hp_bg, pal.border, pal.bg, 1.0f);
	const int max_hp = std::max(1, this->run_.max_hp);
	const int cur_hp = std::clamp(this->run_.player_hp, 0, max_hp);
	const float hp_ratio = static_cast<float>(cur_hp) / static_cast<float>(max_hp);
	const float hp_w = std::max(0.0f, std::round((hp_bg.width - 2.0f) * hp_ratio));
	if (hp_w > 0.0f)
	{
		const labrador::Colour hp_col = (hp_ratio <= 0.35f) ? pal.danger : pal.success;
		list.draw_rect(
			labrador::RectangleF(hp_bg.x + 1.0f, hp_bg.y + 1.0f, hp_w, hp_bg.height - 2.0f),
			hp_col);
	}
	FixedBuf<32> hp_buf;
	hp_buf.push("HP ");
	hp_buf.push_int(cur_hp);
	hp_buf.push("/");
	hp_buf.push_int(max_hp);
	draw_centered_text(list, resources, small_font, hp_bg, hp_buf.view(), pal.text);

	// Floor badge.
	FixedBuf<24> fl_buf;
	fl_buf.push("FL ");
	fl_buf.push_int(this->run_.current_floor + 1);
	fl_buf.push("/");
	fl_buf.push_int(this->run_.total_floors);
	draw_centered_text(list, resources, small_font, labrador::RectangleF(132.0f, 9.0f, 72.0f, 16.0f),
					   fl_buf.view(), pal.accent);

	// Gold readout.
	const labrador::RectangleF gold_box(208.0f, 9.0f, 66.0f, 16.0f);
	draw_panel(list, gold_box, pal.accent, pal.bg, 1.0f);
	FixedBuf<16> gold_buf;
	gold_buf.push_int(this->run_.spire_gold);
	gold_buf.push("G");
	draw_centered_text(list, resources, small_font, gold_box, gold_buf.view(), pal.accent);

	// Equipped Relic strip (tappable).
	if (this->run_.relic_ids.empty())
	{
		draw_ui_text(list, small_font, "Relics: none (tap shrines)",
					 labrador::Vector2F(14.0f, 32.0f), pal.text_muted);
		return;
	}
	const std::vector<world::SpireRelicDef>& pool = this->active_relic_pool();
	const std::size_t shown = std::min<std::size_t>(this->run_.relic_ids.size(), 8u);
	for (std::size_t i = 0; i < shown; ++i)
	{
		const std::string& rid = this->run_.relic_ids[i];
		const world::SpireRelicDef* rel = world::find_spire_relic(pool, rid);
		const labrador::Colour rcol =
			rel != nullptr ? rarity_colour(rel->rarity, pal) : pal.accent;
		const labrador::RectangleF pill = relic_pill_rect(i);
		draw_panel(list, pill, rcol, pal.bg, 1.0f);
		const std::string tag = relic_initials(rel != nullptr ? rel->name : rid);
		draw_centered_text(list, resources, small_font, pill, tag, rcol);
	}
}

void SpireState::draw_deck_picker(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  const PaletteColours& pal, float eh) const
{
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const world::CampaignSave& save = this->session_->save;
	const float cam_scale = list.camera().scale;

	draw_panel(list, picker_header_rect, pal.accent, pal.panel, 2.0f);
	draw_foil_shimmer(list, picker_header_rect, this->anim_time_, save.reduce_motion);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(14.0f, 14.0f, 260.0f, 22.0f), "RELIC SPIRE",
					   pal.accent);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(14.0f, 38.0f, 260.0f, 15.0f),
					   "9-floor gauntlet with relics & drafts", pal.text);
	FixedBuf<48> stats_buf;
	stats_buf.push("BEST FL: ");
	stats_buf.push_int(save.spire_highest_floor);
	stats_buf.push("   CLEARS: ");
	stats_buf.push_int(save.spire_clears);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(14.0f, 54.0f, 260.0f, 14.0f), stats_buf.view(),
					   pal.text_muted);

	const std::size_t pages = this->total_deck_pages();
	if (pages > 1)
	{
		draw_button(list, resources, mono_font, picker_prev_btn, "<", pal);
		draw_button(list, resources, mono_font, picker_next_btn, ">", pal);
	}
	FixedBuf<32> page_buf;
	page_buf.push("CHOOSE DECK  P");
	page_buf.push_int(this->deck_page_ + 1);
	page_buf.push("/");
	page_buf.push_int(pages);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(52.0f, 84.0f, 184.0f, 20.0f), page_buf.view(),
					   pal.accent);

	const std::size_t start = this->deck_page_ * decks_per_page;
	const std::size_t vis = (this->deck_choices_.size() > start)
								? std::min(decks_per_page, this->deck_choices_.size() - start)
								: 0;
	for (std::size_t i = 0; i < vis; ++i)
	{
		const std::size_t idx = start + i;
		const DeckChoice& choice = this->deck_choices_[idx];
		const bool selected = (idx == this->selected_deck_);
		const labrador::RectangleF row = deck_row_rect(i);
		draw_panel(list, row, selected ? pal.accent : pal.border,
				   selected ? pal.panel_alt : pal.panel, selected ? 2.0f : 1.5f);
		draw_ui_text(list, mono_font,
					 truncate_text(resources, mono_font, choice.label, 240.0f, cam_scale),
					 labrador::Vector2F(row.x + 12.0f, row.y + 12.0f),
					 selected ? pal.accent : pal.text);
		draw_ui_text(list, small_font,
					 truncate_text(resources, small_font, choice.subtitle, 240.0f, cam_scale),
					 labrador::Vector2F(row.x + 12.0f, row.y + 34.0f), pal.text_muted);
	}

	draw_button(list, resources, mono_font, offset_rect_y(picker_start_btn, eh), "NEW RUN", pal,
				!this->deck_choices_.empty(), false, !this->deck_choices_.empty());
	draw_button(list, resources, mono_font, offset_rect_y(full_back_btn, eh), "HUB", pal);
}

void SpireState::draw_spire_map(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								const PaletteColours& pal, float eh) const
{
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const std::vector<int> legal = world::available_next_nodes(this->run_);
	const std::vector<world::SpireEncounterDef>& enc_pool = this->active_encounter_pool();

	// Draw lane connectors first (behind node cards).
	for (const world::SpireNodeDef& node : this->run_.nodes)
	{
		const labrador::RectangleF src_rect =
			spire_node_rect(node.floor, node.lane, this->run_.total_floors, eh);
		const labrador::Vector2F src = rect_center(src_rect);
		for (const int next_lane : node.next_lanes)
		{
			const labrador::RectangleF dst_rect =
				spire_node_rect(node.floor + 1, next_lane, this->run_.total_floors, eh);
			const bool is_active_edge =
				node.cleared && node.floor == this->run_.current_floor &&
				node.lane == this->run_.current_lane;
			draw_connector(list, src, rect_center(dst_rect), is_active_edge ? 1.5f : 1.0f,
						   is_active_edge ? pal.accent : pal.border.premultiplied(0.45f));
		}
	}

	// Draw nodes.
	const bool pulse_on = !this->session_->save.reduce_motion &&
						  (std::sin(this->anim_time_ * 6.0f) > 0.0f);
	for (std::size_t i = 0; i < this->run_.nodes.size(); ++i)
	{
		const world::SpireNodeDef& node = this->run_.nodes[i];
		const bool is_legal =
			std::find(legal.begin(), legal.end(), static_cast<int>(i)) != legal.end();
		const bool is_active = (static_cast<int>(i) == this->run_.active_node_index);
		const labrador::RectangleF rect =
			spire_node_rect(node.floor, node.lane, this->run_.total_floors, eh);
		const labrador::Colour accent = node_accent_colour(node.kind, pal);

		labrador::Colour border = pal.border;
		labrador::Colour fill = pal.panel_alt;
		labrador::Colour text_col = pal.text_muted;
		if (node.cleared)
		{
			border = pal.success.premultiplied(0.65f);
			fill = pal.bg;
			text_col = pal.success;
		}
		else if (is_active || is_legal)
		{
			border = (is_legal && pulse_on) ? pal.text : accent;
			fill = pal.panel;
			text_col = accent;
		}

		draw_panel(list, rect, border, fill, (is_legal || is_active) ? 2.0f : 1.0f);
		if (node.kind == world::SpireNodeKind::boss)
		{
			std::string boss_title = "FLOOR 9 BOSS";
			if (const world::SpireEncounterDef* boss_enc =
					world::find_spire_encounter(enc_pool, node.encounter_id);
				boss_enc != nullptr && !boss_enc->name.empty())
			{
				boss_title = "BOSS: " + boss_enc->name;
			}
			draw_centered_text(list, resources, mono_font, rect,
							   truncate_text(resources, mono_font, boss_title, rect.width - 12.0f,
											 list.camera().scale),
							   node.cleared ? pal.success : accent);
		}
		else
		{
			std::string lbl = std::string(node_icon_glyph(node.kind)) + " " +
							  node_short_label(node.kind);
			if (node.cleared)
			{
				lbl = "OK " + std::string(node_short_label(node.kind));
			}
			draw_centered_text(list, resources, small_font, rect, lbl, text_col);
		}
	}

	// Footer buttons.
	draw_button(list, resources, mono_font, offset_rect_y(back_btn, eh), "HUB", pal);
	draw_button(list, resources, mono_font, offset_rect_y(end_run_btn, eh),
				this->abandon_confirm_ ? "CONFIRM?" : "END RUN", pal, true,
				this->abandon_confirm_, this->abandon_confirm_);
}

void SpireState::draw_rest_camp_overlay(labrador::DrawList& list,
										const labrador::RenderResources& resources,
										const PaletteColours& pal, float eh) const
{
	const float my = std::floor(eh * 0.5f);
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;

	list.draw_rect(labrador::RectangleF(0.0f, 50.0f, logical_width, this->view_height_ - 50.0f),
				   labrador::Colour::black.premultiplied(0.76f));
	const labrador::RectangleF panel = offset_rect_y(modal_panel_rect, my);
	draw_panel(list, panel, pal.success, pal.panel, 2.0f);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(panel.x, panel.y + 14.0f, panel.width, 22.0f),
					   "REST CAMP", pal.success);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(panel.x + 12.0f, panel.y + 42.0f, panel.width - 24.0f,
											24.0f),
					   "Recover HP or trim one card from your deck", pal.text_muted);

	const int heal_amt = std::max(6, (this->run_.max_hp * 35) / 100);
	FixedBuf<48> heal_buf;
	heal_buf.push("HEAL (+");
	heal_buf.push_int(heal_amt);
	heal_buf.push(" HP)");
	FixedBuf<48> trim_buf;
	trim_buf.push("TRIM CARD (");
	trim_buf.push_int(this->run_.deck_cards.size());
	trim_buf.push(" cards)");
	const labrador::RectangleF heal_rect(26.0f, 176.0f + my, 236.0f, 64.0f);
	const labrador::RectangleF trim_rect(26.0f, 258.0f + my, 236.0f, 64.0f);
	draw_button(list, resources, mono_font, heal_rect, heal_buf.view(), pal, true, false, true);
	draw_button(list, resources, mono_font, trim_rect, trim_buf.view(), pal,
				this->run_.deck_cards.size() > 1, false, false);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		draw_focus_ring(list, (this->overlay_focus_ == 1u) ? trim_rect : heal_rect, pal, pulse);
	}
}

void SpireState::draw_rest_trim_overlay(labrador::DrawList& list,
										const labrador::RenderResources& resources,
										const PaletteColours& pal, float eh) const
{
	const float my = std::floor(eh * 0.5f);
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float cam_scale = list.camera().scale;

	list.draw_rect(labrador::RectangleF(0.0f, 50.0f, logical_width, this->view_height_ - 50.0f),
				   labrador::Colour::black.premultiplied(0.76f));
	const labrador::RectangleF panel = offset_rect_y(modal_panel_rect, my);
	draw_panel(list, panel, pal.accent, pal.panel, 2.0f);
	draw_centered_text(list, resources, mono_font,
					   labrador::RectangleF(panel.x, panel.y + 12.0f, panel.width, 20.0f),
					   "TRIM 1 CARD", pal.accent);

	const std::size_t start = this->trim_page_ * trim_cards_per_page;
	const std::size_t vis = (this->run_.deck_cards.size() > start)
								? std::min(trim_cards_per_page,
										   this->run_.deck_cards.size() - start)
								: 0;
	for (std::size_t i = 0; i < vis; ++i)
	{
		const std::string& cid = this->run_.deck_cards[start + i];
		const rules::CardDef* def = world::find_card(this->session_->pack, cid);
		const labrador::RectangleF row(24.0f, 114.0f + my + static_cast<float>(i) * 39.0f, 240.0f,
									   34.0f);
		draw_panel(list, row, pal.border, pal.panel_alt, 1.0f);
		const std::string name = def != nullptr ? def->name : cid;
		draw_ui_text(list, small_font, truncate_text(resources, small_font, name, 178.0f, cam_scale),
					 labrador::Vector2F(row.x + 8.0f, row.y + 10.0f), pal.text);
		if (def != nullptr)
		{
			draw_ui_text(list, small_font, rules::format_mana_cost(def->cost),
						 labrador::Vector2F(row.x + 194.0f, row.y + 10.0f), pal.accent);
		}
	}

	const std::size_t pages = this->total_trim_pages();
	if (pages > 1)
	{
		draw_button(list, resources, mono_font,
					labrador::RectangleF(26.0f, 356.0f + my, 52.0f, 28.0f), "<", pal);
		draw_button(list, resources, mono_font,
					labrador::RectangleF(210.0f, 356.0f + my, 52.0f, 28.0f), ">", pal);
	}
	FixedBuf<24> page_buf;
	page_buf.push("P");
	page_buf.push_int(this->trim_page_ + 1);
	page_buf.push("/");
	page_buf.push_int(pages);
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(84.0f, 356.0f + my, 120.0f, 28.0f), page_buf.view(),
					   pal.text_muted);
	const labrador::RectangleF back_rect = offset_rect_y(modal_bottom_btn, my);
	draw_button(list, resources, mono_font, back_rect, "BACK", pal);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const labrador::RectangleF target =
			(this->overlay_focus_ < vis)
				? labrador::RectangleF(24.0f, 114.0f + my +
												  static_cast<float>(this->overlay_focus_) * 39.0f,
									   240.0f, 34.0f)
				: back_rect;
		draw_focus_ring(list, target, pal, pulse);
	}
}

void SpireState::draw_card_reward_overlay(labrador::DrawList& list,
										  const labrador::RenderResources& resources,
										  const PaletteColours& pal, float eh) const
{
	const float my = std::floor(eh * 0.5f);
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float cam_scale = list.camera().scale;

	list.draw_rect(labrador::RectangleF(0.0f, 50.0f, logical_width, this->view_height_ - 50.0f),
				   labrador::Colour::black.premultiplied(0.76f));
	const labrador::RectangleF panel = offset_rect_y(modal_panel_rect, my);
	draw_panel(list, panel, pal.mana_colors[1], pal.panel, 2.0f);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(panel.x, panel.y + 12.0f, panel.width, 20.0f),
					   "CHOOSE A CARD", pal.mana_colors[1]);

	const std::size_t n = std::min<std::size_t>(this->run_.reward_card_choices.size(), 3u);
	for (std::size_t i = 0; i < n; ++i)
	{
		const std::string& cid = this->run_.reward_card_choices[i];
		const rules::CardDef* def = world::find_card(this->session_->pack, cid);
		const labrador::RectangleF box(24.0f, 116.0f + my + static_cast<float>(i) * 88.0f, 240.0f,
									   80.0f);
		const labrador::Colour rcol =
			def != nullptr ? rarity_colour(def->rarity, pal) : pal.border;
		draw_panel(list, box, rcol, pal.panel_alt, 1.5f);
		if (def != nullptr && !def->art.empty())
		{
			this->session_->assets.draw_card_art(
				list, resources, def->art, labrador::RectangleF(box.x + 6.0f, box.y + 8.0f, 44.0f, 44.0f));
		}
		const float tx = (def != nullptr && !def->art.empty()) ? (box.x + 56.0f) : (box.x + 10.0f);
		const float tw = box.x + box.width - tx - 8.0f;
		const std::string title = def != nullptr ? def->name : cid;
		draw_ui_text(list, mono_font, truncate_text(resources, mono_font, title, tw, cam_scale),
					 labrador::Vector2F(tx, box.y + 8.0f), pal.text);
		if (def != nullptr)
		{
			std::string meta = std::string(card_type_short(def->type)) + "  " +
							   rules::format_mana_cost(def->cost);
			if (def->type == rules::CardType::creature)
			{
				meta += "  " + std::to_string(def->power) + "/" + std::to_string(def->toughness);
			}
			draw_ui_text(list, small_font, truncate_text(resources, small_font, meta, tw, cam_scale),
						 labrador::Vector2F(tx, box.y + 27.0f), rcol);
			const std::string rules =
				wrap_utf8_text(resources, small_font, def->rules_text, tw, cam_scale);
			const labrador::RectangleF clip_box(tx - 1.0f, box.y + 44.0f, tw + 2.0f,
												std::max(0.0f, box.y + box.height - (box.y + 48.0f)));
			const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
			list.set_clip_rect(world_rect_to_clip(clip_box, list.camera(), list.viewport()));
			draw_ui_text(list, small_font, rules, labrador::Vector2F(tx, box.y + 46.0f),
						 pal.text_muted);
			if (prev_clip.has_value())
			{
				list.set_clip_rect(*prev_clip);
			}
			else
			{
				list.clear_clip_rect();
			}
		}
	}

	const labrador::RectangleF skip_rect = offset_rect_y(modal_bottom_btn, my);
	draw_button(list, resources, mono_font, skip_rect, "SKIP", pal);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const labrador::RectangleF target =
			(this->overlay_focus_ < n)
				? labrador::RectangleF(24.0f, 116.0f + my +
												  static_cast<float>(this->overlay_focus_) * 88.0f,
									   240.0f, 80.0f)
				: skip_rect;
		draw_focus_ring(list, target, pal, pulse);
	}
}

void SpireState::draw_relic_reward_overlay(labrador::DrawList& list,
										   const labrador::RenderResources& resources,
										   const PaletteColours& pal, float eh) const
{
	const float my = std::floor(eh * 0.5f);
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float cam_scale = list.camera().scale;
	const std::vector<world::SpireRelicDef>& pool = this->active_relic_pool();

	list.draw_rect(labrador::RectangleF(0.0f, 50.0f, logical_width, this->view_height_ - 50.0f),
				   labrador::Colour::black.premultiplied(0.76f));
	const labrador::RectangleF panel = offset_rect_y(modal_panel_rect, my);
	draw_panel(list, panel, pal.accent, pal.panel, 2.0f);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(panel.x, panel.y + 12.0f, panel.width, 20.0f),
					   "CHOOSE A RELIC", pal.accent);

	const std::size_t n = std::min<std::size_t>(this->run_.reward_relic_choices.size(), 3u);
	for (std::size_t i = 0; i < n; ++i)
	{
		const std::string& rid = this->run_.reward_relic_choices[i];
		const world::SpireRelicDef* rel = world::find_spire_relic(pool, rid);
		const labrador::Colour rcol =
			rel != nullptr ? rarity_colour(rel->rarity, pal) : pal.accent;
		const labrador::RectangleF box(24.0f, 116.0f + my + static_cast<float>(i) * 88.0f, 240.0f,
									   80.0f);
		draw_panel(list, box, rcol, pal.panel_alt, 1.5f);
		const std::string name = rel != nullptr ? rel->name : rid;
		draw_ui_text(list, mono_font, truncate_text(resources, mono_font, name, 168.0f, cam_scale),
					 labrador::Vector2F(box.x + 10.0f, box.y + 8.0f), pal.text);
		if (rel != nullptr)
		{
			draw_ui_text(list, small_font, rarity_label(rel->rarity),
						 labrador::Vector2F(box.x + 178.0f, box.y + 10.0f), rcol);
			const std::string wrapped =
				wrap_utf8_text(resources, small_font, rel->description, 220.0f, cam_scale);
			const labrador::RectangleF clip_box(box.x + 8.0f, box.y + 26.0f, 224.0f,
												std::max(0.0f, box.y + box.height - (box.y + 30.0f)));
			const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
			list.set_clip_rect(world_rect_to_clip(clip_box, list.camera(), list.viewport()));
			draw_ui_text(list, small_font, wrapped,
						 labrador::Vector2F(box.x + 10.0f, box.y + 28.0f), pal.text_muted);
			if (prev_clip.has_value())
			{
				list.set_clip_rect(*prev_clip);
			}
			else
			{
				list.clear_clip_rect();
			}
		}
	}

	const labrador::RectangleF skip_rect = offset_rect_y(modal_bottom_btn, my);
	draw_button(list, resources, mono_font, skip_rect, "SKIP", pal);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		const labrador::RectangleF target =
			(this->overlay_focus_ < n)
				? labrador::RectangleF(24.0f, 116.0f + my +
												  static_cast<float>(this->overlay_focus_) * 88.0f,
									   240.0f, 80.0f)
				: skip_rect;
		draw_focus_ring(list, target, pal, pulse);
	}
}

void SpireState::draw_merchant_overlay(labrador::DrawList& list,
									   const labrador::RenderResources& resources,
									   const PaletteColours& pal, float eh) const
{
	const float my = std::floor(eh * 0.5f);
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const float cam_scale = list.camera().scale;
	const std::vector<world::SpireRelicDef>& pool = this->active_relic_pool();

	list.draw_rect(labrador::RectangleF(0.0f, 50.0f, logical_width, this->view_height_ - 50.0f),
				   labrador::Colour::black.premultiplied(0.76f));
	const labrador::RectangleF panel = offset_rect_y(modal_panel_rect, my);
	draw_panel(list, panel, pal.mana_colors[0], pal.panel, 2.0f);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(panel.x, panel.y + 12.0f, panel.width, 20.0f),
					   "SPIRE MERCHANT", pal.accent);
	FixedBuf<32> gold_buf;
	gold_buf.push("GOLD: ");
	gold_buf.push_int(this->run_.spire_gold);
	gold_buf.push("G");
	draw_centered_text(list, resources, small_font,
					   labrador::RectangleF(panel.x, panel.y + 34.0f, panel.width, 16.0f),
					   gold_buf.view(), pal.text);

	draw_ui_text(list, small_font, "RELICS", labrador::Vector2F(24.0f, 112.0f + my), pal.accent);
	const std::size_t rel_n = std::min<std::size_t>(this->run_.merchant_relic_ids.size(), 2u);
	for (std::size_t i = 0; i < rel_n; ++i)
	{
		const std::string& rid = this->run_.merchant_relic_ids[i];
		const world::SpireRelicDef* rel = world::find_spire_relic(pool, rid);
		const int price = rel != nullptr ? std::max(0, rel->shop_price) : 75;
		const bool afford = this->run_.spire_gold >= price;
		const labrador::RectangleF row(24.0f, 128.0f + my + static_cast<float>(i) * 44.0f, 240.0f,
									   38.0f);
		draw_panel(list, row, afford ? pal.accent : pal.border, pal.panel_alt, 1.0f);
		draw_ui_text(list, small_font,
					 truncate_text(resources, small_font, rel != nullptr ? rel->name : rid, 168.0f,
								   cam_scale),
					 labrador::Vector2F(row.x + 8.0f, row.y + 11.0f),
					 afford ? pal.text : pal.text_muted);
		FixedBuf<16> price_buf;
		price_buf.push_int(price);
		price_buf.push("G");
		draw_ui_text(list, small_font, price_buf.view(),
					 labrador::Vector2F(row.x + 190.0f, row.y + 11.0f),
					 afford ? pal.accent : pal.danger);
	}

	draw_ui_text(list, small_font, "CARDS", labrador::Vector2F(24.0f, 224.0f + my),
				 pal.mana_colors[1]);
	const std::size_t card_n = std::min<std::size_t>(this->run_.merchant_card_ids.size(), 3u);
	const float cards_y = 240.0f + my;
	for (std::size_t i = 0; i < card_n; ++i)
	{
		const std::string& cid = this->run_.merchant_card_ids[i];
		const rules::CardDef* def = world::find_card(this->session_->pack, cid);
		const int price = world::spire_card_shop_price(this->session_->pack, cid);
		const bool afford = this->run_.spire_gold >= price;
		const labrador::RectangleF row(24.0f, cards_y + static_cast<float>(i) * 42.0f, 240.0f,
									   36.0f);
		draw_panel(list, row, afford ? pal.mana_colors[1] : pal.border, pal.panel_alt, 1.0f);
		draw_ui_text(list, small_font,
					 truncate_text(resources, small_font, def != nullptr ? def->name : cid, 168.0f,
								   cam_scale),
					 labrador::Vector2F(row.x + 8.0f, row.y + 10.0f),
					 afford ? pal.text : pal.text_muted);
		FixedBuf<16> price_buf;
		price_buf.push_int(price);
		price_buf.push("G");
		draw_ui_text(list, small_font, price_buf.view(),
					 labrador::Vector2F(row.x + 190.0f, row.y + 10.0f),
					 afford ? pal.accent : pal.danger);
	}

	const labrador::RectangleF leave_rect = offset_rect_y(modal_bottom_btn, my);
	draw_button(list, resources, mono_font, leave_rect, "LEAVE", pal);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		labrador::RectangleF target = leave_rect;
		if (this->overlay_focus_ < rel_n)
		{
			target = labrador::RectangleF(
				24.0f, 128.0f + my + static_cast<float>(this->overlay_focus_) * 44.0f, 240.0f,
				38.0f);
		}
		else if (this->overlay_focus_ < rel_n + card_n)
		{
			target = labrador::RectangleF(
				24.0f, cards_y + static_cast<float>(this->overlay_focus_ - rel_n) * 42.0f, 240.0f,
				36.0f);
		}
		draw_focus_ring(list, target, pal, pulse);
	}
}

void SpireState::draw_relic_inspect_overlay(labrador::DrawList& list,
											const labrador::RenderResources& resources,
											const PaletteColours& pal, float eh) const
{
	const float my = std::floor(eh * 0.5f);
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const world::SpireRelicDef* rel =
		world::find_spire_relic(this->active_relic_pool(), this->inspect_relic_id_);

	list.draw_rect(labrador::RectangleF(0.0f, 50.0f, logical_width, this->view_height_ - 50.0f),
				   labrador::Colour::black.premultiplied(0.76f));
	const labrador::RectangleF panel = offset_rect_y(modal_panel_rect, my);
	const labrador::Colour rcol = rel != nullptr ? rarity_colour(rel->rarity, pal) : pal.accent;
	draw_panel(list, panel, rcol, pal.panel, 2.0f);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(panel.x + 10.0f, panel.y + 20.0f, panel.width - 20.0f,
											24.0f),
					   rel != nullptr ? rel->name : this->inspect_relic_id_, rcol);
	if (rel != nullptr)
	{
		draw_centered_text(list, resources, small_font,
						   labrador::RectangleF(panel.x, panel.y + 52.0f, panel.width, 16.0f),
						   rarity_label(rel->rarity), pal.text_muted);
		const std::string wrapped = wrap_utf8_text(resources, mono_font, rel->description,
												   panel.width - 36.0f, list.camera().scale);
		const labrador::RectangleF desc_clip(panel.x + 16.0f, panel.y + 82.0f, panel.width - 32.0f,
											 170.0f);
		const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
		list.set_clip_rect(world_rect_to_clip(desc_clip, list.camera(), list.viewport()));
		draw_ui_text(list, mono_font, wrapped,
					 labrador::Vector2F(panel.x + 18.0f, panel.y + 84.0f), pal.text);
		if (prev_clip.has_value())
		{
			list.set_clip_rect(*prev_clip);
		}
		else
		{
			list.clear_clip_rect();
		}
		FixedBuf<64> bonus_buf;
		if (rel->life_bonus != 0)
		{
			bonus_buf.push("Max HP ");
			if (rel->life_bonus > 0)
			{
				bonus_buf.push("+");
			}
			bonus_buf.push_int(rel->life_bonus);
		}
		if (rel->starting_hand_bonus != 0)
		{
			if (bonus_buf.len > 0u)
			{
				bonus_buf.push("  |  ");
			}
			bonus_buf.push("Start hand +");
			bonus_buf.push_int(rel->starting_hand_bonus);
		}
		if (bonus_buf.len > 0u)
		{
			draw_centered_text(
				list, resources, small_font,
				labrador::RectangleF(panel.x + 12.0f, panel.y + 260.0f, panel.width - 24.0f, 20.0f),
				bonus_buf.view(), pal.success);
		}
	}
	const labrador::RectangleF close_rect = offset_rect_y(modal_bottom_btn, my);
	draw_button(list, resources, mono_font, close_rect, "CLOSE", pal);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		draw_focus_ring(list, close_rect, pal, pulse);
	}
}

void SpireState::draw_run_finished_overlay(labrador::DrawList& list,
										   const labrador::RenderResources& resources,
										   const PaletteColours& pal, float eh) const
{
	const float my = std::floor(eh * 0.5f);
	const labrador::FontHandle title_font = this->session_->title_font;
	const labrador::FontHandle mono_font = this->session_->mono_font;
	const labrador::FontHandle small_font = this->session_->small_font;
	const labrador::Colour accent = this->run_.won ? pal.success : pal.danger;

	list.draw_rect(labrador::RectangleF(0.0f, 50.0f, logical_width, this->view_height_ - 50.0f),
				   labrador::Colour::black.premultiplied(0.80f));
	const labrador::RectangleF panel = offset_rect_y(modal_panel_rect, my);
	draw_panel(list, panel, accent, pal.panel, 2.0f);
	draw_centered_text(list, resources, title_font,
					   labrador::RectangleF(panel.x, panel.y + 18.0f, panel.width, 26.0f),
					   this->run_.won ? "SPIRE CLEARED!" : "RUN ENDED", accent);

	const float sy = panel.y + 68.0f;
	const std::array<std::string, 5> lines = {{
		"Floor Reached: " + std::to_string(this->run_.current_floor + 1) + "/" +
			std::to_string(this->run_.total_floors),
		"Relics Held: " + std::to_string(this->run_.relic_ids.size()),
		"Deck Size: " + std::to_string(this->run_.deck_cards.size()),
		"Gold Left: " + std::to_string(this->run_.spire_gold) + "G",
		"Lifetime Clears: " + std::to_string(this->session_->save.spire_clears),
	}};
	for (std::size_t i = 0; i < lines.size(); ++i)
	{
		draw_centered_text(list, resources, mono_font,
						   labrador::RectangleF(panel.x + 12.0f,
												sy + static_cast<float>(i) * 28.0f,
												panel.width - 24.0f, 22.0f),
						   lines[i], pal.text);
	}
	if (!this->last_unlock_summary_.newly_unlocked_ids.empty())
	{
		const std::string ach =
			std::to_string(this->last_unlock_summary_.newly_unlocked_ids.size()) +
			" achievement(s) unlocked!";
		draw_centered_text(list, resources, small_font,
						   labrador::RectangleF(panel.x + 12.0f, panel.y + 224.0f,
												panel.width - 24.0f, 20.0f),
						   ach, pal.accent);
	}

	const labrador::RectangleF new_btn(26.0f, 344.0f + my, 236.0f, 40.0f);
	const labrador::RectangleF hub_btn(26.0f, 392.0f + my, 236.0f, 40.0f);
	draw_button(list, resources, mono_font, new_btn, "NEW RUN", pal, true, false, true);
	draw_button(list, resources, mono_font, hub_btn, "HUB", pal);
	if (this->session_->last_ui_input().show_focus_ring())
	{
		const float pulse = this->session_->save.reduce_motion ? 0.0f : this->anim_time_;
		draw_focus_ring(list, (this->overlay_focus_ == 1u) ? hub_btn : new_btn, pal, pulse);
	}
}

void SpireState::draw(labrador::Renderer& renderer) const
{
	renderer.set_view_count(1);
	labrador::DrawList list = renderer.view(0);
	if (!list.valid())
	{
		return;
	}
	const labrador::RenderResources& resources = *this->session_->app->render_resources();
	const PaletteColours pal = this->session_->effective_palette();
	const labrador::FontHandle small_font = this->session_->small_font;
	const float eh = std::max(0.0f, this->view_height_ - logical_height);

	list.set_viewport(this->viewport_);
	list.set_camera(this->camera_);
	list.set_filter(labrador::TextureFilter::point);
	list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_), pal.bg);

	if (!this->has_run_)
	{
		this->draw_deck_picker(list, resources, pal, eh);
	}
	else
	{
		this->draw_top_hud(list, resources, pal);
		this->draw_spire_map(list, resources, pal, eh);
		switch (this->overlay_)
		{
		case OverlayMode::none:
			break;
		case OverlayMode::rest_camp:
			this->draw_rest_camp_overlay(list, resources, pal, eh);
			break;
		case OverlayMode::rest_trim:
			this->draw_rest_trim_overlay(list, resources, pal, eh);
			break;
		case OverlayMode::card_reward:
			this->draw_card_reward_overlay(list, resources, pal, eh);
			break;
		case OverlayMode::relic_reward:
			this->draw_relic_reward_overlay(list, resources, pal, eh);
			break;
		case OverlayMode::merchant:
			this->draw_merchant_overlay(list, resources, pal, eh);
			break;
		case OverlayMode::relic_inspect:
			this->draw_relic_inspect_overlay(list, resources, pal, eh);
			break;
		case OverlayMode::run_finished:
			this->draw_run_finished_overlay(list, resources, pal, eh);
			break;
		}
	}

	if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
	{
		const labrador::RectangleF toast = offset_rect_y(toast_rect, eh);
		const labrador::Colour col = this->toast_is_success_ ? pal.success : pal.accent;
		draw_panel(list, toast, col, pal.bg, 1.5f);
		draw_centered_text(list, resources, small_font, toast,
						   truncate_text(resources, small_font, this->toast_text_,
										 toast.width - 12.0f, list.camera().scale),
						   col);
	}
	this->session_->draw_status_banner(list, resources, this->view_height_);
}
} // namespace manaclub::game
