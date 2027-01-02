#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/card_renderer.h"
#include "game/duel_modals.h"
#include "game/duel_target_flow.h"
#include "game/duel_view_model.h"
#include "game/game_session.h"
#include "game/replay_io.h"
#include "game/ui_theme.h"
#include "rules/catalog.h"
#include "rules/coach.h"
#include "rules/match.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
class ReplayState final : public labrador::State
{
public:
	using WhatIfLaunchCallback = std::function<void(
		const rules::MatchState& state, const ReplayMetadata& meta, std::size_t command_index)>;

	static constexpr std::size_t checkpoint_interval = 16u;

	// Browser mode: lists saved replays for session->pack.id with Load & Delete (confirm guard).
	explicit ReplayState(std::shared_ptr<GameSession> session,
						 WhatIfLaunchCallback on_what_if = {});

	// Viewer mode: loads replay_id via load_replay_envelope(session->pack, replay_id).
	ReplayState(std::shared_ptr<GameSession> session, std::string replay_id,
				WhatIfLaunchCallback on_what_if = {});

	// Viewer mode: accepts an already-loaded ReplayEnvelope directly.
	ReplayState(std::shared_ptr<GameSession> session, ReplayEnvelope envelope,
				WhatIfLaunchCallback on_what_if = {});

	void set_what_if_callback(WhatIfLaunchCallback cb)
	{
		this->on_what_if_ = std::move(cb);
	}

	// Optional global handoff hook so Wave 3 integration can bind
	// DuelState::set_pending_what_if_match(...) without circular includes.
	static void set_default_what_if_callback(WhatIfLaunchCallback cb);
	static const WhatIfLaunchCallback& default_what_if_callback() noexcept;

	void init() override;
	void on_resume() override;
	void on_activated() override;
	void on_deactivated() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_window_size_changed(int width, int height) override;

	bool is_browser_mode() const noexcept
	{
		return this->mode_ == Mode::browser;
	}
	std::size_t current_command_index() const noexcept
	{
		return this->current_cmd_;
	}
	std::size_t total_commands() const noexcept
	{
		return this->max_reachable_cmd_;
	}
	std::size_t checkpoint_count() const noexcept
	{
		return this->checkpoints_.size();
	}

private:
	enum class Mode : std::uint8_t
	{
		browser,
		viewer,
	};

	void refresh_view();
	void reload_browser_list();
	bool open_replay_by_id(const std::string& replay_id);
	bool load_envelope(ReplayEnvelope envelope);
	void build_checkpoints();
	void seek_to(std::size_t target_cmd);
	void step_command(int delta);
	void toggle_playback();
	void toggle_coach_drawer();
	void ensure_coach_analysis();
	void trigger_what_if();
	void return_to_browser_or_pop();
	void refresh_view_cache();
	void open_inspector_for(const std::string& card_id, int perm_id = -1);
	void close_inspector();
	void update_browser(float dt, const PointerSnapshot& ptr, const UiInputSnapshot& ui,
						const labrador::Keyboard& kb);
	void update_viewer(float dt, const PointerSnapshot& ptr, const UiInputSnapshot& ui,
					   const labrador::Keyboard& kb);
	void draw_browser(labrador::DrawList& list, const labrador::RenderResources& resources,
					  float eh) const;
	void draw_viewer(labrador::DrawList& list, const labrador::RenderResources& resources,
					 float eh) const;
	void draw_coach_drawer(labrador::DrawList& list, const labrador::RenderResources& resources,
						   float eh) const;
	void draw_delete_confirm(labrador::DrawList& list, const labrador::RenderResources& resources,
							 float eh) const;
	std::size_t browser_total_pages() const noexcept;
	labrador::RectangleF dock_hand_rect(const labrador::RectangleF& raw_rect,
										const DuelLayoutRects& layout, float dock_y) const noexcept;
	labrador::Colour blunder_colour(const std::string& category,
									const PaletteColours& pal) const noexcept;

	std::shared_ptr<GameSession> session_;
	WhatIfLaunchCallback on_what_if_;
	Mode mode_ = Mode::browser;
	bool opened_directly_in_viewer_ = false;
	std::string pending_replay_id_;
	bool has_pending_envelope_ = false;
	ReplayEnvelope pending_envelope_{};

	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;
	float anim_time_ = 0.0f;
	std::uint64_t last_reload_gen_ = 0;
	bool last_large_text_mode_ = false;

	// Browser state
	std::vector<ReplayMetadata> saved_replays_;
	std::size_t browser_page_ = 0;
	std::size_t browser_cursor_ = 0;
	std::optional<std::string> confirm_delete_id_;
	std::string confirm_delete_label_;
	int confirm_focus_btn_ = 0; // 0 = CANCEL, 1 = DELETE

	// Viewer state
	ReplayEnvelope envelope_{};
	rules::CardCatalog catalog_{};
	rules::MatchState initial_state_{};
	rules::MatchState current_match_{};
	std::vector<rules::MatchState> checkpoints_;
	std::size_t max_reachable_cmd_ = 0;
	std::size_t current_cmd_ = 0;
	std::string load_error_;

	bool playing_ = false;
	float playback_timer_ = 0.0f;
	float playback_interval_ = 0.55f;
	bool scrubbing_ = false;

	// Coach drawer (lazy analysis cached per replay)
	bool coach_open_ = false;
	bool coach_analyzed_ = false;
	std::vector<rules::BlunderMoment> blunders_;
	std::size_t coach_cursor_ = 0;

	// Reusable Duel view pipeline
	DuelTargetFlow empty_target_flow_{};
	DuelModalHost empty_modals_{};
	DuelViewCache view_cache_{};
	bool view_cache_dirty_ = true;
	mutable std::vector<CompactCreatureTileItem> scratch_slot_batch_;
	mutable std::vector<HandCardTileItem> scratch_hand_batch_;
	mutable std::vector<DeferredUiText> scratch_deferred_text_;

	// Inspector overlay
	std::optional<std::string> inspected_card_id_;
	int inspected_perm_id_ = -1;
	std::string wrapped_rules_;
	std::string wrapped_flavor_;
	float inspector_scroll_ = 0.0f;
};
} // namespace manaclub::game
