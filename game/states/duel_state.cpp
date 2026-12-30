#include "game/states/duel_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/card_renderer.h"
#include "rules/ai.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace manaclub::game
{
	namespace
	{
		constexpr int human_player = 0;
		constexpr int ai_player = 1;
		constexpr int visible_creatures_per_row = 5;
		constexpr int visible_hand_cards = 5;
		constexpr float ai_step_delay = 0.45f;
		constexpr float auto_pass_delay = 0.14f;

		// Layout rectangles (288x512 portrait).
		const labrador::RectangleF opp_life_rect(6.0f, 5.0f, 40.0f, 22.0f);
		const labrador::RectangleF menu_btn_rect(236.0f, 5.0f, 46.0f, 20.0f);
		const labrador::RectangleF stack_badge_rect(222.0f, 132.0f, 60.0f, 26.0f);
		const labrador::RectangleF player_life_rect(6.0f, 286.0f, 42.0f, 20.0f);

		const labrador::RectangleF opp_scroll_left(2.0f, 68.0f, 14.0f, 38.0f);
		const labrador::RectangleF opp_scroll_right(272.0f, 68.0f, 14.0f, 38.0f);
		const labrador::RectangleF plr_scroll_left(2.0f, 184.0f, 14.0f, 38.0f);
		const labrador::RectangleF plr_scroll_right(272.0f, 184.0f, 14.0f, 38.0f);

		const labrador::RectangleF hand_scroll_left(2.0f, 356.0f, 14.0f, 54.0f);
		const labrador::RectangleF hand_scroll_right(272.0f, 356.0f, 14.0f, 54.0f);
		const labrador::RectangleF undo_tap_rect(234.0f, 250.0f, 48.0f, 26.0f);

		// Bottom one-thumb action bar (y=452..512).
		const labrador::RectangleF left_action_btn(6.0f, 462.0f, 68.0f, 38.0f);
		const labrador::RectangleF mid_action_btn(78.0f, 462.0f, 54.0f, 38.0f);
		const labrador::RectangleF ctrl_btn(138.0f, 462.0f, 48.0f, 38.0f);
		const labrador::RectangleF primary_btn(190.0f, 458.0f, 92.0f, 44.0f);

		// Mulligan overlay buttons.
		const labrador::RectangleF mull_keep_btn(30.0f, 388.0f, 108.0f, 38.0f);
		const labrador::RectangleF mull_redraw_btn(150.0f, 388.0f, 108.0f, 38.0f);

		// Menu overlay buttons.
		const labrador::RectangleF menu_resume_btn(64.0f, 198.0f, 160.0f, 34.0f);
		const labrador::RectangleF menu_restart_btn(64.0f, 240.0f, 160.0f, 34.0f);
		const labrador::RectangleF menu_concede_btn(64.0f, 282.0f, 160.0f, 34.0f);

		// Result overlay buttons.
		const labrador::RectangleF res_rematch_btn(34.0f, 326.0f, 104.0f, 38.0f);
		const labrador::RectangleF res_hall_btn(150.0f, 326.0f, 104.0f, 38.0f);

		bool contains_id(const std::vector<int>& ids, int id) noexcept
		{
			return std::find(ids.begin(), ids.end(), id) != ids.end();
		}

		const char* phase_short_label(rules::Phase phase) noexcept
		{
			switch (phase)
			{
			case rules::Phase::mulligan: return "MULL";
			case rules::Phase::untap: return "UNTAP";
			case rules::Phase::draw: return "DRAW";
			case rules::Phase::main_1: return "M1";
			case rules::Phase::combat_attackers: return "ATK";
			case rules::Phase::combat_blockers: return "BLK";
			case rules::Phase::combat_first_strike_damage: return "1ST";
			case rules::Phase::combat_damage: return "DMG";
			case rules::Phase::main_2: return "M2";
			case rules::Phase::end: return "END";
			case rules::Phase::cleanup: return "CLN";
			}
			return "";
		}
	}

	DuelState::DuelState(
		labrador::Application* app,
		const world::PackData* pack,
		PaletteColours palette,
		std::string player_deck_id,
		std::string club_id,
		world::NpcDef npc,
		std::uint64_t initial_seed,
		MatchCompleteCallback on_complete)
		: app_(app)
		, pack_(pack)
		, palette_(std::move(palette))
		, player_deck_id_(std::move(player_deck_id))
		, club_id_(std::move(club_id))
		, npc_(std::move(npc))
		, seed_(initial_seed)
		, on_complete_(std::move(on_complete))
		, catalog_(pack->cards)
	{
		if (const world::DeckDef* deck = world::find_deck(*this->pack_, this->player_deck_id_))
		{
			this->player_deck_name_ = deck->name;
		}
	}

	void DuelState::init()
	{
		labrador::RenderResources* resources = this->app_->render_resources();
		this->title_font_ = resources->resolve_sprite_font("ui_title");
		this->mono_font_ = resources->resolve_sprite_font("ui_mono");
		this->small_font_ = resources->resolve_sprite_font("ui_small");
		this->refresh_view();
		this->start_match(this->seed_);
	}

	void DuelState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->app_->resolution_manager()->resolution_vec();
		this->viewport_ = labrador::Viewport(
			labrador::RectangleF(labrador::Vector2F::zero, resolution));
		this->camera_ = labrador::Camera::frame(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->viewport_);
	}

	void DuelState::start_match(std::uint64_t seed)
	{
		const world::DeckDef* p_deck = world::find_deck(*this->pack_, this->player_deck_id_);
		const world::DeckDef* npc_deck = world::find_deck(*this->pack_, this->npc_.deck_id);
		const std::vector<std::string> d0 = p_deck != nullptr ? world::expand_deck(*p_deck) : std::vector<std::string>{};
		const std::vector<std::string> d1 = npc_deck != nullptr ? world::expand_deck(*npc_deck) : std::vector<std::string>{};

		this->match_ = rules::create_match_with_mulligan(d0, d1, seed, human_player);
		this->selected_hand_index_.reset();
		this->targeting_hand_index_.reset();
		this->pending_attackers_.clear();
		this->pending_blocks_.clear();
		this->selected_blocker_id_ = -1;
		this->show_stack_popup_ = false;
		this->show_menu_overlay_ = false;
		this->close_inspector();
		this->hand_scroll_ = 0;
		this->opp_board_scroll_ = 0;
		this->player_board_scroll_ = 0;
		this->ai_timer_ = ai_step_delay;
		this->auto_pass_timer_ = auto_pass_delay;
		this->last_player_life_ = this->match_.players[human_player].life;
		this->last_opp_life_ = this->match_.players[ai_player].life;
		this->player_life_flash_ = 0.0f;
		this->opp_life_flash_ = 0.0f;
		this->perm_flashes_.clear();
		this->result_recorded_ = false;
		this->last_reward_ = {};
		this->show_toast("Keep or Mulligan", 2.0f);
	}

	void DuelState::show_toast(const std::string& text, float duration)
	{
		this->toast_text_ = text;
		this->toast_timer_ = duration;
	}

	void DuelState::check_match_finished()
	{
		if (this->result_recorded_ || !rules::match_over(this->match_))
		{
			return;
		}
		this->result_recorded_ = true;
		int outcome = 0;
		if (this->match_.winner.has_value())
		{
			outcome = (*this->match_.winner == human_player) ? 1 : -1;
		}
		if (this->on_complete_)
		{
			this->last_reward_ = this->on_complete_(outcome);
		}
		this->targeting_hand_index_.reset();
		this->selected_hand_index_.reset();
		this->show_stack_popup_ = false;
		this->show_menu_overlay_ = false;
	}

	void DuelState::open_inspector(const std::string& card_id, int perm_id)
	{
		const rules::CardDef* def = this->catalog_.find(card_id);
		if (def == nullptr)
		{
			return;
		}
		const labrador::RenderResources* resources = this->app_->render_resources();
		this->inspected_card_id_ = card_id;
		this->inspected_perm_id_ = perm_id;
		this->inspected_wrapped_rules_ = resources->wrap_text(this->mono_font_, def->rules_text, 218.0f);
		this->inspected_wrapped_flavor_ = resources->wrap_text(this->small_font_, def->flavor_text, 218.0f);
	}

	void DuelState::close_inspector()
	{
		this->inspected_card_id_.reset();
		this->inspected_perm_id_ = -1;
		this->inspected_wrapped_rules_.clear();
		this->inspected_wrapped_flavor_.clear();
	}

	std::vector<DuelState::CardLayoutItem> DuelState::compute_hand_layout() const
	{
		std::vector<CardLayoutItem> items;
		const auto& hand = this->match_.players[human_player].hand;
		if (hand.empty())
		{
			return items;
		}
		const int max_scroll = std::max(0, static_cast<int>(hand.size()) - visible_hand_cards);
		const int start = std::clamp(this->hand_scroll_, 0, max_scroll);
		const int count = std::min(visible_hand_cards, static_cast<int>(hand.size()) - start);
		constexpr float card_w = 48.0f;
		constexpr float card_h = 92.0f;
		constexpr float gap = 3.0f;
		const float total_w = static_cast<float>(count) * card_w + static_cast<float>(count - 1) * gap;
		const float base_x = std::floor((logical_width - total_w) * 0.5f);

		for (int i = 0; i < count; ++i)
		{
			const std::size_t hand_idx = static_cast<std::size_t>(start + i);
			const bool is_selected = this->selected_hand_index_.has_value() &&
				*this->selected_hand_index_ == hand_idx;
			const float y = is_selected ? 334.0f : 344.0f;
			items.push_back(CardLayoutItem{
				hand_idx,
				labrador::RectangleF(base_x + static_cast<float>(i) * (card_w + gap), y, card_w, card_h),
			});
		}
		return items;
	}

	std::vector<DuelState::PermLayoutItem> DuelState::compute_creature_layout(
		int controller,
		float y) const
	{
		std::vector<int> ids;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			if (def != nullptr && def->type == rules::CardType::creature)
			{
				ids.push_back(perm.instance_id);
			}
		}

		std::vector<PermLayoutItem> items;
		if (ids.empty())
		{
			return items;
		}
		const int scroll = (controller == human_player) ? this->player_board_scroll_ : this->opp_board_scroll_;
		const int max_scroll = std::max(0, static_cast<int>(ids.size()) - visible_creatures_per_row);
		const int start = std::clamp(scroll, 0, max_scroll);
		const int count = std::min(visible_creatures_per_row, static_cast<int>(ids.size()) - start);
		constexpr float tile_w = 46.0f;
		constexpr float tile_h = 62.0f;
		constexpr float gap = 4.0f;
		const float total_w = static_cast<float>(count) * tile_w + static_cast<float>(count - 1) * gap;
		const float base_x = std::floor((logical_width - total_w) * 0.5f);

		for (int i = 0; i < count; ++i)
		{
			items.push_back(PermLayoutItem{
				ids[static_cast<std::size_t>(start + i)],
				labrador::RectangleF(base_x + static_cast<float>(i) * (tile_w + gap), y, tile_w, tile_h),
			});
		}
		return items;
	}

	std::vector<int> DuelState::current_auto_tap_preview() const
	{
		if (!this->selected_hand_index_.has_value())
		{
			return {};
		}
		const auto& hand = this->match_.players[human_player].hand;
		if (*this->selected_hand_index_ >= hand.size())
		{
			return {};
		}
		const rules::CardDef* def = this->catalog_.find(hand[*this->selected_hand_index_]);
		if (def == nullptr || def->type == rules::CardType::land)
		{
			return {};
		}
		if (!rules::can_cast_card(this->match_, this->catalog_, human_player, *this->selected_hand_index_))
		{
			return {};
		}
		const auto plan = rules::plan_auto_tap(this->match_, this->catalog_, human_player, def->cost);
		return plan.has_value() ? *plan : std::vector<int>{};
	}

	std::vector<DuelState::LandBadgeLayout> DuelState::compute_land_badges(
		int controller,
		float y) const
	{
		std::array<int, rules::mana_color_count> total{};
		std::array<int, rules::mana_color_count> untapped{};
		std::array<int, rules::mana_color_count> preview{};

		const std::vector<int> auto_preview = (controller == human_player)
			? this->current_auto_tap_preview()
			: std::vector<int>{};

		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			if (def != nullptr && def->type == rules::CardType::land && def->produces.has_value())
			{
				const std::size_t idx = rules::color_index(*def->produces);
				++total[idx];
				if (!perm.tapped)
				{
					++untapped[idx];
				}
				if (contains_id(auto_preview, perm.instance_id))
				{
					++preview[idx];
				}
			}
		}

		std::vector<LandBadgeLayout> badges;
		const float badge_w = (controller == human_player) ? 34.0f : 26.0f;
		const float badge_h = (controller == human_player) ? 26.0f : 16.0f;
		float x = (controller == human_player) ? 6.0f : 104.0f;
		for (std::size_t c = 0; c < rules::mana_color_count; ++c)
		{
			if (total[c] <= 0)
			{
				continue;
			}
			badges.push_back(LandBadgeLayout{
				static_cast<rules::ManaColor>(c),
				labrador::RectangleF(x, y, badge_w, badge_h),
				total[c],
				untapped[c],
				preview[c],
			});
			x += badge_w + 3.0f;
		}
		return badges;
	}

	std::string DuelState::primary_button_label() const
	{
		if (rules::match_over(this->match_)) return "DONE";
		if (this->targeting_hand_index_.has_value()) return "CANCEL";
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == human_player)
		{
			return this->pending_attackers_.empty() ? "NO ATK" : "ATTACK";
		}
		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == human_player)
		{
			return this->pending_blocks_.empty() ? "NO BLK" : "BLOCK";
		}
		if (rules::needs_cleanup_discard(this->match_) &&
			this->match_.active_player == human_player)
		{
			return "DISCARD";
		}
		if (!this->match_.stack.empty()) return "RESOLVE";
		if (this->match_.phase == rules::Phase::end &&
			this->match_.active_player == human_player) return "END";
		return "PASS";
	}

	bool DuelState::primary_button_enabled() const
	{
		if (rules::match_over(this->match_)) return false;
		if (this->targeting_hand_index_.has_value()) return true;
		if (this->match_.phase == rules::Phase::mulligan) return false;
		if (rules::needs_attacker_declaration(this->match_))
		{
			return this->match_.active_player == human_player;
		}
		if (rules::needs_blocker_declaration(this->match_))
		{
			return (1 - this->match_.active_player) == human_player;
		}
		if (rules::needs_cleanup_discard(this->match_))
		{
			return this->match_.active_player == human_player &&
				this->selected_hand_index_.has_value();
		}
		return this->match_.priority_player == human_player;
	}

	void DuelState::try_play_or_begin_targeting(std::size_t hand_index)
	{
		auto& hand = this->match_.players[human_player].hand;
		if (hand_index >= hand.size())
		{
			return;
		}
		const rules::CardDef* def = this->catalog_.find(hand[hand_index]);
		if (def == nullptr)
		{
			return;
		}

		if (def->type == rules::CardType::land)
		{
			if (rules::play_land(this->match_, human_player, hand_index, *def))
			{
				this->show_toast("Played " + def->name);
				this->selected_hand_index_.reset();
			}
			else
			{
				this->show_toast("Can't play land now");
			}
			return;
		}

		if (!rules::can_cast_card(this->match_, this->catalog_, human_player, hand_index))
		{
			this->show_toast("Can't cast right now");
			return;
		}

		if (rules::effect_requires_target(def->effect.kind))
		{
			this->targeting_hand_index_ = hand_index;
			this->show_toast(
				def->effect.kind == rules::EffectKind::deal_damage
					? "Tap creature or player"
					: "Tap target creature",
				3.0f);
			return;
		}

		if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_index, {}))
		{
			this->show_toast("Cast " + def->name);
			this->selected_hand_index_.reset();
			this->auto_pass_timer_ = auto_pass_delay;
		}
	}

	void DuelState::trigger_primary_action()
	{
		if (this->targeting_hand_index_.has_value())
		{
			this->targeting_hand_index_.reset();
			this->show_toast("Targeting cancelled");
			return;
		}

		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == human_player)
		{
			const std::size_t n = this->pending_attackers_.size();
			if (rules::declare_attackers(this->match_, this->catalog_, human_player, this->pending_attackers_))
			{
				this->show_toast(n == 0 ? "No attackers" : "Attacking with " + std::to_string(n));
				this->pending_attackers_.clear();
				this->auto_pass_timer_ = auto_pass_delay;
			}
			return;
		}

		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == human_player)
		{
			const std::size_t n = this->pending_blocks_.size();
			if (rules::declare_blockers(this->match_, this->catalog_, human_player, this->pending_blocks_))
			{
				this->show_toast(n == 0 ? "No blockers" : "Assigned " + std::to_string(n) + " block(s)");
				this->pending_blocks_.clear();
				this->selected_blocker_id_ = -1;
				this->auto_pass_timer_ = auto_pass_delay;
			}
			return;
		}

		if (rules::needs_cleanup_discard(this->match_) &&
			this->match_.active_player == human_player &&
			this->selected_hand_index_.has_value())
		{
			if (rules::discard_card(this->match_, this->catalog_, human_player, *this->selected_hand_index_))
			{
				this->selected_hand_index_.reset();
				this->show_toast("Discarded card");
				this->check_match_finished();
			}
			return;
		}

		if (this->match_.priority_player == human_player)
		{
			rules::pass_priority(this->match_, this->catalog_, human_player);
			this->selected_hand_index_.reset();
			this->ai_timer_ = ai_step_delay;
			this->auto_pass_timer_ = auto_pass_delay;
			this->check_match_finished();
		}
	}

	void DuelState::handle_target_tap(const labrador::Vector2F& pos)
	{
		if (!this->targeting_hand_index_.has_value())
		{
			return;
		}
		const std::size_t hand_idx = *this->targeting_hand_index_;
		const auto& hand = this->match_.players[human_player].hand;
		if (hand_idx >= hand.size())
		{
			this->targeting_hand_index_.reset();
			return;
		}
		const rules::CardDef* def = this->catalog_.find(hand[hand_idx]);
		if (def == nullptr)
		{
			this->targeting_hand_index_.reset();
			return;
		}

		rules::Target chosen;
		if (contains(opp_life_rect, pos))
		{
			chosen = rules::Target{ rules::TargetKind::player, ai_player };
		}
		else if (contains(player_life_rect, pos))
		{
			chosen = rules::Target{ rules::TargetKind::player, human_player };
		}
		else
		{
			for (const PermLayoutItem& item : this->compute_creature_layout(ai_player, 58.0f))
			{
				if (contains(item.rect, pos))
				{
					chosen = rules::Target{ rules::TargetKind::permanent, item.instance_id };
					break;
				}
			}
			if (chosen.kind == rules::TargetKind::none)
			{
				for (const PermLayoutItem& item : this->compute_creature_layout(human_player, 174.0f))
				{
					if (contains(item.rect, pos))
					{
						chosen = rules::Target{ rules::TargetKind::permanent, item.instance_id };
						break;
					}
				}
			}
		}

		if (chosen.kind == rules::TargetKind::none)
		{
			this->targeting_hand_index_.reset();
			this->show_toast("Targeting cancelled");
			return;
		}

		if (!rules::is_valid_target(this->match_, this->catalog_, *def, chosen))
		{
			this->show_toast("Invalid target");
			return;
		}

		if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_idx, chosen))
		{
			this->show_toast("Cast " + def->name);
			if (chosen.kind == rules::TargetKind::permanent)
			{
				this->perm_flashes_.push_back(PermFlash{ chosen.id, 0.25f });
			}
			this->targeting_hand_index_.reset();
			this->selected_hand_index_.reset();
			this->auto_pass_timer_ = auto_pass_delay;
		}
	}

	void DuelState::handle_board_tap(const labrador::Vector2F& pos)
	{
		// Board scroll arrows
		if (contains(opp_scroll_left, pos))
		{
			this->opp_board_scroll_ = std::max(0, this->opp_board_scroll_ - 1);
			return;
		}
		if (contains(opp_scroll_right, pos))
		{
			++this->opp_board_scroll_;
			return;
		}
		if (contains(plr_scroll_left, pos))
		{
			this->player_board_scroll_ = std::max(0, this->player_board_scroll_ - 1);
			return;
		}
		if (contains(plr_scroll_right, pos))
		{
			++this->player_board_scroll_;
			return;
		}

		// Undo manual land taps
		if (!this->match_.players[human_player].manual_tapped_lands.empty() &&
			contains(undo_tap_rect, pos))
		{
			if (rules::undo_last_land_tap(this->match_, this->catalog_, human_player))
			{
				this->show_toast("Untapped land");
			}
			return;
		}

		// Manual land badge tapping
		for (const LandBadgeLayout& badge : this->compute_land_badges(human_player, 250.0f))
		{
			if (contains(badge.rect, pos))
			{
				for (const rules::Permanent& perm : this->match_.battlefield)
				{
					if (perm.controller == human_player && !perm.tapped)
					{
						const rules::CardDef* def = this->catalog_.find(perm.card_id);
						if (def != nullptr && def->type == rules::CardType::land &&
							def->produces == badge.color)
						{
							if (rules::tap_land_for_mana(this->match_, this->catalog_, human_player, perm.instance_id))
							{
								this->show_toast(std::string("Floated +") + rules::to_char(badge.color));
							}
							return;
						}
					}
				}
				this->show_toast("All lands of color tapped");
				return;
			}
		}

		// Player creature taps (declare attackers / pick blocker / inspect)
		for (const PermLayoutItem& item : this->compute_creature_layout(human_player, 174.0f))
		{
			if (!contains(item.rect, pos))
			{
				continue;
			}
			const rules::Permanent* perm = rules::find_permanent(this->match_, item.instance_id);
			if (perm == nullptr)
			{
				return;
			}
			if (rules::needs_attacker_declaration(this->match_) &&
				this->match_.active_player == human_player)
			{
				auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), perm->instance_id);
				if (it != this->pending_attackers_.end())
				{
					this->pending_attackers_.erase(it);
				}
				else if (rules::can_attack(this->match_, *perm, this->catalog_))
				{
					this->pending_attackers_.push_back(perm->instance_id);
				}
				else
				{
					this->show_toast("Creature can't attack");
				}
				return;
			}
			if (rules::needs_blocker_declaration(this->match_) &&
				(1 - this->match_.active_player) == human_player)
			{
				if (this->selected_blocker_id_ == perm->instance_id)
				{
					// Clear any existing block assignment for this blocker.
					this->pending_blocks_.erase(
						std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
							[id = perm->instance_id](const rules::BlockAssignment& b) { return b.blocker_id == id; }),
						this->pending_blocks_.end());
					this->selected_blocker_id_ = -1;
				}
				else
				{
					this->selected_blocker_id_ = perm->instance_id;
					this->show_toast("Tap attacker to block", 2.0f);
				}
				return;
			}
			this->open_inspector(perm->card_id, perm->instance_id);
			return;
		}

		// Opponent creature taps (assign block target / inspect)
		for (const PermLayoutItem& item : this->compute_creature_layout(ai_player, 58.0f))
		{
			if (!contains(item.rect, pos))
			{
				continue;
			}
			const rules::Permanent* atk = rules::find_permanent(this->match_, item.instance_id);
			if (atk == nullptr)
			{
				return;
			}
			if (rules::needs_blocker_declaration(this->match_) &&
				(1 - this->match_.active_player) == human_player &&
				this->selected_blocker_id_ >= 0)
			{
				const rules::Permanent* blk = rules::find_permanent(this->match_, this->selected_blocker_id_);
				if (blk != nullptr && rules::can_block(this->match_, *blk, *atk, this->catalog_))
				{
					this->pending_blocks_.erase(
						std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
							[id = blk->instance_id](const rules::BlockAssignment& b) { return b.blocker_id == id; }),
						this->pending_blocks_.end());
					this->pending_blocks_.push_back(rules::BlockAssignment{ blk->instance_id, atk->instance_id });
					this->selected_blocker_id_ = -1;
					this->show_toast("Block assigned");
				}
				else
				{
					this->show_toast("Illegal block");
				}
				return;
			}
			this->open_inspector(atk->card_id, atk->instance_id);
			return;
		}
	}

	void DuelState::handle_hand_tap(const labrador::Vector2F& pos)
	{
		if (contains(hand_scroll_left, pos))
		{
			this->hand_scroll_ = std::max(0, this->hand_scroll_ - 1);
			return;
		}
		if (contains(hand_scroll_right, pos))
		{
			const int max_s = std::max(0, static_cast<int>(this->match_.players[human_player].hand.size()) - visible_hand_cards);
			this->hand_scroll_ = std::min(max_s, this->hand_scroll_ + 1);
			return;
		}

		for (const CardLayoutItem& item : this->compute_hand_layout())
		{
			if (!contains(item.rect, pos))
			{
				continue;
			}
			if (this->selected_hand_index_.has_value() && *this->selected_hand_index_ == item.hand_index)
			{
				if (rules::needs_cleanup_discard(this->match_) &&
					this->match_.active_player == human_player)
				{
					this->trigger_primary_action();
				}
				else
				{
					this->try_play_or_begin_targeting(item.hand_index);
				}
			}
			else
			{
				this->selected_hand_index_ = item.hand_index;
			}
			return;
		}
	}

	void DuelState::handle_long_press(const labrador::Vector2F& pos)
	{
		for (const CardLayoutItem& item : this->compute_hand_layout())
		{
			if (contains(item.rect, pos))
			{
				this->open_inspector(this->match_.players[human_player].hand[item.hand_index]);
				return;
			}
		}
		for (const PermLayoutItem& item : this->compute_creature_layout(human_player, 174.0f))
		{
			if (contains(item.rect, pos))
			{
				if (const rules::Permanent* p = rules::find_permanent(this->match_, item.instance_id))
				{
					this->open_inspector(p->card_id, p->instance_id);
				}
				return;
			}
		}
		for (const PermLayoutItem& item : this->compute_creature_layout(ai_player, 58.0f))
		{
			if (contains(item.rect, pos))
			{
				if (const rules::Permanent* p = rules::find_permanent(this->match_, item.instance_id))
				{
					this->open_inspector(p->card_id, p->instance_id);
				}
				return;
			}
		}
	}

	void DuelState::handle_mulligan_tap(const labrador::Vector2F& pos)
	{
		auto& p0 = this->match_.players[human_player];
		if (!p0.mulligan_kept)
		{
			if (contains(mull_keep_btn, pos))
			{
				rules::keep_hand(this->match_, human_player);
				this->show_toast(p0.bottom_cards_needed > 0
					? "Bottom " + std::to_string(p0.bottom_cards_needed) + " card(s)"
					: "Waiting for opponent...");
				return;
			}
			if (contains(mull_redraw_btn, pos))
			{
				if (rules::mulligan_hand(this->match_, human_player))
				{
					this->show_toast("Mulligan #" + std::to_string(p0.mulligans_taken));
				}
				return;
			}
		}

		// Tap a card in the mulligan grid: bottom it if needed, else inspect.
		const int cols = 4;
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			const int row = static_cast<int>(i) / cols;
			const int col = static_cast<int>(i) % cols;
			const labrador::RectangleF card_rect(
				28.0f + static_cast<float>(col) * 58.0f,
				146.0f + static_cast<float>(row) * 102.0f,
				52.0f, 94.0f);
			if (contains(card_rect, pos))
			{
				if (p0.mulligan_kept && p0.bottom_cards_needed > 0)
				{
					rules::put_hand_card_on_bottom(this->match_, human_player, i);
					if (p0.bottom_cards_needed > 0)
					{
						this->show_toast("Bottom " + std::to_string(p0.bottom_cards_needed) + " more");
					}
					else
					{
						this->show_toast("Hand ready!");
					}
				}
				else
				{
					this->open_inspector(p0.hand[i]);
				}
				return;
			}
		}
	}

	void DuelState::handle_menu_tap(const labrador::Vector2F& pos)
	{
		if (contains(menu_resume_btn, pos))
		{
			this->show_menu_overlay_ = false;
			return;
		}
		if (contains(menu_restart_btn, pos))
		{
			++this->seed_;
			this->start_match(this->seed_);
			return;
		}
		if (contains(menu_concede_btn, pos))
		{
			this->show_menu_overlay_ = false;
			this->match_.winner = ai_player;
			this->check_match_finished();
		}
	}

	void DuelState::handle_result_tap(const labrador::Vector2F& pos)
	{
		if (contains(res_rematch_btn, pos))
		{
			++this->seed_;
			this->start_match(this->seed_);
			return;
		}
		if (contains(res_hall_btn, pos))
		{
			this->context()->pop();
		}
	}

	void DuelState::update(float dt)
	{
		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}
		this->player_life_flash_ = std::max(0.0f, this->player_life_flash_ - dt * 2.5f);
		this->opp_life_flash_ = std::max(0.0f, this->opp_life_flash_ - dt * 2.5f);
		for (std::size_t i = this->perm_flashes_.size(); i > 0; --i)
		{
			this->perm_flashes_[i - 1].timer -= dt;
			if (this->perm_flashes_[i - 1].timer <= 0.0f)
			{
				this->perm_flashes_.erase(this->perm_flashes_.begin() + static_cast<std::ptrdiff_t>(i - 1));
			}
		}

		// Detect life changes for hit flashes.
		if (this->match_.players[human_player].life != this->last_player_life_)
		{
			this->player_life_flash_ = 0.7f;
			this->last_player_life_ = this->match_.players[human_player].life;
		}
		if (this->match_.players[ai_player].life != this->last_opp_life_)
		{
			this->opp_life_flash_ = 0.7f;
			this->last_opp_life_ = this->match_.players[ai_player].life;
		}

		// Clamp selected hand index if hand shrank.
		if (this->selected_hand_index_.has_value() &&
			*this->selected_hand_index_ >= this->match_.players[human_player].hand.size())
		{
			this->selected_hand_index_.reset();
		}

		const labrador::Keyboard& keyboard = *this->app_->keyboard();
		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->app_->mouse(), *this->app_->touch(),
			this->camera_, this->viewport_);

		// Keyboard shortcuts
		if (keyboard.pressed(labrador::Key::escape))
		{
			if (this->inspected_card_id_.has_value())
			{
				this->close_inspector();
			}
			else if (this->show_stack_popup_)
			{
				this->show_stack_popup_ = false;
			}
			else if (this->targeting_hand_index_.has_value())
			{
				this->targeting_hand_index_.reset();
				this->show_toast("Targeting cancelled");
			}
			else if (!rules::match_over(this->match_))
			{
				this->show_menu_overlay_ = !this->show_menu_overlay_;
			}
			else
			{
				this->context()->pop();
				return;
			}
		}
		if (keyboard.pressed(labrador::Key::c))
		{
			this->full_control_ = !this->full_control_;
			this->show_toast(this->full_control_ ? "Full Control ON" : "Auto-Pass ON");
		}
		if (keyboard.pressed(labrador::Key::i) && this->selected_hand_index_.has_value())
		{
			this->open_inspector(this->match_.players[human_player].hand[*this->selected_hand_index_]);
		}
		if ((keyboard.pressed(labrador::Key::space) || keyboard.pressed(labrador::Key::enter)) &&
			!this->show_menu_overlay_ && !this->inspected_card_id_.has_value() &&
			!rules::match_over(this->match_) && this->match_.phase != rules::Phase::mulligan)
		{
			this->trigger_primary_action();
		}

		// Handle pointer input (highest overlay wins)
		if (this->inspected_card_id_.has_value())
		{
			if (ptr.tap_released)
			{
				this->close_inspector();
			}
		}
		else if (this->show_menu_overlay_)
		{
			if (ptr.tap_released)
			{
				this->handle_menu_tap(ptr.pos);
			}
		}
		else if (rules::match_over(this->match_))
		{
			if (ptr.tap_released)
			{
				this->handle_result_tap(ptr.pos);
			}
		}
		else if (this->show_stack_popup_)
		{
			if (ptr.tap_released)
			{
				this->show_stack_popup_ = false;
			}
		}
		else if (this->match_.phase == rules::Phase::mulligan)
		{
			if (ptr.tap_released)
			{
				this->handle_mulligan_tap(ptr.pos);
			}
		}
		else
		{
			if (ptr.long_pressed)
			{
				this->handle_long_press(ptr.pos);
			}
			else if (ptr.tap_released)
			{
				if (contains(menu_btn_rect, ptr.pos))
				{
					this->show_menu_overlay_ = true;
				}
				else if (!this->match_.stack.empty() && contains(stack_badge_rect, ptr.pos))
				{
					this->show_stack_popup_ = true;
				}
				else if (contains(ctrl_btn, ptr.pos))
				{
					this->full_control_ = !this->full_control_;
					this->show_toast(this->full_control_ ? "Full Control ON" : "Auto-Pass ON");
				}
				else if (contains(primary_btn, ptr.pos) && this->primary_button_enabled())
				{
					this->trigger_primary_action();
				}
				else if (contains(mid_action_btn, ptr.pos) && this->selected_hand_index_.has_value())
				{
					this->open_inspector(this->match_.players[human_player].hand[*this->selected_hand_index_]);
				}
				else if (contains(left_action_btn, ptr.pos))
				{
					if (rules::needs_attacker_declaration(this->match_) &&
						this->match_.active_player == human_player)
					{
						this->pending_attackers_.clear();
						for (const rules::Permanent& perm : this->match_.battlefield)
						{
							if (rules::can_attack(this->match_, perm, this->catalog_))
							{
								this->pending_attackers_.push_back(perm.instance_id);
							}
						}
						this->show_toast("All eligible selected");
					}
					else if (this->selected_hand_index_.has_value())
					{
						this->try_play_or_begin_targeting(*this->selected_hand_index_);
					}
				}
				else if (this->targeting_hand_index_.has_value())
				{
					this->handle_target_tap(ptr.pos);
				}
				else if (ptr.pos.y >= 306.0f && ptr.pos.y < 452.0f)
				{
					this->handle_hand_tap(ptr.pos);
				}
				else
				{
					this->handle_board_tap(ptr.pos);
				}
			}
		}

		if (this->show_menu_overlay_ || rules::match_over(this->match_))
		{
			return;
		}

		// AI stepping (pauses during inspector/menu)
		if (!this->inspected_card_id_.has_value() && !this->show_stack_popup_)
		{
			const bool ai_needs_mull =
				this->match_.phase == rules::Phase::mulligan &&
				(!this->match_.players[ai_player].mulligan_kept ||
					this->match_.players[ai_player].bottom_cards_needed > 0);
			const bool ai_needs_action =
				ai_needs_mull ||
				(rules::needs_attacker_declaration(this->match_) && this->match_.active_player == ai_player) ||
				(rules::needs_blocker_declaration(this->match_) && (1 - this->match_.active_player) == ai_player) ||
				(rules::needs_cleanup_discard(this->match_) && this->match_.active_player == ai_player) ||
				(this->match_.phase != rules::Phase::mulligan &&
					!rules::needs_attacker_declaration(this->match_) &&
					!rules::needs_blocker_declaration(this->match_) &&
					!rules::needs_cleanup_discard(this->match_) &&
					this->match_.priority_player == ai_player);

			if (ai_needs_action)
			{
				this->ai_timer_ -= dt;
				if (this->ai_timer_ <= 0.0f)
				{
					std::string summary;
					if (rules::step_ai(this->match_, this->catalog_, ai_player, &summary))
					{
						if (!summary.empty() && summary != "AI waits")
						{
							this->show_toast(summary, 1.4f);
						}
						this->check_match_finished();
					}
					this->ai_timer_ = ai_step_delay;
					this->auto_pass_timer_ = auto_pass_delay;
				}
			}
			else if (!this->targeting_hand_index_.has_value() &&
				rules::should_auto_pass(this->match_, this->catalog_, human_player, this->full_control_))
			{
				this->auto_pass_timer_ -= dt;
				if (this->auto_pass_timer_ <= 0.0f)
				{
					rules::pass_priority(this->match_, this->catalog_, human_player);
					this->ai_timer_ = ai_step_delay;
					this->auto_pass_timer_ = auto_pass_delay;
					this->check_match_finished();
				}
			}
		}
	}

	void DuelState::on_window_size_changed(int, int)
	{
		this->refresh_view();
	}

	void DuelState::draw(labrador::Renderer& renderer) const
	{
		renderer.set_view_count(1);
		labrador::DrawList list = renderer.view(0);
		if (!list.valid())
		{
			return;
		}
		const labrador::RenderResources& resources = *this->app_->render_resources();

		list.set_viewport(this->viewport_);
		list.set_camera(this->camera_);
		list.set_filter(labrador::TextureFilter::point);

		// Base background
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
			this->palette_.bg);

		// === Opponent Top Bar (y=0..48) ===
		draw_panel(list, labrador::RectangleF(0.0f, 0.0f, logical_width, 48.0f),
			this->palette_.border, this->palette_.panel, 1.5f);
		const labrador::Colour opp_life_col = this->targeting_hand_index_.has_value()
			? this->palette_.accent
			: (this->opp_life_flash_ > 0.05f ? this->palette_.danger : this->palette_.border);
		draw_panel(list, opp_life_rect, opp_life_col, this->palette_.bg, 1.5f);
		draw_centered_text(list, resources, this->mono_font_, opp_life_rect,
			std::to_string(this->match_.players[ai_player].life), this->palette_.accent);
		list.draw_text(this->mono_font_,
			truncate_text(resources, this->mono_font_, this->npc_.name, 96.0f),
			labrador::Vector2F(52.0f, 6.0f), this->palette_.text);
		const auto& p1 = this->match_.players[ai_player];
		const std::string opp_counts =
			"H:" + std::to_string(p1.hand.size()) +
			" L:" + std::to_string(p1.library.size()) +
			" G:" + std::to_string(p1.graveyard.size());
		list.draw_text(this->small_font_, opp_counts,
			labrador::Vector2F(150.0f, 8.0f), this->palette_.text_muted);
		draw_button(list, resources, this->small_font_, menu_btn_rect, "MENU", this->palette_);

		// Opponent grouped land badges
		for (const LandBadgeLayout& badge : this->compute_land_badges(ai_player, 28.0f))
		{
			const labrador::Colour col = this->palette_.mana_colors[rules::color_index(badge.color)];
			draw_panel(list, badge.rect, col, this->palette_.bg, 1.0f);
			draw_centered_text(list, resources, this->small_font_, badge.rect,
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total), col);
		}

		// === Opponent Creature Row (y=50..126) ===
		const auto opp_layout = this->compute_creature_layout(ai_player, 58.0f);
		const auto plr_layout = this->compute_creature_layout(human_player, 174.0f);
		auto flash_for = [this](int id) -> float
		{
			for (const PermFlash& f : this->perm_flashes_)
			{
				if (f.instance_id == id) return std::min(0.65f, f.timer * 2.5f);
			}
			return 0.0f;
		};

		for (const PermLayoutItem& item : opp_layout)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, item.instance_id);
			const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
			if (perm == nullptr || def == nullptr) continue;

			TileHighlight hl = TileHighlight::normal;
			if (this->targeting_hand_index_.has_value())
			{
				const auto& hand = this->match_.players[human_player].hand;
				if (*this->targeting_hand_index_ < hand.size())
				{
					const rules::CardDef* sp = this->catalog_.find(hand[*this->targeting_hand_index_]);
					if (sp != nullptr && rules::is_valid_target(this->match_, this->catalog_, *sp,
						rules::Target{ rules::TargetKind::permanent, perm->instance_id }))
					{
						hl = TileHighlight::target;
					}
				}
			}
			else if (contains_id(this->match_.combat.attackers, perm->instance_id))
			{
				hl = TileHighlight::attacking;
			}
			draw_compact_creature_tile(list, resources, this->small_font_, item.rect,
				*perm, *def, this->palette_, hl, flash_for(perm->instance_id));
		}

		// === Center Phase Bar (y=128..162) ===
		draw_panel(list, labrador::RectangleF(0.0f, 128.0f, logical_width, 34.0f),
			this->palette_.border, this->palette_.panel_alt, 1.5f);
		const std::string turn_hdr =
			"T" + std::to_string(this->match_.turn_number) + " " +
			(this->match_.active_player == human_player ? "YOU" : "OPP") + " " +
			phase_short_label(this->match_.phase);
		list.draw_text(this->mono_font_, turn_hdr,
			labrador::Vector2F(8.0f, 132.0f), this->palette_.accent);
		const std::string status_line = (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
			? this->toast_text_
			: (this->match_.priority_player == human_player ? "Your priority" : "Opponent thinking...");
		list.draw_text(this->small_font_,
			truncate_text(resources, this->small_font_, status_line, 206.0f),
			labrador::Vector2F(8.0f, 148.0f), this->palette_.text);

		if (!this->match_.stack.empty())
		{
			draw_button(list, resources, this->small_font_, stack_badge_rect,
				"STACK:" + std::to_string(this->match_.stack.size()),
				this->palette_, true, true, true);
		}

		// === Player Creature Row (y=164..242) ===
		for (const PermLayoutItem& item : plr_layout)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, item.instance_id);
			const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
			if (perm == nullptr || def == nullptr) continue;

			TileHighlight hl = TileHighlight::normal;
			if (this->targeting_hand_index_.has_value())
			{
				const auto& hand = this->match_.players[human_player].hand;
				if (*this->targeting_hand_index_ < hand.size())
				{
					const rules::CardDef* sp = this->catalog_.find(hand[*this->targeting_hand_index_]);
					if (sp != nullptr && rules::is_valid_target(this->match_, this->catalog_, *sp,
						rules::Target{ rules::TargetKind::permanent, perm->instance_id }))
					{
						hl = TileHighlight::target;
					}
				}
			}
			else if (this->selected_blocker_id_ == perm->instance_id)
			{
				hl = TileHighlight::selected;
			}
			else if (contains_id(this->pending_attackers_, perm->instance_id) ||
				contains_id(this->match_.combat.attackers, perm->instance_id))
			{
				hl = TileHighlight::attacking;
			}
			else if (rules::needs_attacker_declaration(this->match_) &&
				this->match_.active_player == human_player &&
				rules::can_attack(this->match_, *perm, this->catalog_))
			{
				hl = TileHighlight::playable;
			}
			else
			{
				for (const auto& b : this->pending_blocks_)
				{
					if (b.blocker_id == perm->instance_id) hl = TileHighlight::blocking;
				}
				for (const auto& b : this->match_.combat.blocks)
				{
					if (b.blocker_id == perm->instance_id) hl = TileHighlight::blocking;
				}
			}
			draw_compact_creature_tile(list, resources, this->small_font_, item.rect,
				*perm, *def, this->palette_, hl, flash_for(perm->instance_id));
		}

		// Pixel attack / block arrows across center bar.
		auto find_rect = [](const std::vector<PermLayoutItem>& layout, int id) -> std::optional<labrador::RectangleF>
		{
			for (const auto& item : layout)
			{
				if (item.instance_id == id) return item.rect;
			}
			return std::nullopt;
		};

		const auto& active_blocks = this->pending_blocks_.empty()
			? this->match_.combat.blocks
			: this->pending_blocks_;
		for (const auto& b : active_blocks)
		{
			const auto br = find_rect(plr_layout, b.blocker_id);
			const auto ar = find_rect(opp_layout, b.attacker_id);
			if (br.has_value() && ar.has_value())
			{
				draw_pixel_arrow(list,
					labrador::Vector2F(br->x + br->width * 0.5f, br->y),
					labrador::Vector2F(ar->x + ar->width * 0.5f, ar->y + ar->height),
					this->palette_.mana_colors[1], 2.5f);
			}
			else
			{
				const auto br2 = find_rect(opp_layout, b.blocker_id);
				const auto ar2 = find_rect(plr_layout, b.attacker_id);
				if (br2.has_value() && ar2.has_value())
				{
					draw_pixel_arrow(list,
						labrador::Vector2F(br2->x + br2->width * 0.5f, br2->y + br2->height),
						labrador::Vector2F(ar2->x + ar2->width * 0.5f, ar2->y),
						this->palette_.danger, 2.5f);
				}
			}
		}

		// === Player Grouped Lands & Floating Mana (y=244..282) ===
		draw_panel(list, labrador::RectangleF(0.0f, 244.0f, logical_width, 38.0f),
			this->palette_.border, this->palette_.panel_alt, 1.0f);
		for (const LandBadgeLayout& badge : this->compute_land_badges(human_player, 250.0f))
		{
			const labrador::Colour col = this->palette_.mana_colors[rules::color_index(badge.color)];
			const labrador::Colour border = (badge.preview_tap > 0) ? this->palette_.accent : col;
			draw_panel(list, badge.rect, border,
				badge.preview_tap > 0 ? col.premultiplied(0.28f) : this->palette_.bg,
				badge.preview_tap > 0 ? 2.0f : 1.0f);
			draw_centered_text(list, resources, this->small_font_,
				labrador::RectangleF(badge.rect.x, badge.rect.y + 1.0f, badge.rect.width, 11.0f),
				std::string(1, rules::to_char(badge.color)), col);
			draw_centered_text(list, resources, this->small_font_,
				labrador::RectangleF(badge.rect.x, badge.rect.y + 12.0f, badge.rect.width, 12.0f),
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total),
				this->palette_.text);
		}
		// Floating pool readout
		const auto& pool = this->match_.players[human_player].mana_pool;
		if (pool.total() > 0)
		{
			float px = 196.0f;
			for (std::size_t c = 0; c < rules::mana_color_count; ++c)
			{
				for (int n = 0; n < pool.colored[c]; ++n)
				{
					draw_mana_pip(list, resources, this->small_font_,
						labrador::Vector2F(px, 263.0f),
						this->palette_.mana_colors[c],
						std::string(1, rules::to_char(static_cast<rules::ManaColor>(c))),
						5.0f);
					px += 11.0f;
				}
			}
		}
		if (!this->match_.players[human_player].manual_tapped_lands.empty())
		{
			draw_button(list, resources, this->small_font_, undo_tap_rect, "UNDO", this->palette_);
		}

		// === Player Status Strip (y=282..308) ===
		const labrador::Colour plr_life_col = this->targeting_hand_index_.has_value()
			? this->palette_.accent
			: (this->player_life_flash_ > 0.05f ? this->palette_.danger : this->palette_.border);
		draw_panel(list, player_life_rect, plr_life_col, this->palette_.panel, 1.5f);
		draw_centered_text(list, resources, this->mono_font_, player_life_rect,
			std::to_string(this->match_.players[human_player].life), this->palette_.success);
		const auto& p0 = this->match_.players[human_player];
		list.draw_text(this->small_font_,
			truncate_text(resources, this->small_font_, this->player_deck_name_, 110.0f),
			labrador::Vector2F(54.0f, 291.0f), this->palette_.text);
		list.draw_text(this->small_font_,
			"H:" + std::to_string(p0.hand.size()) +
			" L:" + std::to_string(p0.library.size()) +
			" G:" + std::to_string(p0.graveyard.size()),
			labrador::Vector2F(172.0f, 291.0f), this->palette_.text_muted);

		// === Scrollable Hand Strip (y=310..450) ===
		const auto hand_layout = this->compute_hand_layout();
		for (const CardLayoutItem& item : hand_layout)
		{
			const rules::CardDef* def = this->catalog_.find(p0.hand[item.hand_index]);
			if (def == nullptr) continue;
			const bool playable =
				rules::can_play_land(this->match_, this->catalog_, human_player, item.hand_index) ||
				rules::can_cast_card(this->match_, this->catalog_, human_player, item.hand_index);
			const bool selected = this->selected_hand_index_.has_value() &&
				*this->selected_hand_index_ == item.hand_index;
			draw_hand_card_tile(list, resources, this->small_font_, item.rect, *def,
				this->palette_, playable, selected);
		}
		if (p0.hand.size() > visible_hand_cards)
		{
			draw_button(list, resources, this->small_font_, hand_scroll_left, "<", this->palette_);
			draw_button(list, resources, this->small_font_, hand_scroll_right, ">", this->palette_);
		}

		// === Bottom Action Bar (y=452..512) ===
		draw_panel(list, labrador::RectangleF(0.0f, 452.0f, logical_width, 60.0f),
			this->palette_.border, this->palette_.panel, 1.5f);

		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == human_player)
		{
			draw_button(list, resources, this->small_font_, left_action_btn, "ALL ATK", this->palette_);
		}
		else if (this->selected_hand_index_.has_value())
		{
			const rules::CardDef* sel = this->catalog_.find(p0.hand[*this->selected_hand_index_]);
			const bool is_land = sel != nullptr && sel->type == rules::CardType::land;
			const bool can_act = is_land
				? rules::can_play_land(this->match_, this->catalog_, human_player, *this->selected_hand_index_)
				: rules::can_cast_card(this->match_, this->catalog_, human_player, *this->selected_hand_index_);
			draw_button(list, resources, this->small_font_, left_action_btn,
				is_land ? "PLAY" : "CAST", this->palette_, can_act, can_act);
			draw_button(list, resources, this->small_font_, mid_action_btn, "INFO", this->palette_);
		}

		draw_button(list, resources, this->small_font_, ctrl_btn, "CTRL",
			this->palette_, true, this->full_control_);
		draw_button(list, resources, this->mono_font_, primary_btn,
			this->primary_button_label(), this->palette_,
			this->primary_button_enabled(), false,
			this->primary_button_enabled() && !this->targeting_hand_index_.has_value());

		// === Overlays ===
		if (this->match_.phase == rules::Phase::mulligan)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
				labrador::Colour::black.premultiplied(0.75f));
			draw_panel(list, labrador::RectangleF(16.0f, 76.0f, 256.0f, 366.0f),
				this->palette_.accent, this->palette_.panel, 2.0f);
			const std::string hdr = !p0.mulligan_kept
				? "OPENING HAND"
				: (p0.bottom_cards_needed > 0
					? "BOTTOM " + std::to_string(p0.bottom_cards_needed) + " CARD(S)"
					: "WAITING...");
			draw_centered_text(list, resources, this->title_font_,
				labrador::RectangleF(16.0f, 88.0f, 256.0f, 26.0f), hdr, this->palette_.accent);
			draw_centered_text(list, resources, this->small_font_,
				labrador::RectangleF(16.0f, 118.0f, 256.0f, 18.0f),
				p0.mulligan_kept ? "Tap card to put on bottom" : "Tap card to inspect",
				this->palette_.text_muted);

			const int cols = 4;
			for (std::size_t i = 0; i < p0.hand.size(); ++i)
			{
				const rules::CardDef* def = this->catalog_.find(p0.hand[i]);
				if (def == nullptr) continue;
				const int row = static_cast<int>(i) / cols;
				const int col = static_cast<int>(i) % cols;
				const labrador::RectangleF rect(
					28.0f + static_cast<float>(col) * 58.0f,
					146.0f + static_cast<float>(row) * 102.0f,
					52.0f, 94.0f);
				draw_hand_card_tile(list, resources, this->small_font_, rect, *def,
					this->palette_, p0.mulligan_kept && p0.bottom_cards_needed > 0, false);
			}

			if (!p0.mulligan_kept)
			{
				draw_button(list, resources, this->mono_font_, mull_keep_btn, "KEEP",
					this->palette_, true, false, true);
				draw_button(list, resources, this->mono_font_, mull_redraw_btn,
					"MULL (" + std::to_string(p0.mulligans_taken) + ")", this->palette_);
			}
		}

		if (this->show_stack_popup_ && !this->match_.stack.empty())
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
				labrador::Colour::black.premultiplied(0.7f));
			draw_panel(list, labrador::RectangleF(26.0f, 110.0f, 236.0f, 270.0f),
				this->palette_.accent, this->palette_.panel, 2.0f);
			draw_centered_text(list, resources, this->mono_font_,
				labrador::RectangleF(26.0f, 120.0f, 236.0f, 22.0f),
				"STACK (TOP RESOLVES 1ST)", this->palette_.accent);
			float y = 150.0f;
			for (std::size_t i = this->match_.stack.size(); i > 0 && y < 340.0f; --i)
			{
				const auto& item = this->match_.stack[i - 1];
				const rules::CardDef* def = this->catalog_.find(item.card_id);
				const std::string line =
					std::to_string(this->match_.stack.size() - i + 1) + ". " +
					(def != nullptr ? def->name : item.card_id) +
					(item.controller == human_player ? " [YOU]" : " [OPP]");
				draw_panel(list, labrador::RectangleF(38.0f, y, 212.0f, 26.0f),
					this->palette_.border, this->palette_.panel_alt, 1.0f);
				list.draw_text(this->small_font_, line,
					labrador::Vector2F(44.0f, y + 8.0f), this->palette_.text);
				y += 32.0f;
			}
			draw_centered_text(list, resources, this->small_font_,
				labrador::RectangleF(26.0f, 352.0f, 236.0f, 18.0f),
				"Tap anywhere to close", this->palette_.text_muted);
		}

		if (this->show_menu_overlay_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
				labrador::Colour::black.premultiplied(0.72f));
			draw_panel(list, labrador::RectangleF(44.0f, 152.0f, 200.0f, 184.0f),
				this->palette_.accent, this->palette_.panel, 2.0f);
			draw_centered_text(list, resources, this->title_font_,
				labrador::RectangleF(44.0f, 162.0f, 200.0f, 26.0f),
				"DUEL MENU", this->palette_.accent);
			draw_button(list, resources, this->mono_font_, menu_resume_btn, "RESUME", this->palette_, true, false, true);
			draw_button(list, resources, this->mono_font_, menu_restart_btn, "RESTART", this->palette_);
			draw_button(list, resources, this->mono_font_, menu_concede_btn, "CONCEDE", this->palette_);
		}

		if (rules::match_over(this->match_))
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, logical_height),
				labrador::Colour::black.premultiplied(0.78f));
			draw_panel(list, labrador::RectangleF(20.0f, 150.0f, 248.0f, 232.0f),
				this->palette_.accent, this->palette_.panel, 2.5f);
			const bool won = this->match_.winner.has_value() && *this->match_.winner == human_player;
			const std::string heading = this->match_.is_draw
				? "DRAW"
				: (won ? "VICTORY!" : "DEFEAT");
			draw_centered_text(list, resources, this->title_font_,
				labrador::RectangleF(20.0f, 170.0f, 248.0f, 34.0f),
				heading, won ? this->palette_.success : (this->match_.is_draw ? this->palette_.accent : this->palette_.danger));

			if (won)
			{
				draw_centered_text(list, resources, this->mono_font_,
					labrador::RectangleF(20.0f, 218.0f, 248.0f, 24.0f),
					"+" + std::to_string(this->last_reward_.currency_earned) + " " +
					this->pack_->currency_name, this->palette_.accent);
				if (this->last_reward_.new_badge_name.has_value())
				{
					draw_centered_text(list, resources, this->mono_font_,
						labrador::RectangleF(20.0f, 250.0f, 248.0f, 24.0f),
						"Badge: " + *this->last_reward_.new_badge_name,
						this->palette_.success);
				}
			}
			else
			{
				draw_centered_text(list, resources, this->mono_font_,
					labrador::RectangleF(20.0f, 228.0f, 248.0f, 24.0f),
					"vs " + this->npc_.name, this->palette_.text);
			}

			draw_button(list, resources, this->mono_font_, res_rematch_btn, "REMATCH", this->palette_, true, false, true);
			draw_button(list, resources, this->mono_font_, res_hall_btn, "CLUB HALL", this->palette_);
		}

		if (this->inspected_card_id_.has_value())
		{
			if (const rules::CardDef* def = this->catalog_.find(*this->inspected_card_id_))
			{
				const rules::Permanent* perm = this->inspected_perm_id_ >= 0
					? rules::find_permanent(this->match_, this->inspected_perm_id_)
					: nullptr;
				draw_card_inspector_overlay(
					list, resources, this->title_font_, this->mono_font_, this->small_font_,
					*def, perm, this->inspected_wrapped_rules_, this->inspected_wrapped_flavor_,
					this->palette_, true, "Tap anywhere / Esc to close");
			}
		}
	}
}
