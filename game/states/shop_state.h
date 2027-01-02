#pragma once

#include "engine/core/state.h"
#include "engine/render/camera.h"
#include "engine/render/renderer.h"
#include "engine/render/viewport.h"
#include "game/game_session.h"
#include "game/ui_theme.h"
#include "rules/mana.h"
#include "world/campaign.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace manaclub::game
{
class ShopState final : public labrador::State
{
public:
	explicit ShopState(std::shared_ptr<GameSession> session);

	void init() override;
	void on_activated() override;
	void on_deactivated() override;
	void on_resume() override;
	void update(float dt) override;
	void draw(labrador::Renderer& renderer) const override;
	void on_window_size_changed(int width, int height) override;

private:
	enum class ShopTab : std::uint8_t
	{
		packs,
		singles,
		cosmetics,
	};

	enum class CosmeticFilter : std::uint8_t
	{
		all,
		playmat,
		card_back,
		avatar,
		foil,
		booster,
	};

	enum class CosmeticShopItemKind : std::uint8_t
	{
		cosmetic_def,
		foil_upgrade,
		late_booster,
	};

	struct CosmeticShopItem
	{
		CosmeticShopItemKind kind = CosmeticShopItemKind::cosmetic_def;
		std::size_t source_index = 0;
	};

	void refresh_view();
	void sync_hot_reload();
	void clamp_all_pages() noexcept;
	std::string describe_focus_item() const;
	void announce_focus() const;
	void set_tab(ShopTab tab);
	void cycle_tab(int delta);
	void set_booster_qty(int qty);
	void set_color_filter(std::optional<rules::ManaColor> color);
	void toggle_missing_filter();
	void set_cosmetic_filter(CosmeticFilter filter);
	void rebuild_filtered_singles();
	void rebuild_cosmetic_items();
	void rebuild_deals();
	void clamp_deal_page() noexcept;
	void step_deal_page(int delta);
	std::size_t deal_page_count() const noexcept;
	std::size_t items_per_page() const noexcept;
	std::size_t total_pages() const noexcept;
	std::size_t& active_page_ref() noexcept;
	std::size_t active_page() const noexcept;
	void clamp_page() noexcept;
	void step_page(int delta);
	void open_free_bonus_booster();
	void open_all_bonus_boosters();
	void buy_deal(std::size_t slot_index);
	void reroll_deals();
	void buy_booster(std::size_t booster_index, std::optional<int> qty_override = std::nullopt);
	void buy_single(std::size_t pack_card_index);
	void craft_single(std::size_t pack_card_index);
	void request_salvage_single(std::size_t pack_card_index);
	void confirm_salvage_single();
	void cancel_salvage_single() noexcept;
	void salvage_surplus();
	void activate_cosmetic_item(std::size_t item_index);
	void open_inspector(std::size_t pack_card_index);
	void rewrap_inspector_text();
	void clamp_inspector_scroll();
	void close_inspector() noexcept;
	void show_toast(std::string message, bool is_success = false);

	void draw_packs_tab(labrador::DrawList& list, const labrador::RenderResources& resources,
						const PaletteColours& palette, std::size_t safe_page) const;
	void draw_singles_tab(labrador::DrawList& list, const labrador::RenderResources& resources,
						  const PaletteColours& palette, std::size_t safe_page) const;
	void draw_cosmetics_tab(labrador::DrawList& list, const labrador::RenderResources& resources,
							const PaletteColours& palette, std::size_t safe_page) const;

	std::shared_ptr<GameSession> session_;
	labrador::Viewport viewport_;
	labrador::Camera camera_ = labrador::Camera::default_camera;
	float view_height_ = logical_height;
	PointerTracker pointer_;

	ShopTab tab_ = ShopTab::packs;
	int booster_qty_ = 1;
	std::optional<rules::ManaColor> color_filter_;
	bool missing_only_ = false;
	CosmeticFilter cosmetic_filter_ = CosmeticFilter::all;

	std::vector<world::ShopDeal> deals_;
	std::size_t deal_page_ = 0;
	std::vector<std::size_t> filtered_singles_;
	std::vector<CosmeticShopItem> cosmetic_items_;

	std::size_t packs_page_ = 0;
	std::size_t singles_page_ = 0;
	std::size_t cosmetics_page_ = 0;

	std::optional<std::size_t> inspected_card_index_;
	std::string inspected_wrapped_rules_;
	std::string inspected_wrapped_flavor_;
	float inspector_scroll_ = 0.0f;
	bool inspector_dragging_ = false;
	bool inspected_showing_back_ = false;
	bool last_large_text_mode_ = false;
	int inspector_action_focus_ = 3; // 0 = BUY, 1 = CRAFT, 2 = SALVAGE, 3 = CLOSE

	std::optional<std::size_t> pending_salvage_card_index_;
	int salvage_confirm_focus_ = 1; // 0 = SALVAGE, 1 = CANCEL

	float pulse_time_ = 0.0f;
	std::size_t focus_index_ = 0;
	std::uint64_t seen_reload_generation_ = 0;
	std::string toast_text_;
	float toast_timer_ = 0.0f;
	bool toast_is_success_ = false;
};
} // namespace manaclub::game
