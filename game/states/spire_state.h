#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "rules/match.h"
#include "world/achievements.h"
#include "world/spire.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
struct PendingSpireDuel
{
	int node_index = -1;
	world::SpireNodeKind node_kind = world::SpireNodeKind::battle;
	world::SpireEncounterDef encounter;
	rules::MatchRuleOverrides rule_overrides{};
	std::vector<std::string> player_deck_cards;
	std::uint64_t seed = 0;
};

using SpireBattleLauncher =
	std::function<void(labrador::StateContext& ctx, const std::shared_ptr<GameSession>& session,
					   const PendingSpireDuel& request)>;

class SpireState final : public labrador::State
{
public:
	explicit SpireState(std::shared_ptr<GameSession> session);

	void init() override;
	void on_resume() override;
	void on_activated() override;
	void on_deactivated() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_window_size_changed(int width, int height) override;

	void set_battle_launcher(SpireBattleLauncher launcher);
	static void set_default_battle_launcher(SpireBattleLauncher launcher);

	const std::optional<PendingSpireDuel>& pending_spire_duel() const noexcept
	{
		return this->pending_duel_;
	}
	std::optional<PendingSpireDuel> take_pending_spire_duel() noexcept;

	const world::SpireRunState& current_run() const noexcept
	{
		return this->run_;
	}
	bool has_active_run() const noexcept
	{
		return this->has_run_;
	}

	// Applies a finished Spire duel result directly to the isolated sidecar
	// `spire_run_<pack_id>.json` so SpireState::on_resume() seamlessly opens
	// the battle reward screen or run-finished summary.
	static bool handle_pending_battle_result(GameSession& session, bool won, int ending_player_hp,
											 bool* out_run_finished = nullptr,
											 bool* out_run_cleared = nullptr);

private:
	struct DeckChoice
	{
		std::string label;
		std::string subtitle;
		std::vector<std::string> cards;
	};

	enum class OverlayMode : std::uint8_t
	{
		none,
		rest_camp,
		rest_trim,
		card_reward,
		relic_reward,
		merchant,
		relic_inspect,
		run_finished,
	};

	void refresh_view();
	void load_or_reset_state();
	void rebuild_deck_choices();
	void sync_overlay_from_run();
	void finalize_finished_run_if_needed();
	void persist_run() const;
	void start_new_run_with_deck(std::size_t choice_index);
	void abandon_active_run();
	void enter_node(int node_index);
	void launch_battle_for_node(int node_index);

	const std::vector<world::SpireRelicDef>& active_relic_pool() const noexcept;
	const std::vector<world::SpireEncounterDef>& active_encounter_pool() const;

	void show_toast(std::string message, bool is_success = true);
	void announce_status() const;

	std::size_t total_deck_pages() const noexcept;
	std::size_t total_trim_pages() const noexcept;

	void handle_deck_picker_input(const PointerSnapshot& ptr, bool tap_released,
								  const UiInputSnapshot& ui, float eh);
	void handle_map_input(const PointerSnapshot& ptr, bool tap_released, const UiInputSnapshot& ui,
						  float eh);
	void handle_relic_strip_tap(const labrador::Vector2F& pos);
	void handle_overlay_input(const PointerSnapshot& ptr, bool tap_released,
							  const UiInputSnapshot& ui, float eh);

	void draw_top_hud(labrador::DrawList& list, const labrador::RenderResources& resources,
					  const PaletteColours& pal) const;
	void draw_deck_picker(labrador::DrawList& list, const labrador::RenderResources& resources,
						  const PaletteColours& pal, float eh) const;
	void draw_spire_map(labrador::DrawList& list, const labrador::RenderResources& resources,
						const PaletteColours& pal, float eh) const;
	void draw_rest_camp_overlay(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								const PaletteColours& pal, float eh) const;
	void draw_rest_trim_overlay(labrador::DrawList& list,
								const labrador::RenderResources& resources,
								const PaletteColours& pal, float eh) const;
	void draw_card_reward_overlay(labrador::DrawList& list,
								  const labrador::RenderResources& resources,
								  const PaletteColours& pal, float eh) const;
	void draw_relic_reward_overlay(labrador::DrawList& list,
								   const labrador::RenderResources& resources,
								   const PaletteColours& pal, float eh) const;
	void draw_merchant_overlay(labrador::DrawList& list, const labrador::RenderResources& resources,
							   const PaletteColours& pal, float eh) const;
	void draw_relic_inspect_overlay(labrador::DrawList& list,
									const labrador::RenderResources& resources,
									const PaletteColours& pal, float eh) const;
	void draw_run_finished_overlay(labrador::DrawList& list,
								   const labrador::RenderResources& resources,
								   const PaletteColours& pal, float eh) const;

	std::shared_ptr<GameSession> session_;
	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;

	world::SpireRunState run_;
	std::vector<world::SpireEncounterDef> fallback_encounters_;
	bool has_run_ = false;
	bool progress_recorded_ = false;
	bool abandon_confirm_ = false;
	world::AchievementUnlockSummary last_unlock_summary_;

	OverlayMode overlay_ = OverlayMode::none;
	std::string inspect_relic_id_;
	std::vector<DeckChoice> deck_choices_;
	std::size_t deck_page_ = 0;
	std::size_t selected_deck_ = 0;
	std::size_t trim_page_ = 0;
	std::size_t map_focus_pos_ = 0;
	std::size_t overlay_focus_ = 0;

	std::optional<PendingSpireDuel> pending_duel_;
	SpireBattleLauncher battle_launcher_;

	std::string toast_text_;
	float toast_timer_ = 0.0f;
	bool toast_is_success_ = true;
	float anim_time_ = 0.0f;
	std::uint64_t last_reload_generation_ = 0;
};
} // namespace manaclub::game
