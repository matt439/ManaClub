#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/card_filter_sheet.h"
#include "game/game_session.h"
#include "game/ui_theme.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace manaclub::game
{
class CardGalleryState final : public labrador::State
{
public:
	explicit CardGalleryState(std::shared_ptr<GameSession> session);

	void init() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_activated() override;
	void on_deactivated() override;
	void on_window_size_changed(int width, int height) override;

private:
	enum class ViewMode : std::uint8_t
	{
		card,
		list,
	};

	void refresh_view();
	void set_ownership_filter(OwnershipFilter ownership);
	void set_view_mode(ViewMode mode);
	void open_filter_sheet();
	CardFilterSheetOptions filter_sheet_options() const noexcept;
	void rebuild_filtered_list();
	void refresh_collection_summary();
	void sync_pack_reload();
	bool has_detail_actions() const noexcept;
	void clamp_focus_zone() noexcept;
	std::string describe_focus() const;
	void announce_focus(bool assertive = false);
	void step_card(int delta);
	void step_list_page(int delta);
	void jump_list_to_page(std::size_t page);
	std::size_t list_page_count() const noexcept;
	std::size_t current_list_page() const noexcept;
	void sync_list_focus_from_pos() noexcept;
	void update_cached_card_text();
	void set_showing_back_face(bool show_back);
	void craft_current_card();
	void request_salvage_current_card();
	void confirm_salvage_current_card();
	void cancel_salvage_current_card() noexcept;
	void show_toast(std::string text, float duration = 2.0f);
	void update_foil_tilt(float dt, const PointerSnapshot& ptr);

	std::shared_ptr<GameSession> session_;
	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;

	ViewMode view_mode_ = ViewMode::card;
	CardFilterState filter_{};
	CardFilterSheet filter_sheet_;
	CardSearchIndex search_index_;
	std::vector<std::size_t> filtered_indices_;
	std::size_t filtered_pos_ = 0;
	std::size_t list_page_ = 0;
	std::size_t list_focus_row_ = 0;
	bool scrubbing_jump_bar_ = false;
	std::string current_card_id_;
	bool showing_back_face_ = false;
	std::uint64_t last_reload_gen_ = 0;
	bool last_large_text_mode_ = false;
	float last_wrap_scale_ = 1.0f;

	std::string pack_name_line_;
	std::string collection_line_;
	bool collection_complete_ = false;

	std::string counter_line_;
	std::string owned_badge_text_;
	bool current_is_land_ = false;
	int current_owned_count_ = 0;
	std::string wrapped_rules_;
	std::string wrapped_flavor_;

	bool confirm_salvage_open_ = false;
	int confirm_salvage_focus_ = 1; // 0 = SALVAGE, 1 = CANCEL
	std::string salvage_card_id_;
	std::string toast_text_;
	float toast_timer_ = 0.0f;

	std::size_t focus_zone_ =
		1; // 0 = filter/mode bar, 1 = card/list, 2 = bottom bar, 3 = craft/salvage bar
	std::size_t focus_col_ = 2; // bar: 0=ALL,1=OWN,2=MISS,3=FILT,4=LIST/CARD; bottom:
								// 0=PREV,1=BACK,2=NEXT; act: 0=CRAFT,1=SALVAGE
	float focus_pulse_ = 0.0f;
	labrador::Vector2F foil_tilt_ = labrador::Vector2F::zero;
};
} // namespace manaclub::game
