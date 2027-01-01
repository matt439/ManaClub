#include "game/states/duel_state.h"

#include "engine/core/state_context.h"
#include "engine/input/keyboard.h"
#include "engine/math/rectanglef.h"
#include "engine/render/render_resources.h"
#include "game/audio_manager.h"
#include "game/card_renderer.h"
#include "game/states/settings_state.h"
#include "game/tutorial_script.h"
#include "rules/ai.h"
#include "world/modifiers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace manaclub::game
{
	namespace
	{
		constexpr int human_player = 0;
		constexpr int ai_player = 1;
		constexpr int stack_items_per_page = 5;
		constexpr int picker_items_per_page = 6;
		constexpr int gy_items_per_page = 6;
		constexpr int sup_items_per_page = 6;
		constexpr int log_items_per_page = 8;
		constexpr float ai_step_delay_normal = 0.45f;
		constexpr float ai_step_delay_fast = 0.15f;
		constexpr float auto_pass_delay_normal = 0.14f;
		constexpr float auto_pass_delay_fast = 0.06f;
		constexpr float pop_in_duration = 0.25f;
		constexpr float hit_flash_duration = 0.26f;
		constexpr float trigger_pulse_duration = 0.60f;
		constexpr float primary_confirm_duration = 3.0f;

		// Land fetch color-pip picker modal.
		const labrador::RectangleF fetch_modal_frame(20.0f, 180.0f, 248.0f, 128.0f);
		const labrador::RectangleF mull_frame_rect(16.0f, 76.0f, 256.0f, 366.0f);
		const labrador::RectangleF scry_frame_rect(18.0f, 112.0f, 252.0f, 290.0f);
		const labrador::RectangleF scry_keep_btn(28.0f, 344.0f, 110.0f, 44.0f);
		const labrador::RectangleF scry_bot_btn(150.0f, 344.0f, 110.0f, 44.0f);

		std::string wrap_ui_text(
			const labrador::RenderResources& resources,
			labrador::FontHandle base_font,
			std::string_view text,
			float max_width,
			float camera_scale)
		{
			const ScaledFontChoice choice = select_scaled_font(base_font, camera_scale);
			const float scale = (choice.draw_scale > 0.0f && std::isfinite(choice.draw_scale))
				? choice.draw_scale
				: 1.0f;
			return resources.wrap_text(choice.font, text, std::max(1.0f, max_width / scale));
		}

		bool is_harmful_effect_kind(rules::EffectKind kind) noexcept
		{
			switch (kind)
			{
			case rules::EffectKind::deal_damage:
			case rules::EffectKind::destroy_creature:
			case rules::EffectKind::exile_creature:
			case rules::EffectKind::bounce_creature:
			case rules::EffectKind::tap_creature:
			case rules::EffectKind::destroy_support:
			case rules::EffectKind::counter_spell:
				return true;
			default:
				return false;
			}
		}

		// v3.0 Modal ("Choose One") picker overlay.
		const labrador::RectangleF modal_frame_rect(18.0f, 114.0f, 252.0f, 286.0f);
		const labrador::RectangleF modal_cancel_btn(76.0f, 354.0f, 136.0f, 34.0f);
		labrador::RectangleF modal_option_rect(int idx, int count)
		{
			const float gap = 6.0f;
			const float top = 166.0f;
			const float avail = 176.0f;
			const float h = std::min(40.0f, (avail - gap * static_cast<float>(std::max(0, count - 1))) /
				static_cast<float>(std::max(1, count)));
			return labrador::RectangleF(32.0f, top + static_cast<float>(idx) * (h + gap), 224.0f, h);
		}

		// v3.0 X-cost stepper modal.
		const labrador::RectangleF x_frame_rect(22.0f, 148.0f, 244.0f, 206.0f);
		const labrador::RectangleF x_minus_btn(36.0f, 224.0f, 48.0f, 38.0f);
		const labrador::RectangleF x_plus_btn(142.0f, 224.0f, 48.0f, 38.0f);
		const labrador::RectangleF x_max_btn(196.0f, 224.0f, 56.0f, 38.0f);
		const labrador::RectangleF x_cast_btn(36.0f, 304.0f, 108.0f, 36.0f);
		const labrador::RectangleF x_cancel_btn(152.0f, 304.0f, 100.0f, 36.0f);

		// Mulligan overlay buttons.
		const labrador::RectangleF mull_keep_btn(30.0f, 388.0f, 108.0f, 38.0f);
		const labrador::RectangleF mull_redraw_btn(150.0f, 388.0f, 108.0f, 38.0f);

		// Stack popup buttons.
		const labrador::RectangleF stack_frame_rect(16.0f, 86.0f, 256.0f, 336.0f);
		const labrador::RectangleF stack_prev_btn(28.0f, 374.0f, 52.0f, 36.0f);
		const labrador::RectangleF stack_next_btn(148.0f, 374.0f, 52.0f, 36.0f);
		const labrador::RectangleF stack_close_btn(206.0f, 374.0f, 54.0f, 36.0f);

		// Mixed token stack picker modal.
		const labrador::RectangleF picker_frame_rect(16.0f, 66.0f, 256.0f, 368.0f);
		const labrador::RectangleF picker_prev_btn(28.0f, 378.0f, 52.0f, 36.0f);
		const labrador::RectangleF picker_next_btn(148.0f, 378.0f, 52.0f, 36.0f);
		const labrador::RectangleF picker_close_btn(206.0f, 378.0f, 54.0f, 36.0f);

		// Graveyard viewer modal.
		const labrador::RectangleF gy_frame_rect(16.0f, 62.0f, 256.0f, 368.0f);
		const labrador::RectangleF gy_tab_you_btn(28.0f, 96.0f, 112.0f, 28.0f);
		const labrador::RectangleF gy_tab_opp_btn(148.0f, 96.0f, 112.0f, 28.0f);
		const labrador::RectangleF gy_prev_btn(28.0f, 378.0f, 52.0f, 36.0f);
		const labrador::RectangleF gy_next_btn(148.0f, 378.0f, 52.0f, 36.0f);
		const labrador::RectangleF gy_close_btn(206.0f, 378.0f, 54.0f, 36.0f);

		// Supports & Equipment viewer modal.
		const labrador::RectangleF sup_frame_rect(16.0f, 62.0f, 256.0f, 368.0f);
		const labrador::RectangleF sup_tab_you_btn(28.0f, 96.0f, 112.0f, 28.0f);
		const labrador::RectangleF sup_tab_opp_btn(148.0f, 96.0f, 112.0f, 28.0f);
		const labrador::RectangleF sup_prev_btn(28.0f, 378.0f, 52.0f, 36.0f);
		const labrador::RectangleF sup_next_btn(148.0f, 378.0f, 52.0f, 36.0f);
		const labrador::RectangleF sup_close_btn(206.0f, 378.0f, 54.0f, 36.0f);

		// Action log modal.
		const labrador::RectangleF log_frame_rect(14.0f, 58.0f, 260.0f, 396.0f);
		const labrador::RectangleF log_prev_btn(26.0f, 402.0f, 52.0f, 36.0f);
		const labrador::RectangleF log_next_btn(148.0f, 402.0f, 52.0f, 36.0f);
		const labrador::RectangleF log_close_btn(206.0f, 402.0f, 56.0f, 36.0f);

		// Rules / keywords quick-reference modal.
		const labrador::RectangleF help_frame_rect(10.0f, 24.0f, 268.0f, 464.0f);
		const labrador::RectangleF help_close_btn(84.0f, 442.0f, 120.0f, 36.0f);

		// Menu overlay buttons.
		const labrador::RectangleF menu_frame_rect(40.0f, 126.0f, 208.0f, 244.0f);
		const labrador::RectangleF menu_resume_btn(60.0f, 178.0f, 168.0f, 36.0f);
		const labrador::RectangleF menu_settings_btn(60.0f, 222.0f, 168.0f, 36.0f);
		const labrador::RectangleF menu_restart_btn(60.0f, 266.0f, 168.0f, 36.0f);
		const labrador::RectangleF menu_concede_btn(60.0f, 310.0f, 168.0f, 36.0f);

		// Menu destructive action confirmation modal (default CANCEL).
		const labrador::RectangleF menu_confirm_frame_rect(26.0f, 178.0f, 236.0f, 148.0f);
		const labrador::RectangleF menu_confirm_yes_btn(40.0f, 274.0f, 100.0f, 36.0f);
		const labrador::RectangleF menu_confirm_cancel_btn(148.0f, 274.0f, 100.0f, 36.0f);

		// Result overlay buttons.
		const labrador::RectangleF res_frame_rect(16.0f, 118.0f, 256.0f, 276.0f);
		const labrador::RectangleF res_rematch_btn(30.0f, 338.0f, 108.0f, 38.0f);
		const labrador::RectangleF res_hall_btn(150.0f, 338.0f, 108.0f, 38.0f);

		const world::PackData& require_pack(const std::shared_ptr<GameSession>& session)
		{
			if (!session)
			{
				throw std::invalid_argument("DuelState requires a non-null GameSession.");
			}
			return session->pack;
		}

		bool contains_id(const std::vector<int>& ids, int id) noexcept
		{
			return std::find(ids.begin(), ids.end(), id) != ids.end();
		}

		bool contains_target(const std::vector<rules::Target>& targets, const rules::Target& target) noexcept
		{
			return std::find(targets.begin(), targets.end(), target) != targets.end();
		}

		int total_pages(std::size_t item_count, int per_page) noexcept
		{
			if (item_count == 0 || per_page <= 0)
			{
				return 1;
			}
			return static_cast<int>((item_count + static_cast<std::size_t>(per_page) - 1) /
				static_cast<std::size_t>(per_page));
		}

		const char* trigger_tag_text(rules::TriggerEvent event) noexcept
		{
			switch (event)
			{
			case rules::TriggerEvent::when_enters: return "[ETB]";
			case rules::TriggerEvent::when_dies: return "[DIES]";
			case rules::TriggerEvent::when_attacks: return "[ATK]";
			case rules::TriggerEvent::when_deals_combat_damage: return "[HIT]";
			case rules::TriggerEvent::at_upkeep: return "[UPK]";
			case rules::TriggerEvent::at_end_step: return "[END]";
			case rules::TriggerEvent::when_cast_noncreature: return "[CST]";
			case rules::TriggerEvent::when_gains_life: return "[LFE]";
			case rules::TriggerEvent::when_any_creature_dies: return "[MORT]";
			}
			return "[TRG]";
		}

		std::string effect_short_summary(const rules::SpellEffect& effect)
		{
			switch (effect.kind)
			{
			case rules::EffectKind::deal_damage:
				return "Dmg " + std::to_string(effect.amount);
			case rules::EffectKind::destroy_creature:
				return "Destroy";
			case rules::EffectKind::tap_creature:
				return "Tap";
			case rules::EffectKind::buff_until_eot:
				return "+" + std::to_string(effect.power_delta) + "/+" +
					std::to_string(effect.toughness_delta) + " EOT";
			case rules::EffectKind::draw_cards:
				return "Draw " + std::to_string(effect.amount);
			case rules::EffectKind::gain_life:
				return "Gain " + std::to_string(effect.amount) + " life";
			case rules::EffectKind::add_plus_counters:
				return "+" + std::to_string(effect.amount) + "/+" +
					std::to_string(effect.amount) + " ctr";
			case rules::EffectKind::create_tokens:
				return "Tokens x" + std::to_string(effect.amount);
			case rules::EffectKind::exile_creature:
				return "Exile";
			case rules::EffectKind::counter_spell:
				return "Counter";
			case rules::EffectKind::deal_damage_all:
				return "Dmg All " + std::to_string(effect.amount);
			case rules::EffectKind::destroy_all_creatures:
				return "Wipe Board";
			case rules::EffectKind::bounce_creature:
				return "Bounce";
			case rules::EffectKind::destroy_support:
				return "Destroy Sup";
			case rules::EffectKind::scry:
				return "Scry " + std::to_string(effect.amount);
			case rules::EffectKind::mill:
				return "Mill " + std::to_string(effect.amount);
			case rules::EffectKind::discard_opponent:
				return "Opp Disc " + std::to_string(effect.amount);
			case rules::EffectKind::reanimate_creature:
				return "Reanimate";
			case rules::EffectKind::return_from_graveyard:
				return "Regrow";
			case rules::EffectKind::add_mana:
				return "+Mana " + std::to_string(effect.amount);
			case rules::EffectKind::fight:
				return "Fight";
			case rules::EffectKind::opponent_sacrifices:
				return "Opp Sac " + std::to_string(std::max(1, effect.amount));
			case rules::EffectKind::drain_life:
				return "Drain " + std::to_string(effect.amount);
			case rules::EffectKind::fetch_basic_land:
				return "Fetch Land";
			case rules::EffectKind::none:
				return "";
			}
			return "";
		}

		std::string support_bonus_summary(const rules::CardDef& def)
		{
			std::string out;
			if (def.grants_power != 0 || def.grants_toughness != 0)
			{
				if (def.grants_power >= 0) out.push_back('+');
				out += std::to_string(def.grants_power);
				out.push_back('/');
				if (def.grants_toughness >= 0) out.push_back('+');
				out += std::to_string(def.grants_toughness);
			}
			auto add_kw = [&out](const char* kw)
			{
				if (!out.empty()) out.push_back(' ');
				out += kw;
			};
			if (def.grants_keywords.has(rules::Keyword::flying)) add_kw("FLY");
			if (def.grants_keywords.has(rules::Keyword::haste)) add_kw("HST");
			if (def.grants_keywords.has(rules::Keyword::first_strike)) add_kw("FST");
			if (def.grants_keywords.has(rules::Keyword::double_strike)) add_kw("2ST");
			if (def.grants_keywords.has(rules::Keyword::vigilance)) add_kw("VIG");
			if (def.grants_keywords.has(rules::Keyword::deathtouch)) add_kw("DTH");
			if (def.grants_keywords.has(rules::Keyword::trample)) add_kw("TRM");
			if (def.grants_keywords.has(rules::Keyword::lifelink)) add_kw("LFK");
			if (def.grants_keywords.has(rules::Keyword::reach)) add_kw("RCH");
			if (def.grants_keywords.has(rules::Keyword::menace)) add_kw("MEN");
			if (def.grants_keywords.has(rules::Keyword::hexproof)) add_kw("HEX");
			if (def.grants_keywords.has(rules::Keyword::indestructible)) add_kw("IND");
			if (def.grants_keywords.has(rules::Keyword::defender)) add_kw("DEF");
			if (def.grants_keywords.has(rules::Keyword::flash)) add_kw("FLS");
			if (def.grants_keywords.has(rules::Keyword::prowess)) add_kw("PRW");
			if (def.grants_keywords.has(rules::Keyword::cant_attack)) add_kw("!ATK");
			if (def.grants_keywords.has(rules::Keyword::cant_block)) add_kw("!BLK");
			return out;
		}

		const char* rarity_letter(rules::CardRarity rarity) noexcept
		{
			switch (rarity)
			{
			case rules::CardRarity::common: return "C";
			case rules::CardRarity::uncommon: return "U";
			case rules::CardRarity::rare: return "R";
			}
			return "C";
		}

		labrador::RectangleF stack_row_rect(int row_idx) noexcept
		{
			return labrador::RectangleF(
				28.0f,
				122.0f + static_cast<float>(row_idx) * 48.0f,
				232.0f,
				42.0f);
		}

		labrador::RectangleF picker_row_rect(int row_idx) noexcept
		{
			return labrador::RectangleF(
				28.0f,
				114.0f + static_cast<float>(row_idx) * 42.0f,
				232.0f,
				36.0f);
		}

		labrador::RectangleF gy_row_rect(int row_idx) noexcept
		{
			return labrador::RectangleF(
				28.0f,
				132.0f + static_cast<float>(row_idx) * 39.0f,
				232.0f,
				35.0f);
		}

		labrador::RectangleF log_row_rect(int row_idx) noexcept
		{
			return labrador::RectangleF(
				24.0f,
				110.0f + static_cast<float>(row_idx) * 35.0f,
				240.0f,
				31.0f);
		}

		void draw_clipped_text(
			labrador::DrawList& list,
			labrador::FontHandle font,
			std::string_view text,
			const labrador::RectangleF& clip_world,
			const labrador::Vector2F& pos,
			const labrador::Colour& colour)
		{
			const std::optional<labrador::RectangleI> prev_clip = list.clip_rect();
			labrador::RectangleI next_clip =
				world_rect_to_clip(clip_world, list.camera(), list.viewport());
			if (prev_clip.has_value())
			{
				const int cx0 = std::max(prev_clip->x, next_clip.x);
				const int cy0 = std::max(prev_clip->y, next_clip.y);
				const int cx1 = std::min(prev_clip->x + prev_clip->width, next_clip.x + next_clip.width);
				const int cy1 = std::min(prev_clip->y + prev_clip->height, next_clip.y + next_clip.height);
				next_clip = labrador::RectangleI(
					cx0, cy0, std::max(0, cx1 - cx0), std::max(0, cy1 - cy0));
			}
			list.set_clip_rect(next_clip);
			draw_ui_text(list, font, text, pos, colour);
			if (prev_clip.has_value())
			{
				list.set_clip_rect(*prev_clip);
			}
			else
			{
				list.clear_clip_rect();
			}
		}

		int pressed_digit_hotkey(const labrador::Keyboard& keyboard) noexcept
		{
			constexpr std::array<labrador::Key, 9> digit_keys = {{
				labrador::Key::digit_1,
				labrador::Key::digit_2,
				labrador::Key::digit_3,
				labrador::Key::digit_4,
				labrador::Key::digit_5,
				labrador::Key::digit_6,
				labrador::Key::digit_7,
				labrador::Key::digit_8,
				labrador::Key::digit_9,
			}};
			for (std::size_t i = 0; i < digit_keys.size(); ++i)
			{
				if (keyboard.pressed(digit_keys[i]))
				{
					return static_cast<int>(i + 1);
				}
			}
			return 0;
		}

		void draw_outline_rect(
			labrador::DrawList& list,
			const labrador::RectangleF& rect,
			const labrador::Colour& colour,
			float thickness)
		{
			const float t = std::max(1.0f, std::floor(thickness));
			list.draw_rect(labrador::RectangleF(rect.x, rect.y, rect.width, t), colour);
			list.draw_rect(labrador::RectangleF(rect.x, rect.y + rect.height - t, rect.width, t), colour);
			list.draw_rect(labrador::RectangleF(rect.x, rect.y, t, rect.height), colour);
			list.draw_rect(labrador::RectangleF(rect.x + rect.width - t, rect.y, t, rect.height), colour);
		}

		void draw_drag_drop_divider(
			labrador::DrawList& list,
			const labrador::RenderResources& resources,
			labrador::FontHandle small_font,
			float y,
			std::string_view label,
			const labrador::Colour& line_colour,
			const labrador::Colour& bg_tint,
			float tint_top_y,
			bool show_tint,
			float cam_scale = 1.0f)
		{
			const float line_y = std::floor(y);
			if (show_tint && tint_top_y < line_y)
			{
				list.draw_rect(
					labrador::RectangleF(0.0f, tint_top_y, logical_width, line_y - tint_top_y),
					bg_tint);
			}
			constexpr float dash_w = 8.0f;
			constexpr float dash_gap = 4.0f;
			for (float x = 4.0f; x < logical_width - 4.0f; x += dash_w + dash_gap)
			{
				const float seg_w = std::min(dash_w, logical_width - 4.0f - x);
				list.draw_rect(labrador::RectangleF(x, line_y - 1.0f, seg_w, 2.0f), line_colour);
			}
			const float label_w = std::min(
				logical_width - 16.0f,
				std::max(72.0f, measure_ui_text(resources, small_font, label, cam_scale).x + 10.0f));
			const labrador::RectangleF pill(
				std::floor((logical_width - label_w) * 0.5f),
				std::floor(line_y - 6.0f),
				label_w,
				12.0f);
			if (colorblind_mode())
			{
				draw_panel(list, pill, labrador::Colour(8, 10, 14), line_colour, 1.0f);
			}
			else
			{
				list.draw_rect(pill, line_colour);
			}
			draw_centered_text(list, resources, small_font, pill, label, contrasting_ink(line_colour));
		}
	}

	void DuelState::decay_anim_list(std::vector<PermAnim>& list, float dt)
	{
		for (std::size_t i = list.size(); i > 0; --i)
		{
			list[i - 1].timer -= dt;
			if (list[i - 1].timer <= 0.0f)
			{
				list.erase(list.begin() + static_cast<std::ptrdiff_t>(i - 1));
			}
		}
	}

	void DuelState::upsert_anim(std::vector<PermAnim>& list, int instance_id, float duration)
	{
		if (instance_id <= 0)
		{
			return;
		}
		for (PermAnim& anim : list)
		{
			if (anim.instance_id == instance_id)
			{
				anim.timer = duration;
				anim.duration = duration;
				return;
			}
		}
		list.push_back(PermAnim{ instance_id, duration, duration });
	}

	float DuelState::anim_ratio(const std::vector<PermAnim>& list, int instance_id) noexcept
	{
		for (const PermAnim& anim : list)
		{
			if (anim.instance_id == instance_id && anim.duration > 0.0f)
			{
				return std::clamp(anim.timer / anim.duration, 0.0f, 1.0f);
			}
		}
		return 0.0f;
	}

	DuelState::DuelState(
		std::shared_ptr<GameSession> session,
		std::string club_id,
		world::NpcDef npc,
		std::uint64_t initial_seed,
		MatchCompleteCallback on_complete,
		bool tutorial_mode,
		rules::AiDifficulty ai_tier,
		bool boss_bgm,
		bool rematch_mode,
		rules::DuelModifier modifier)
		: session_(std::move(session))
		, club_id_(std::move(club_id))
		, npc_(std::move(npc))
		, seed_(initial_seed)
		, on_complete_(std::move(on_complete))
		, tutorial_mode_(tutorial_mode)
		, modifier_(modifier)
		, ai_tier_(ai_tier)
		, boss_bgm_(boss_bgm)
		, rematch_mode_(rematch_mode)
		, catalog_(require_pack(this->session_).cards)
	{
		if (this->tutorial_mode_)
		{
			this->player_deck_name_ = "Practice Deck";
		}
		else
		{
			(void)world::resolve_active_player_deck(
				this->session_->save,
				this->session_->pack,
				&this->player_deck_name_);
		}
	}

	std::unique_ptr<DuelState> DuelState::create_tutorial(
		std::shared_ptr<GameSession> session)
	{
		const TutorialDuelSetup setup = build_tutorial_setup(require_pack(session));
		return std::make_unique<DuelState>(
			std::move(session),
			std::string{},
			setup.tutor_npc,
			setup.seed,
			MatchCompleteCallback{},
			true);
	}

	std::unique_ptr<DuelState> DuelState::create_puzzle(
		std::shared_ptr<GameSession> session,
		world::PuzzleDef puzzle,
		MatchCompleteCallback on_solved)
	{
		(void)require_pack(session);
		world::NpcDef pz_npc;
		pz_npc.id = puzzle.id;
		pz_npc.name = puzzle.title;
		pz_npc.title = std::string(world::to_string(puzzle.difficulty));
		pz_npc.greeting = puzzle.description;
		pz_npc.victory_line = "Puzzle Solved!";
		pz_npc.defeat_line = "Try a different line!";
		pz_npc.reward_currency = puzzle.reward_currency;
		pz_npc.ai_tier = puzzle.opponent_ai_tier;

		const bool is_hard = (puzzle.difficulty == world::PuzzleDifficulty::hard);
		auto state = std::make_unique<DuelState>(
			std::move(session),
			std::string{},
			std::move(pz_npc),
			1u,
			std::move(on_solved),
			false,
			puzzle.opponent_ai_tier,
			is_hard,
			false);
		state->puzzle_mode_ = true;
		state->puzzle_ = std::move(puzzle);
		state->player_deck_name_ = "Puzzle";
		return state;
	}

	std::unique_ptr<DuelState> DuelState::create_resumed(
		std::shared_ptr<GameSession> session,
		ResumeSnapshot snapshot,
		MatchCompleteCallback on_complete,
		bool show_resumed_toast)
	{
		(void)require_pack(session);
		if (!snapshot.duel_context.has_value() || !snapshot.match_state.has_value())
		{
			throw std::invalid_argument(
				"DuelState::create_resumed requires both duel_context and match_state.");
		}
		const DuelResumeContext& ctx = *snapshot.duel_context;
		auto state = std::make_unique<DuelState>(
			std::move(session),
			ctx.club_id,
			ctx.npc,
			ctx.seed,
			std::move(on_complete),
			false,
			ctx.ai_tier,
			ctx.boss_bgm,
			ctx.rematch_mode,
			snapshot.match_state->modifier);
		state->resumed_from_snapshot_ = true;
		state->show_resumed_toast_ = show_resumed_toast;
		state->resumed_match_state_ = std::move(snapshot.match_state);
		state->resume_kind_ = ctx.kind;
		state->resume_round_index_ = ctx.round_index;
		state->resumed_limited_run_ = std::move(snapshot.limited_run);
		state->resumed_tournament_ = std::move(snapshot.tournament);
		state->resumed_cup_modifier_ = snapshot.cup_modifier;
		state->player_deck_name_ = ctx.player_deck_name;
		state->player_deck_cards_ = ctx.player_deck_cards;
		state->opp_deck_cards_ = ctx.opp_deck_cards;
		return state;
	}

	void DuelState::set_resume_context(
		DuelResumeKind kind,
		int round_index,
		std::optional<world::LimitedRunState> limited_run)
	{
		this->resume_kind_ = kind;
		this->resume_round_index_ = round_index;
		this->resumed_limited_run_ = std::move(limited_run);
		if (kind != DuelResumeKind::tournament)
		{
			this->resumed_tournament_.reset();
			this->resumed_cup_modifier_ = rules::DuelModifier::none;
		}
	}

	float DuelState::current_ai_step_delay() const noexcept
	{
		return (this->session_ && this->session_->save.ai_speed == world::AiSpeed::fast)
			? ai_step_delay_fast
			: ai_step_delay_normal;
	}

	float DuelState::current_auto_pass_delay() const noexcept
	{
		return (this->session_ && this->session_->save.ai_speed == world::AiSpeed::fast)
			? auto_pass_delay_fast
			: auto_pass_delay_normal;
	}

	bool DuelState::can_checkpoint_resume() const noexcept
	{
		return this->session_ &&
			this->session_->enable_saves &&
			!this->tutorial_mode_ &&
			!this->puzzle_mode_ &&
			!this->skirmish_mode_ &&
			!this->result_recorded_ &&
			!rules::match_over(this->match_);
	}

	void DuelState::checkpoint_resume_state()
	{
		if (!this->can_checkpoint_resume())
		{
			return;
		}
		try
		{
			ResumeSnapshot snap;
			snap.schema_version = current_resume_schema_version;
			snap.pack_id = this->session_->pack.id;
			DuelResumeContext ctx;
			ctx.kind = this->resume_kind_;
			ctx.club_id = this->club_id_;
			ctx.npc = this->npc_;
			ctx.seed = this->seed_;
			ctx.ai_tier = this->ai_tier_;
			ctx.boss_bgm = this->boss_bgm_;
			ctx.rematch_mode = this->rematch_mode_;
			ctx.round_index = this->resume_round_index_;
			ctx.player_deck_name = this->player_deck_name_;
			ctx.player_deck_cards = this->player_deck_cards_;
			ctx.opp_deck_cards = this->opp_deck_cards_;
			snap.duel_context = std::move(ctx);
			snap.match_state = this->match_;
			snap.limited_run = this->resumed_limited_run_;
			snap.tournament = this->resumed_tournament_;
			snap.cup_modifier = this->resumed_cup_modifier_;
			save_resume_snapshot(snap);
		}
		catch (...)
		{
			// Never interrupt an active duel on a transient checkpoint write error.
		}
	}

	void DuelState::clear_duel_resume_checkpoint()
	{
		if (!this->session_ || !this->session_->enable_saves ||
			this->tutorial_mode_ || this->puzzle_mode_ || this->skirmish_mode_)
		{
			return;
		}
		try
		{
			if (this->resumed_limited_run_.has_value() || this->resumed_tournament_.has_value())
			{
				ResumeSnapshot snap;
				snap.schema_version = current_resume_schema_version;
				snap.pack_id = this->session_->pack.id;
				snap.limited_run = this->resumed_limited_run_;
				snap.tournament = this->resumed_tournament_;
				snap.cup_modifier = this->resumed_cup_modifier_;
				save_resume_snapshot(snap);
			}
			else
			{
				clear_resume_snapshot(this->session_->pack.id);
			}
		}
		catch (...)
		{
		}
	}

	void DuelState::enforce_puzzle_turn_limit()
	{
		if (!this->puzzle_mode_ || rules::match_over(this->match_))
		{
			return;
		}
		if (this->match_.turn_number > this->puzzle_.turn_limit)
		{
			this->match_.winner = ai_player;
			this->check_match_finished();
		}
	}

	void DuelState::init()
	{
		this->refresh_view();
		if (this->puzzle_mode_)
		{
			const labrador::RenderResources* resources = this->session_->app->render_resources();
			this->puzzle_wrapped_hint_ = this->puzzle_.hint.empty()
				? std::string{}
				: wrap_ui_text(*resources, this->session_->small_font, this->puzzle_.hint, 236.0f, this->camera_.scale);
		}
		if (this->resumed_from_snapshot_ && this->resumed_match_state_.has_value())
		{
			this->match_ = std::move(*this->resumed_match_state_);
			this->resumed_match_state_.reset();
			this->ai_timer_ = this->current_ai_step_delay();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->sync_feedback_snapshots();
			this->show_toast(
				this->show_resumed_toast_ ? "Duel resumed" : "Keep or Mulligan",
				1.8f);
			this->check_match_finished();
		}
		else
		{
			this->start_match(this->seed_);
		}
		this->vfx_.reset();
		this->clear_drag();
		this->session_->stop_rumble();
		this->transition_.start_fade_in(
			this->session_->palette.bg, 0.15f, this->session_->save.reduce_motion);
		this->telemetry_reported_ = false;
		this->last_seen_phase_ = this->match_.phase;
		this->session_->audio.request_bgm(
			this->puzzle_mode_
				? BgmTrack::puzzle
				: (this->boss_bgm_ ? BgmTrack::boss : BgmTrack::duel));
	}

	void DuelState::on_resume()
	{
		this->refresh_view();
		this->session_->stop_rumble();
		if (!rules::match_over(this->match_))
		{
			this->session_->audio.request_bgm(
				this->puzzle_mode_
					? BgmTrack::puzzle
					: (this->boss_bgm_ ? BgmTrack::boss : BgmTrack::duel));
		}
	}

	bool DuelState::human_needs_scry() const noexcept
	{
		return rules::needs_scry_choice(this->match_) &&
			this->match_.pending_scry->player == human_player;
	}

	bool DuelState::human_needs_forced_discard() const noexcept
	{
		return rules::needs_forced_discard(this->match_) &&
			this->match_.pending_discard->player == human_player;
	}

	bool DuelState::human_needs_forced_sacrifice() const noexcept
	{
		return rules::needs_forced_sacrifice(this->match_) &&
			this->match_.pending_sacrifice->player == human_player;
	}

	bool DuelState::human_needs_land_fetch() const noexcept
	{
		return rules::needs_land_fetch(this->match_) &&
			this->match_.pending_land_fetch->player == human_player;
	}

	bool DuelState::is_bracket_or_limited_mode() const noexcept
	{
		return this->resume_kind_ == DuelResumeKind::tournament ||
			this->resume_kind_ == DuelResumeKind::limited;
	}

	labrador::RectangleF DuelState::result_exit_btn_rect() const noexcept
	{
		const float dy = this->clamped_modal_dy(res_frame_rect);
		return this->is_bracket_or_limited_mode()
			? labrador::RectangleF(90.0f, 338.0f + dy, 108.0f, 38.0f)
			: offset_rect_y(res_hall_btn, dy);
	}

	std::optional<std::size_t> DuelState::first_activatable_ability(int perm_id) const noexcept
	{
		const rules::Permanent* perm = rules::find_permanent(this->match_, perm_id);
		if (perm == nullptr || perm->controller != human_player)
		{
			return std::nullopt;
		}
		const rules::CardDef* def = this->catalog_.find(perm->card_id);
		if (def == nullptr)
		{
			return std::nullopt;
		}
		for (std::size_t i = 0; i < def->activated_abilities.size(); ++i)
		{
			if (rules::can_activate_ability(this->match_, this->catalog_, human_player, perm_id, i))
			{
				return i;
			}
		}
		return std::nullopt;
	}

	float DuelState::modal_offset_y() const noexcept
	{
		const float usable_h = std::max(0.0f, this->view_height_ - this->safe_top_ - this->safe_bottom_);
		const float extra = std::max(0.0f, usable_h - logical_height);
		return this->safe_top_ + std::floor(extra * 0.5f);
	}

	float DuelState::clamped_modal_dy(const labrador::RectangleF& frame) const noexcept
	{
		const float max_y = std::max(this->safe_top_, this->view_height_ - this->safe_bottom_ - frame.height);
		const float target_y = std::clamp(frame.y + this->modal_offset_y(), this->safe_top_, max_y);
		return target_y - frame.y;
	}

	void DuelState::clear_self_target_confirm() noexcept
	{
		this->self_target_confirm_armed_ = false;
		this->self_target_confirm_timer_ = 0.0f;
		this->self_target_confirm_target_ = {};
	}

	bool DuelState::needs_self_target_confirm(const rules::Target& target) const noexcept
	{
		const PendingCastState& pc = this->target_flow_.state();
		if (!pc.active || !pc.awaiting_target)
		{
			return false;
		}
		if (pc.mode == TargetingMode::forced_sacrifice ||
			pc.mode == TargetingMode::equip_ability)
		{
			return false;
		}
		bool is_own_target = false;
		if (target.kind == rules::TargetKind::player && target.id == human_player)
		{
			is_own_target = true;
		}
		else if (target.kind == rules::TargetKind::permanent)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, target.id);
			is_own_target = (perm != nullptr && perm->controller == human_player);
		}
		else if (target.kind == rules::TargetKind::stack_item)
		{
			for (const rules::StackItem& item : this->match_.stack)
			{
				if (item.stack_id == target.id)
				{
					is_own_target = (item.controller == human_player);
					break;
				}
			}
		}
		if (!is_own_target)
		{
			return false;
		}
		if (pc.mode == TargetingMode::activated_ability)
		{
			const rules::Permanent* src = rules::find_permanent(this->match_, pc.source_perm_id);
			const rules::CardDef* def = src != nullptr ? this->catalog_.find(src->card_id) : nullptr;
			if (def == nullptr || pc.ability_index >= def->activated_abilities.size())
			{
				return false;
			}
			const auto effs = rules::resolved_effects(
				def->activated_abilities[pc.ability_index].effect,
				def->activated_abilities[pc.ability_index].effects);
			for (const rules::SpellEffect& e : effs)
			{
				if (is_harmful_effect_kind(e.kind))
				{
					return true;
				}
			}
			return false;
		}
		const rules::CardDef* def = this->target_flow_.active_card_def(
			this->match_, this->catalog_, human_player);
		if (def == nullptr)
		{
			return false;
		}
		const bool picking_fight_second =
			pc.primary_target.kind != rules::TargetKind::none &&
			rules::spell_requires_secondary_target(*def);
		if (picking_fight_second)
		{
			return true;
		}
		if (def->type == rules::CardType::enchantment && def->is_aura)
		{
			return false;
		}
		const std::vector<rules::SpellEffect> effs = this->target_flow_.active_spell_effects(*def);
		for (const rules::SpellEffect& e : effs)
		{
			if (is_harmful_effect_kind(e.kind))
			{
				return true;
			}
		}
		return false;
	}

	void DuelState::set_safe_area_insets(float safe_top, float safe_bottom) noexcept
	{
		this->safe_top_ = std::max(0.0f, safe_top);
		this->safe_bottom_ = std::max(0.0f, safe_bottom);
	}

	DuelLayoutRects DuelState::current_layout() const noexcept
	{
		return compute_duel_layout_rects(
			this->view_height_,
			this->safe_top_,
			this->safe_bottom_,
			this->left_handed_);
	}

	std::vector<BoardSlotHit> DuelState::to_slot_hits(
		const std::vector<BoardSlotItem>& slots) const
	{
		std::vector<BoardSlotHit> hits;
		hits.reserve(slots.size());
		for (const BoardSlotItem& slot : slots)
		{
			hits.push_back(BoardSlotHit{
				slot.is_token_stack,
				slot.card_id,
				slot.instance_ids,
				slot.rect,
			});
		}
		return hits;
	}

	void DuelState::apply_target_flow_result(const TargetFlowResult& res)
	{
		if (res.close_graveyard_modal)
		{
			this->show_graveyard_modal_ = false;
		}
		if (res.close_support_modal)
		{
			this->show_support_modal_ = false;
		}
		if (res.close_stack_popup)
		{
			this->show_stack_popup_ = false;
		}
		if (res.clear_hand_selection)
		{
			this->selected_hand_index_.reset();
		}
		if (res.flash_perm_id > 0)
		{
			upsert_anim(this->perm_flashes_, res.flash_perm_id, hit_flash_duration);
		}
		if (!res.toast.empty())
		{
			this->show_toast(res.toast, res.toast_duration);
		}

		switch (res.status)
		{
		case TargetFlowStatus::noop:
			return;
		case TargetFlowStatus::advanced:
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		case TargetFlowStatus::open_stack_popup:
			this->stack_page_ = 0;
			this->show_stack_popup_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		case TargetFlowStatus::needs_stack_picker:
			this->open_stack_picker(
				res.stack_picker_mode,
				res.stack_picker_card_id,
				res.stack_picker_ids);
			return;
		case TargetFlowStatus::committed_spell:
		case TargetFlowStatus::committed_equip:
			this->session_->audio.play_sfx(SfxId::spell_cast);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_flashback:
			this->session_->audio.play_sfx(SfxId::flashback_echo);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_ability:
			this->session_->audio.play_sfx(SfxId::ability_activate);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_trigger:
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::committed_sacrifice:
			this->session_->audio.play_sfx(SfxId::creature_die);
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			break;
		case TargetFlowStatus::cancelled:
		case TargetFlowStatus::invalid_target:
		case TargetFlowStatus::ward_mana_shortfall:
		case TargetFlowStatus::failed:
			this->session_->audio.play_sfx(SfxId::ui_back);
			break;
		}

		if (res.trigger_ai_delay)
		{
			this->ai_timer_ = this->current_ai_step_delay();
		}
		if (res.checkpoint_needed)
		{
			this->checkpoint_resume_state();
		}
		if (res.check_match_over)
		{
			this->check_match_finished();
		}
	}

	void DuelState::dispatch_target_tap(const labrador::Vector2F& pos)
	{
		const DuelLayoutRects layout = this->current_layout();
		const auto opp_hits = this->to_slot_hits(
			this->compute_board_slots(ai_player, layout.opp_creature_y));
		const auto plr_hits = this->to_slot_hits(
			this->compute_board_slots(human_player, layout.player_creature_y));
		this->apply_target_flow_result(this->target_flow_.resolve_target_tap(
			this->match_, this->catalog_, human_player,
			pos, layout, opp_hits, plr_hits, this->pending_blocks_));
	}

	void DuelState::dispatch_target_choice(const rules::Target& target)
	{
		if (this->needs_self_target_confirm(target))
		{
			const bool already_armed =
				this->self_target_confirm_armed_ &&
				this->self_target_confirm_timer_ > 0.0f &&
				this->self_target_confirm_target_ == target;
			if (!already_armed)
			{
				this->self_target_confirm_armed_ = true;
				this->self_target_confirm_timer_ = primary_confirm_duration;
				this->self_target_confirm_target_ = target;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Own target! Tap again to confirm", 2.6f);
				return;
			}
		}
		this->clear_self_target_confirm();
		this->apply_target_flow_result(this->target_flow_.resolve_target_choice(
			this->match_, this->catalog_, human_player, target));
	}

	void DuelState::handle_land_fetch_tap(const labrador::Vector2F& pos)
	{
		if (!this->human_needs_land_fetch())
		{
			return;
		}
		const auto& colors = this->match_.pending_land_fetch->available_colors;
		if (colors.empty())
		{
			return;
		}
		const int n = static_cast<int>(colors.size());
		constexpr float btn_w = 38.0f;
		constexpr float btn_h = 44.0f;
		constexpr float gap = 8.0f;
		const float total_w = static_cast<float>(n) * btn_w + static_cast<float>(n - 1) * gap;
		const float start_x = std::floor((logical_width - total_w) * 0.5f);
		const float btn_y = fetch_modal_frame.y + this->clamped_modal_dy(fetch_modal_frame) + 52.0f;
		for (int i = 0; i < n; ++i)
		{
			const labrador::RectangleF pip_rect(
				start_x + static_cast<float>(i) * (btn_w + gap),
				btn_y, btn_w, btn_h);
			if (!contains(pip_rect, pos))
			{
				continue;
			}
			const rules::ManaColor mc = colors[static_cast<std::size_t>(i)];
			if (rules::resolve_land_fetch(this->match_, this->catalog_, human_player, mc))
			{
				this->session_->audio.play_sfx(SfxId::land_tap);
				this->show_toast(std::string("Fetched ") + rules::to_char(mc) + " land (tapped)");
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->check_match_finished();
			}
			return;
		}
	}

	bool DuelState::handle_puzzle_hud_tap(const labrador::Vector2F& pos)
	{
		if (!this->puzzle_mode_)
		{
			return false;
		}
		const DuelLayoutRects layout = this->current_layout();
		if (this->show_puzzle_hint_ && contains(layout.puzzle_hint_overlay, pos))
		{
			this->show_puzzle_hint_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return true;
		}
		if (contains(layout.puzzle_hint_btn, pos))
		{
			this->show_puzzle_hint_ = !this->show_puzzle_hint_;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return true;
		}
		if (contains(layout.puzzle_reset_btn, pos))
		{
			this->menu_confirm_action_ = MenuConfirmAction::puzzle_reset;
			this->menu_confirm_cursor_ = 1;
			this->show_menu_overlay_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return true;
		}
		return false;
	}

	void DuelState::handle_scry_tap(const labrador::Vector2F& pos)
	{
		if (!this->human_needs_scry())
		{
			return;
		}
		const float scry_dy = this->clamped_modal_dy(scry_frame_rect);
		const labrador::RectangleF keep_btn = offset_rect_y(scry_keep_btn, scry_dy);
		const labrador::RectangleF bot_btn = offset_rect_y(scry_bot_btn, scry_dy);
		if (contains(keep_btn, pos))
		{
			if (rules::resolve_scry_choice(this->match_, this->catalog_, human_player, false))
			{
				this->session_->audio.play_sfx(SfxId::scry_chime);
				this->show_toast("Kept on top!");
				this->checkpoint_resume_state();
			}
		}
		else if (contains(bot_btn, pos))
		{
			if (rules::resolve_scry_choice(this->match_, this->catalog_, human_player, true))
			{
				this->session_->audio.play_sfx(SfxId::scry_chime, 0.85f, -0.15f);
				this->show_toast("Sent to bottom");
				this->checkpoint_resume_state();
			}
		}
	}

	bool DuelState::try_activate_human_ability(int perm_id, std::size_t ab_idx)
	{
		const TargetFlowResult res = this->target_flow_.begin_ability(
			this->match_, this->catalog_, human_player, perm_id, ab_idx);
		if (res.status == TargetFlowStatus::noop)
		{
			return false;
		}
		this->apply_target_flow_result(res);
		return res.status == TargetFlowStatus::committed_ability ||
			res.status == TargetFlowStatus::advanced;
	}

	void DuelState::refresh_view()
	{
		const labrador::Vector2F resolution =
			this->session_->app->resolution_manager()->resolution_vec();
		const PortraitView view = compute_portrait_view(resolution);
		this->viewport_ = view.viewport;
		this->camera_ = view.camera;
		this->view_height_ = view.logical_h;
	}

	void DuelState::sync_feedback_snapshots()
	{
		this->last_player_life_ = this->match_.players[human_player].life;
		this->last_opp_life_ = this->match_.players[ai_player].life;
		this->last_player_hand_size_ = this->match_.players[human_player].hand.size();
		this->last_opp_hand_size_ = this->match_.players[ai_player].hand.size();
		this->last_player_gy_size_ = this->match_.players[human_player].graveyard.size();
		this->last_opp_gy_size_ = this->match_.players[ai_player].graveyard.size();
		this->last_player_exile_size_ = this->match_.players[human_player].exile.size();
		this->last_opp_exile_size_ = this->match_.players[ai_player].exile.size();
		this->was_mulligan_phase_ = (this->match_.phase == rules::Phase::mulligan);
		this->last_pending_trigger_count_ = this->match_.pending_triggers.size();
		this->last_player_saga_chapters_ = this->match_.total_saga_chapters[human_player];
		this->last_opp_saga_chapters_ = this->match_.total_saga_chapters[ai_player];

		this->last_stack_ids_.clear();
		this->last_seen_trigger_stack_id_ = 0;
		for (const rules::StackItem& item : this->match_.stack)
		{
			this->last_stack_ids_.push_back(item.stack_id);
			if (item.kind == rules::StackItemKind::triggered_ability &&
				item.stack_id > this->last_seen_trigger_stack_id_)
			{
				this->last_seen_trigger_stack_id_ = item.stack_id;
			}
		}

		this->last_seen_perm_ids_.clear();
		this->last_seen_creature_ids_.clear();
		this->last_perm_damages_.clear();
		this->last_perm_snapshots_.clear();
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			this->last_seen_perm_ids_.push_back(perm.instance_id);
			this->last_perm_damages_.push_back(PermDamageSnapshot{ perm.instance_id, perm.damage });
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			const bool is_creature = (def != nullptr && def->type == rules::CardType::creature);
			if (is_creature)
			{
				this->last_seen_creature_ids_.push_back(perm.instance_id);
			}
			this->last_perm_snapshots_.push_back(PermSnapshot{
				perm.instance_id,
				perm.controller,
				perm.card_id,
				perm.damage,
				is_creature,
				this->board_slot_center_for(perm.controller, perm.instance_id),
			});
		}
	}

	void DuelState::observe_match_feedback()
	{
		bool play_hit = false;
		bool play_draw = false;
		bool play_die = false;
		bool play_trigger = false;
		bool play_saga = false;
		bool any_combat_hit = false;
		bool any_lethal_hit = false;

		const bool reduce_motion = this->session_->save.reduce_motion;
		const PaletteColours& pal = this->session_->palette;
		const DuelLayoutRects layout = this->current_layout();

		auto rect_center = [](const labrador::RectangleF& r) noexcept
		{
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};
		const labrador::Vector2F plr_deck_pos(
			layout.player_counts_rect.x + 24.0f,
			layout.player_counts_rect.y + layout.player_counts_rect.height * 0.5f);
		const labrador::Vector2F opp_deck_pos(
			layout.opp_counts_rect.x + 30.0f,
			layout.opp_counts_rect.y + layout.opp_counts_rect.height * 0.5f);
		const labrador::Vector2F plr_hand_pos = rect_center(layout.hand_area);
		const labrador::Vector2F opp_hand_pos(
			layout.opp_counts_rect.x + 12.0f,
			layout.opp_counts_rect.y + layout.opp_counts_rect.height * 0.5f);
		const labrador::Vector2F plr_gy_pos = rect_center(layout.player_gy_btn_rect);
		const labrador::Vector2F opp_gy_pos = rect_center(layout.opp_gy_btn_rect);
		const labrador::Vector2F plr_exile_pos = rect_center(layout.player_exile_rect);
		const labrador::Vector2F opp_exile_pos = rect_center(layout.opp_exile_rect);
		const labrador::Vector2F stack_pos = rect_center(layout.stack_badge_rect);
		const float plr_life_fx_x = layout.left_handed
			? (layout.player_life_rect.x - 18.0f)
			: (layout.player_life_rect.x + layout.player_life_rect.width + 18.0f);
		const labrador::Vector2F plr_life_fx(
			std::clamp(plr_life_fx_x, 12.0f, logical_width - 12.0f),
			layout.player_life_rect.y + layout.player_life_rect.height * 0.5f);
		const labrador::Vector2F opp_life_fx(
			layout.opp_life_rect.x + layout.opp_life_rect.width * 0.5f,
			layout.opp_life_rect.y + layout.opp_life_rect.height * 0.5f);

		const int cur_p_life = this->match_.players[human_player].life;
		const int cur_o_life = this->match_.players[ai_player].life;
		if (cur_p_life != this->last_player_life_)
		{
			const int delta = cur_p_life - this->last_player_life_;
			this->player_life_flash_ = 0.75f;
			this->vfx_.spawn_floating_text(
				labrador::Vector2F(plr_life_fx.x, plr_life_fx.y - 6.0f),
				(delta > 0 ? "+" : "") + std::to_string(delta),
				delta > 0 ? pal.success : pal.danger);
			if (delta < 0)
			{
				play_hit = true;
				any_combat_hit = true;
				this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f), 0.22f, reduce_motion);
				this->vfx_.spawn_burst(plr_life_fx, pal.danger, 8, 52.0f);
				this->vfx_.spawn_clash_ring(plr_life_fx, pal.danger, 0.24f, 24.0f, reduce_motion);
			}
			else
			{
				this->vfx_.spawn_burst(plr_life_fx, pal.success, 6, 40.0f);
			}
			this->last_player_life_ = cur_p_life;
		}
		if (cur_o_life != this->last_opp_life_)
		{
			const int delta = cur_o_life - this->last_opp_life_;
			this->opp_life_flash_ = 0.75f;
			this->vfx_.spawn_floating_text(
				labrador::Vector2F(opp_life_fx.x, opp_life_fx.y - 2.0f),
				(delta > 0 ? "+" : "") + std::to_string(delta),
				delta > 0 ? pal.success : pal.danger);
			if (delta < 0)
			{
				play_hit = true;
				any_combat_hit = true;
				this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f), 0.22f, reduce_motion);
				this->vfx_.spawn_burst(opp_life_fx, pal.danger, 8, 52.0f);
				this->vfx_.spawn_clash_ring(opp_life_fx, pal.danger, 0.24f, 24.0f, reduce_motion);
			}
			this->last_opp_life_ = cur_o_life;
		}
		if (this->match_.phase != this->last_seen_phase_)
		{
			this->last_seen_phase_ = this->match_.phase;
			this->clear_drag();
			if (this->match_.phase == rules::Phase::combat_attackers)
			{
				this->vfx_.show_phase_banner("DECLARE ATTACKERS", pal.danger, 0.75f);
			}
			else if (this->match_.phase == rules::Phase::combat_blockers)
			{
				this->vfx_.show_phase_banner("DECLARE BLOCKERS", pal.mana_colors[1], 0.75f);
			}
			this->checkpoint_resume_state();
		}

		const bool is_mull = (this->match_.phase == rules::Phase::mulligan);
		const std::size_t cur_hand = this->match_.players[human_player].hand.size();
		const std::size_t cur_opp_hand = this->match_.players[ai_player].hand.size();
		const std::size_t cur_p_gy = this->match_.players[human_player].graveyard.size();
		const std::size_t cur_o_gy = this->match_.players[ai_player].graveyard.size();
		const std::size_t cur_p_ex = this->match_.players[human_player].exile.size();
		const std::size_t cur_o_ex = this->match_.players[ai_player].exile.size();

		const bool p_gy_grew = (cur_p_gy > this->last_player_gy_size_);
		const bool o_gy_grew = (cur_o_gy > this->last_opp_gy_size_);
		const bool p_ex_grew = (cur_p_ex > this->last_player_exile_size_);
		const bool o_ex_grew = (cur_o_ex > this->last_opp_exile_size_);
		const bool p_hand_shrank = (cur_hand < this->last_player_hand_size_);
		const bool o_hand_shrank = (cur_opp_hand < this->last_opp_hand_size_);
		const bool stack_shrank = (this->match_.stack.size() < this->last_stack_ids_.size());

		if (!is_mull && !this->was_mulligan_phase_)
		{
			if (cur_hand > this->last_player_hand_size_)
			{
				play_draw = true;
				const std::size_t drawn = std::min<std::size_t>(3, cur_hand - this->last_player_hand_size_);
				for (std::size_t i = 0; i < drawn; ++i)
				{
					const std::size_t idx = cur_hand - drawn + i;
					const std::string& cid = this->match_.players[human_player].hand[idx];
					this->vfx_.spawn_card_flight(
						plr_deck_pos,
						labrador::Vector2F(plr_hand_pos.x + (static_cast<float>(i) - 0.5f) * 10.0f, plr_hand_pos.y),
						this->flight_colour_for_card(cid),
						this->flight_label_for_card(cid),
						0.22f,
						22.0f,
						reduce_motion);
				}
			}
			if (cur_opp_hand > this->last_opp_hand_size_)
			{
				const std::size_t drawn = std::min<std::size_t>(3, cur_opp_hand - this->last_opp_hand_size_);
				for (std::size_t i = 0; i < drawn; ++i)
				{
					this->vfx_.spawn_card_flight(
						opp_deck_pos,
						opp_hand_pos,
						pal.border,
						"",
						0.20f,
						12.0f,
						reduce_motion);
				}
			}
		}
		this->was_mulligan_phase_ = is_mull;
		this->last_player_hand_size_ = cur_hand;
		this->last_opp_hand_size_ = cur_opp_hand;

		// Check new stack items (hand -> stack or GY -> stack for Flashback).
		std::vector<int> cur_stack_ids;
		cur_stack_ids.reserve(this->match_.stack.size());
		int max_trigger_stack_id = this->last_seen_trigger_stack_id_;
		int spell_flights = 0;
		for (const rules::StackItem& item : this->match_.stack)
		{
			cur_stack_ids.push_back(item.stack_id);
			const bool is_new_item = !contains_id(this->last_stack_ids_, item.stack_id);
			if (is_new_item && item.kind == rules::StackItemKind::spell && spell_flights < 3)
			{
				++spell_flights;
				const labrador::Vector2F src = item.from_flashback
					? (item.controller == human_player ? plr_gy_pos : opp_gy_pos)
					: (item.controller == human_player ? plr_hand_pos : opp_hand_pos);
				this->vfx_.spawn_card_flight(
					src,
					stack_pos,
					item.from_flashback ? pal.accent : this->flight_colour_for_card(item.card_id),
					this->flight_label_for_card(item.card_id),
					0.22f,
					20.0f,
					reduce_motion);
			}
			if (item.kind == rules::StackItemKind::triggered_ability &&
				item.stack_id > this->last_seen_trigger_stack_id_)
			{
				play_trigger = true;
				if (item.stack_id > max_trigger_stack_id)
				{
					max_trigger_stack_id = item.stack_id;
				}
				if (item.source_permanent_id > 0)
				{
					upsert_anim(this->trigger_pulses_, item.source_permanent_id, trigger_pulse_duration);
				}
			}
		}
		this->last_stack_ids_ = std::move(cur_stack_ids);
		this->last_seen_trigger_stack_id_ = max_trigger_stack_id;

		// Check new permanents (ETB pop-in + flight) and damage increases (clash ring).
		std::vector<int> cur_perm_ids;
		std::vector<int> cur_creature_ids;
		std::vector<PermDamageSnapshot> cur_damages;
		std::vector<PermSnapshot> cur_snapshots;
		cur_perm_ids.reserve(this->match_.battlefield.size());
		cur_damages.reserve(this->match_.battlefield.size());
		cur_snapshots.reserve(this->match_.battlefield.size());
		int etb_flights = 0;

		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			cur_perm_ids.push_back(perm.instance_id);
			cur_damages.push_back(PermDamageSnapshot{ perm.instance_id, perm.damage });

			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			const bool is_creature = (def != nullptr && def->type == rules::CardType::creature);
			const labrador::Vector2F slot_center =
				this->board_slot_center_for(perm.controller, perm.instance_id);
			const bool is_new_perm = !contains_id(this->last_seen_perm_ids_, perm.instance_id);
			if (is_creature)
			{
				cur_creature_ids.push_back(perm.instance_id);
				if (is_new_perm)
				{
					upsert_anim(this->perm_pop_ins_, perm.instance_id, pop_in_duration);
				}
			}
			if (is_new_perm && etb_flights < 4)
			{
				++etb_flights;
				const labrador::Vector2F from =
					(perm.controller == human_player) ? plr_hand_pos : opp_hand_pos;
				const labrador::Vector2F to =
					(def != nullptr && def->type == rules::CardType::land)
						? (perm.controller == human_player
							? labrador::Vector2F(90.0f, layout.player_land_y + 13.0f)
							: labrador::Vector2F(176.0f, layout.opp_land_y + 10.0f))
						: slot_center;
				this->vfx_.spawn_card_flight(
					from,
					to,
					this->flight_colour_for_card(perm.card_id),
					this->flight_label_for_card(perm.card_id),
					0.22f,
					18.0f,
					reduce_motion);
			}

			for (const PermDamageSnapshot& prev : this->last_perm_damages_)
			{
				if (prev.instance_id == perm.instance_id && perm.damage > prev.damage)
				{
					upsert_anim(this->perm_flashes_, perm.instance_id, hit_flash_duration);
					play_hit = true;
					any_combat_hit = true;
					const int eff_tough = is_creature
						? rules::effective_toughness(this->match_, perm, this->catalog_)
						: 999;
					const bool lethal_hit = is_creature && (perm.damage >= eff_tough);
					if (lethal_hit)
					{
						any_lethal_hit = true;
					}
					this->vfx_.spawn_clash_ring(
						slot_center,
						lethal_hit ? pal.accent : pal.danger,
						0.24f,
						lethal_hit ? 30.0f : 22.0f,
						reduce_motion);
					break;
				}
			}

			cur_snapshots.push_back(PermSnapshot{
				perm.instance_id,
				perm.controller,
				perm.card_id,
				perm.damage,
				is_creature,
				slot_center,
			});
		}

		// Detect disappeared permanents (creature deaths, graveyard/exile flights).
		int exit_flights = 0;
		bool p_perm_exited = false;
		bool o_perm_exited = false;
		for (const PermSnapshot& snap : this->last_perm_snapshots_)
		{
			if (contains_id(cur_perm_ids, snap.instance_id))
			{
				continue;
			}
			if (snap.controller == human_player) p_perm_exited = true;
			else o_perm_exited = true;

			if (snap.is_creature)
			{
				play_die = true;
				any_lethal_hit = true;
				this->vfx_.spawn_clash_ring(snap.last_center, pal.danger, 0.26f, 30.0f, reduce_motion);
			}
			if (exit_flights < 4)
			{
				const bool to_exile = (snap.controller == human_player) ? p_ex_grew : o_ex_grew;
				const bool to_gy = (snap.controller == human_player) ? p_gy_grew : o_gy_grew;
				if (to_exile || to_gy)
				{
					++exit_flights;
					const labrador::Vector2F dest = to_exile
						? (snap.controller == human_player ? plr_exile_pos : opp_exile_pos)
						: (snap.controller == human_player ? plr_gy_pos : opp_gy_pos);
					this->vfx_.spawn_card_flight(
						snap.last_center,
						dest,
						to_exile ? pal.accent : this->flight_colour_for_card(snap.card_id),
						this->flight_label_for_card(snap.card_id),
						0.22f,
						16.0f,
						reduce_motion);
				}
			}
		}

		// Flights for spells/discards landing in graveyard or exile (Flashback/cast cleanup).
		if (p_ex_grew && !p_perm_exited && !this->match_.players[human_player].exile.empty())
		{
			const std::string& cid = this->match_.players[human_player].exile.back();
			this->vfx_.spawn_card_flight(
				stack_shrank ? stack_pos : plr_hand_pos,
				plr_exile_pos,
				pal.accent,
				this->flight_label_for_card(cid),
				0.22f,
				18.0f,
				reduce_motion);
		}
		else if (p_gy_grew && !p_perm_exited && !this->match_.players[human_player].graveyard.empty())
		{
			const std::string& cid = this->match_.players[human_player].graveyard.back();
			const labrador::Vector2F src = (stack_shrank || !p_hand_shrank) ? stack_pos : plr_hand_pos;
			this->vfx_.spawn_card_flight(
				src,
				plr_gy_pos,
				this->flight_colour_for_card(cid),
				this->flight_label_for_card(cid),
				0.22f,
				16.0f,
				reduce_motion);
		}
		if (o_ex_grew && !o_perm_exited && !this->match_.players[ai_player].exile.empty())
		{
			const std::string& cid = this->match_.players[ai_player].exile.back();
			this->vfx_.spawn_card_flight(
				stack_shrank ? stack_pos : opp_hand_pos,
				opp_exile_pos,
				pal.accent,
				this->flight_label_for_card(cid),
				0.22f,
				16.0f,
				reduce_motion);
		}
		else if (o_gy_grew && !o_perm_exited && !this->match_.players[ai_player].graveyard.empty())
		{
			const std::string& cid = this->match_.players[ai_player].graveyard.back();
			const labrador::Vector2F src = (stack_shrank || !o_hand_shrank) ? stack_pos : opp_hand_pos;
			this->vfx_.spawn_card_flight(
				src,
				opp_gy_pos,
				this->flight_colour_for_card(cid),
				this->flight_label_for_card(cid),
				0.22f,
				14.0f,
				reduce_motion);
		}

		this->last_player_gy_size_ = cur_p_gy;
		this->last_opp_gy_size_ = cur_o_gy;
		this->last_player_exile_size_ = cur_p_ex;
		this->last_opp_exile_size_ = cur_o_ex;
		this->last_seen_perm_ids_ = std::move(cur_perm_ids);
		this->last_seen_creature_ids_ = std::move(cur_creature_ids);
		this->last_perm_damages_ = std::move(cur_damages);
		this->last_perm_snapshots_ = std::move(cur_snapshots);

		// Detect newly queued triggered abilities.
		const std::size_t cur_pending = this->match_.pending_triggers.size();
		if (cur_pending > this->last_pending_trigger_count_)
		{
			play_trigger = true;
			const auto& newest = this->match_.pending_triggers.back();
			if (newest.source_permanent_id > 0)
			{
				upsert_anim(this->trigger_pulses_, newest.source_permanent_id, trigger_pulse_duration);
			}
		}
		this->last_pending_trigger_count_ = cur_pending;

		if (this->match_.total_saga_chapters[human_player] > this->last_player_saga_chapters_ ||
			this->match_.total_saga_chapters[ai_player] > this->last_opp_saga_chapters_)
		{
			this->last_player_saga_chapters_ = this->match_.total_saga_chapters[human_player];
			this->last_opp_saga_chapters_ = this->match_.total_saga_chapters[ai_player];
			int latest_chapter = 0;
			for (auto it = this->match_.stack.rbegin(); it != this->match_.stack.rend(); ++it)
			{
				if (it->saga_chapter > 0)
				{
					latest_chapter = it->saga_chapter;
					break;
				}
			}
			const std::string banner = (latest_chapter > 0)
				? ("SAGA CH. " + format_roman_numeral(latest_chapter))
				: "SAGA CHAPTER";
			this->vfx_.show_phase_banner(banner, pal.accent, 0.95f);
			play_saga = true;
		}

		if (play_saga)
		{
			this->session_->audio.play_sfx(SfxId::saga_chime);
		}
		if (play_trigger)
		{
			this->session_->audio.play_sfx(SfxId::trigger_chime);
		}
		if (play_hit)
		{
			this->session_->audio.play_sfx(SfxId::hit_damage);
		}
		if (play_die)
		{
			this->session_->audio.play_sfx(SfxId::creature_die);
		}
		if (play_draw)
		{
			this->session_->audio.play_sfx(SfxId::card_draw);
		}
		if (any_lethal_hit)
		{
			this->session_->trigger_rumble(0.45f, 0.28f, 0.12f);
		}
		else if (any_combat_hit)
		{
			this->session_->trigger_rumble(0.28f, 0.16f, 0.08f);
		}
	}

	void DuelState::start_match(std::uint64_t seed)
	{
		this->resumed_from_snapshot_ = false;
		this->resumed_match_state_.reset();
		this->show_puzzle_hint_ = false;

		if (this->puzzle_mode_)
		{
			this->match_ = rules::create_puzzle_match(world::to_rules_puzzle_spec(this->puzzle_));
			this->player_deck_name_ = "Puzzle";
			this->player_deck_cards_.clear();
			this->opp_deck_cards_.clear();
		}
		else if (this->tutorial_mode_)
		{
			TutorialDuelSetup setup;
			this->match_ = create_tutorial_match(this->session_->pack, setup);
			this->npc_ = setup.tutor_npc;
			this->player_deck_name_ = "Practice Deck";
			this->seed_ = setup.seed;
			if (this->match_.players[0].hand.empty() && this->match_.players[0].library.empty())
			{
				const std::vector<std::string> d0 = world::resolve_active_player_deck(
					this->session_->save,
					this->session_->pack,
					&this->player_deck_name_);
				const world::DeckDef* npc_deck =
					world::find_deck(this->session_->pack, this->npc_.deck_id);
				const std::vector<std::string> d1 =
					npc_deck != nullptr ? world::expand_deck(*npc_deck) : d0;
				this->match_ = rules::create_match_with_mulligan(
					d0, d1, seed, human_player,
					this->session_->pack.max_creature_slots,
					this->session_->pack.max_support_slots);
			}
		}
		else
		{
			const std::vector<std::string> d0 = !this->player_deck_cards_.empty()
				? this->player_deck_cards_
				: world::resolve_active_player_deck(
					this->session_->save,
					this->session_->pack,
					&this->player_deck_name_);
			std::vector<std::string> d1 = this->opp_deck_cards_;
			if (d1.empty())
			{
				const world::DeckDef* npc_deck = world::find_deck(this->session_->pack, this->npc_.deck_id);
				d1 = npc_deck != nullptr ? world::expand_deck(*npc_deck) : std::vector<std::string>{};
			}
			this->player_deck_cards_ = d0;
			this->opp_deck_cards_ = d1;

			this->match_ = rules::create_match_with_mulligan(
				d0, d1, seed, human_player,
				this->session_->pack.max_creature_slots,
				this->session_->pack.max_support_slots,
				this->modifier_);
		}
		this->selected_hand_index_.reset();
		this->target_flow_.reset();
		this->pending_attackers_.clear();
		this->pending_blocks_.clear();
		this->selected_blocker_id_ = -1;
		this->selected_attacker_stack_card_id_.clear();
		this->clear_drag();
		this->session_->stop_rumble();
		this->show_stack_popup_ = false;
		this->stack_page_ = 0;
		this->close_stack_picker();
		this->show_graveyard_modal_ = false;
		this->graveyard_owner_ = human_player;
		this->graveyard_page_ = 0;
		this->show_support_modal_ = false;
		this->support_owner_ = human_player;
		this->support_page_ = 0;
		this->show_log_modal_ = false;
		this->log_page_ = 0;
		this->show_rules_help_ = false;
		this->show_menu_overlay_ = false;
		this->menu_confirm_action_ = MenuConfirmAction::none;
		this->menu_confirm_cursor_ = 1;
		this->clear_primary_confirm();
		this->clear_self_target_confirm();
		this->close_inspector();
		this->ai_timer_ = this->current_ai_step_delay();
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->player_life_flash_ = 0.0f;
		this->opp_life_flash_ = 0.0f;
		this->perm_flashes_.clear();
		this->perm_pop_ins_.clear();
		this->trigger_pulses_.clear();
		this->result_recorded_ = false;
		this->last_reward_ = {};
		this->last_progression_ = {};
		this->result_wrapped_quote_.clear();
		this->result_bonus_pack_name_.clear();
		this->sync_feedback_snapshots();
		if (this->puzzle_mode_)
		{
			this->show_toast(
				"Win in " + std::to_string(this->puzzle_.turn_limit) + " turn(s)!", 2.4f);
		}
		else
		{
			this->show_toast("Keep or Mulligan", 2.0f);
			this->checkpoint_resume_state();
		}
	}

	void DuelState::leave_to_club_hall()
	{
		this->clear_drag();
		this->session_->stop_rumble();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->session_->audio.request_bgm(BgmTrack::club);
		this->context()->pop();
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
		if (this->puzzle_mode_)
		{
			if (this->on_complete_)
			{
				this->last_reward_ = this->on_complete_(outcome);
			}
			else if (outcome > 0)
			{
				const int earned = world::mark_puzzle_solved(
					this->session_->save, this->session_->pack, this->puzzle_.id);
				this->last_reward_.currency_earned = earned;
				this->session_->persist_save();
			}
		}
		else if (!this->tutorial_mode_ && this->on_complete_)
		{
			this->last_reward_ = this->on_complete_(outcome);
		}
		if (!this->tutorial_mode_ && !this->telemetry_reported_)
		{
			this->telemetry_reported_ = true;
			world::DuelTelemetry tel;
			tel.damage_dealt = this->match_.total_damage_dealt[human_player];
			tel.spells_cast = this->match_.total_spells_cast[human_player];
			tel.creatures_summoned = this->match_.total_creatures_summoned[human_player];
			tel.final_player_life = this->match_.players[human_player].life;
			tel.mono_color_deck = !this->puzzle_mode_ &&
				world::is_deck_mono_color(this->player_deck_cards_, this->session_->pack);
			tel.cyclings = this->match_.total_cyclings[human_player];
			tel.flashbacks = this->match_.total_flashbacks[human_player];
			tel.saga_chapters = this->match_.total_saga_chapters[human_player];
			tel.modifier = this->match_.modifier;

			if (this->on_telemetry_)
			{
				this->on_telemetry_(tel);
			}

			world::BountyMatchReport report;
			report.won = (outcome > 0);
			report.is_puzzle = this->puzzle_mode_;
			report.is_skirmish = this->skirmish_mode_;
			report.is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
			report.is_limited = (this->resume_kind_ == DuelResumeKind::limited);
			report.is_rematch = this->rematch_mode_;
			report.mono_color_deck = tel.mono_color_deck;
			report.final_player_life = tel.final_player_life;
			report.spells_cast = tel.spells_cast;
			report.creatures_summoned = tel.creatures_summoned;
			report.damage_dealt = tel.damage_dealt;
			report.cyclings = tel.cyclings;
			report.flashbacks = tel.flashbacks;
			report.saga_chapters = tel.saga_chapters;
			report.modifier = tel.modifier;

			this->last_progression_ = world::apply_post_duel_progression(
				this->session_->save,
				this->session_->pack,
				report,
				outcome > 0);
			this->session_->persist_save();

			const bool has_ach = !this->last_progression_.achievements.newly_unlocked_ids.empty();
			const bool has_bounty = (this->last_progression_.bounties.completed_count > 0);
			if (has_ach && has_bounty)
			{
				const std::string& first_id = this->last_progression_.achievements.newly_unlocked_ids.front();
				const world::AchievementDef* adef = world::find_achievement(first_id);
				const std::string name = adef != nullptr ? adef->name : first_id;
				this->show_toast(
					"Ach: " + name + " | Bounty ready — claim at Bounty Board",
					3.8f);
			}
			else if (has_ach)
			{
				const std::string& first_id = this->last_progression_.achievements.newly_unlocked_ids.front();
				const world::AchievementDef* adef = world::find_achievement(first_id);
				const std::string name = adef != nullptr ? adef->name : first_id;
				this->show_toast("Achievement: " + name, 3.2f);
			}
			else if (has_bounty)
			{
				this->show_toast(
					"Bounty ready! Claim at Bounty Board (+" +
						std::to_string(this->last_progression_.bounties.total_reward_currency) + ")",
					3.4f);
			}
		}

		// Match finished (win/loss/draw/forfeit) -> clear duel resume checkpoint.
		// For Limited and Tournament duels with an on_complete_ handler, that handler
		// already persisted the updated post-round state or cleared the snapshot on finish.
		if ((this->resume_kind_ == DuelResumeKind::limited ||
			this->resume_kind_ == DuelResumeKind::tournament) &&
			this->on_complete_)
		{
			this->resumed_limited_run_.reset();
			this->resumed_tournament_.reset();
			this->resumed_cup_modifier_ = rules::DuelModifier::none;
		}
		else
		{
			this->resumed_limited_run_.reset();
			this->resumed_tournament_.reset();
			this->resumed_cup_modifier_ = rules::DuelModifier::none;
			this->clear_duel_resume_checkpoint();
		}

		const labrador::RenderResources* resources = this->session_->app->render_resources();
		const std::string& line = (outcome > 0)
			? this->npc_.victory_line
			: ((outcome < 0) ? this->npc_.defeat_line : std::string{});
		this->result_wrapped_quote_ = line.empty()
			? std::string{}
			: wrap_ui_text(*resources, this->session_->small_font, line, 218.0f, this->camera_.scale);

		this->result_bonus_pack_name_.clear();
		if (this->last_reward_.bonus_booster_id.has_value())
		{
			if (const world::BoosterDef* booster = world::find_booster(
				this->session_->pack, *this->last_reward_.bonus_booster_id))
			{
				this->result_bonus_pack_name_ = booster->name;
			}
			else
			{
				this->result_bonus_pack_name_ = *this->last_reward_.bonus_booster_id;
			}
		}

		const bool unlocked_ach = !this->last_progression_.achievements.newly_unlocked_ids.empty();
		const bool done_bounty = (this->last_progression_.bounties.completed_count > 0);
		if (outcome > 0)
		{
			this->session_->trigger_rumble(0.50f, 0.35f, 0.18f);
			if (this->puzzle_mode_)
			{
				this->session_->audio.play_sfx(SfxId::puzzle_clear_jingle);
			}
			else if (unlocked_ach)
			{
				this->session_->audio.play_sfx(SfxId::achievement_fanfare);
			}
			else if (done_bounty)
			{
				this->session_->audio.play_sfx(SfxId::bounty_complete);
			}
			else if (this->last_reward_.new_badge_name.has_value())
			{
				this->session_->audio.play_sfx(SfxId::badge_jingle);
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::victory_fanfare);
			}
		}
		else if (unlocked_ach)
		{
			this->session_->audio.play_sfx(SfxId::achievement_fanfare);
		}
		else if (done_bounty)
		{
			this->session_->audio.play_sfx(SfxId::bounty_complete);
		}
		else if (outcome < 0)
		{
			this->session_->audio.play_sfx(SfxId::defeat_sting);
		}

		this->target_flow_.reset();
		this->selected_hand_index_.reset();
		this->selected_attacker_stack_card_id_.clear();
		this->clear_drag();
		this->show_puzzle_hint_ = false;
		this->show_stack_popup_ = false;
		this->close_stack_picker();
		this->show_graveyard_modal_ = false;
		this->show_support_modal_ = false;
		this->show_log_modal_ = false;
		this->show_rules_help_ = false;
		this->show_menu_overlay_ = false;
		this->menu_confirm_action_ = MenuConfirmAction::none;
		this->menu_confirm_cursor_ = 1;
		this->clear_primary_confirm();
	}

	void DuelState::open_inspector(
		const std::string& card_id,
		int perm_id,
		std::string stack_summary)
	{
		const rules::CardDef* def = this->catalog_.find(card_id);
		if (def == nullptr)
		{
			return;
		}
		const labrador::RenderResources* resources = this->session_->app->render_resources();
		this->inspected_card_id_ = card_id;
		this->inspected_perm_id_ = perm_id;
		this->inspected_stack_summary_ = std::move(stack_summary);
		this->inspected_attached_summary_ = (perm_id >= 0)
			? this->format_attached_summary(perm_id)
			: std::string{};
		this->inspected_wrapped_rules_ = wrap_ui_text(
			*resources, this->session_->mono_font, def->rules_text, 218.0f, this->camera_.scale);
		this->inspected_wrapped_flavor_ = wrap_ui_text(
			*resources, this->session_->small_font, def->flavor_text, 218.0f, this->camera_.scale);
	}

	void DuelState::close_inspector()
	{
		this->inspected_card_id_.reset();
		this->inspected_perm_id_ = -1;
		this->inspected_stack_summary_.clear();
		this->inspected_attached_summary_.clear();
		this->inspected_wrapped_rules_.clear();
		this->inspected_wrapped_flavor_.clear();
	}

	void DuelState::open_stack_picker(
		StackPickerMode mode,
		const std::string& card_id,
		std::vector<int> ids)
	{
		this->stack_picker_mode_ = mode;
		this->stack_picker_card_id_ = card_id;
		this->stack_picker_ids_ = std::move(ids);
		this->stack_picker_page_ = 0;
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void DuelState::close_stack_picker()
	{
		this->stack_picker_mode_ = StackPickerMode::none;
		this->stack_picker_card_id_.clear();
		this->stack_picker_ids_.clear();
		this->stack_picker_page_ = 0;
	}

	void DuelState::open_graveyard_modal(int owner)
	{
		this->clear_primary_confirm();
		this->graveyard_owner_ = (owner == ai_player) ? ai_player : human_player;
		this->graveyard_page_ = 0;
		this->show_graveyard_modal_ = true;
		this->show_support_modal_ = false;
		this->show_log_modal_ = false;
		this->show_rules_help_ = false;
		this->show_stack_popup_ = false;
		this->close_stack_picker();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void DuelState::open_support_modal(int owner)
	{
		this->clear_primary_confirm();
		this->support_owner_ = (owner == ai_player) ? ai_player : human_player;
		this->support_page_ = 0;
		this->show_support_modal_ = true;
		this->show_graveyard_modal_ = false;
		this->show_log_modal_ = false;
		this->show_rules_help_ = false;
		this->show_stack_popup_ = false;
		this->close_stack_picker();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void DuelState::open_log_modal()
	{
		this->clear_primary_confirm();
		this->log_page_ = 0;
		this->show_log_modal_ = true;
		this->show_graveyard_modal_ = false;
		this->show_support_modal_ = false;
		this->show_rules_help_ = false;
		this->show_stack_popup_ = false;
		this->close_stack_picker();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	bool DuelState::can_toggle_utility_modal() const noexcept
	{
		return !rules::match_over(this->match_) &&
			!this->show_menu_overlay_ &&
			!this->inspected_card_id_.has_value() &&
			!this->human_needs_scry() &&
			!this->human_needs_land_fetch() &&
			!this->human_needs_forced_sacrifice() &&
			!this->human_needs_forced_discard() &&
			!this->target_flow_.awaits_modal_overlay() &&
			!this->target_flow_.awaiting_sac_perm() &&
			!this->target_flow_.awaiting_discard_hand() &&
			this->stack_picker_mode_ == StackPickerMode::none &&
			!(this->show_stack_popup_ && this->target_flow_.counter_target_mode());
	}

	void DuelState::toggle_rules_help()
	{
		this->clear_primary_confirm();
		if (this->show_rules_help_)
		{
			this->show_rules_help_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		this->show_rules_help_ = true;
		this->show_log_modal_ = false;
		this->show_support_modal_ = false;
		this->show_graveyard_modal_ = false;
		this->show_stack_popup_ = false;
		this->close_stack_picker();
		this->session_->audio.play_sfx(SfxId::ui_tap);
	}

	void DuelState::close_top_modal()
	{
		if (this->inspected_card_id_.has_value())
		{
			this->close_inspector();
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->show_menu_overlay_)
		{
			if (this->menu_confirm_action_ != MenuConfirmAction::none)
			{
				this->menu_confirm_action_ = MenuConfirmAction::none;
				this->menu_confirm_cursor_ = 1;
			}
			else
			{
				this->show_menu_overlay_ = false;
			}
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->show_rules_help_)
		{
			this->show_rules_help_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->show_log_modal_)
		{
			this->show_log_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->show_support_modal_)
		{
			this->show_support_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->show_graveyard_modal_)
		{
			this->show_graveyard_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->stack_picker_mode_ != StackPickerMode::none)
		{
			this->close_stack_picker();
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->show_stack_popup_)
		{
			this->show_stack_popup_ = false;
			if (this->target_flow_.counter_target_mode())
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Counter cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
		}
		else if (this->target_flow_.state().active)
		{
			this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
		}
	}

	bool DuelState::human_needs_trigger_target() const noexcept
	{
		return this->target_flow_.active_mode(this->match_, human_player) == TargetingMode::trigger_target;
	}

	bool DuelState::ai_needs_trigger_target() const noexcept
	{
		return rules::needs_trigger_target(this->match_) &&
			this->match_.pending_triggers.front().controller == ai_player;
	}

	std::vector<int> DuelState::support_perm_ids_for(int controller) const
	{
		std::vector<int> ids;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			if (def != nullptr &&
				(def->type == rules::CardType::artifact ||
					def->type == rules::CardType::enchantment))
			{
				ids.push_back(perm.instance_id);
			}
		}
		return ids;
	}

	int DuelState::attached_count_for(int perm_id) const noexcept
	{
		int count = 0;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.attached_to == perm_id)
			{
				++count;
			}
		}
		return count;
	}

	std::string DuelState::format_attached_summary(int perm_id) const
	{
		const rules::Permanent* self = rules::find_permanent(this->match_, perm_id);
		if (self == nullptr)
		{
			return {};
		}
		if (self->attached_to != 0)
		{
			const rules::Permanent* host = rules::find_permanent(this->match_, self->attached_to);
			const rules::CardDef* hdef = host != nullptr ? this->catalog_.find(host->card_id) : nullptr;
			if (hdef != nullptr)
			{
				return "On: " + hdef->name;
			}
			return "On: #" + std::to_string(self->attached_to);
		}
		std::string names;
		for (const rules::Permanent& other : this->match_.battlefield)
		{
			if (other.attached_to != perm_id)
			{
				continue;
			}
			const rules::CardDef* odef = this->catalog_.find(other.card_id);
			if (!names.empty())
			{
				names += ", ";
			}
			names += (odef != nullptr ? odef->name : other.card_id);
		}
		if (!names.empty())
		{
			return "Attached: " + names;
		}
		return {};
	}

	std::string DuelState::format_stack_target_line(const rules::StackItem& item) const
	{
		std::string detail;
		if ((item.kind == rules::StackItemKind::triggered_ability ||
			item.kind == rules::StackItemKind::activated_ability) &&
			item.source_permanent_id > 0)
		{
			detail += "Src#" + std::to_string(item.source_permanent_id);
		}

		if (item.target.kind == rules::TargetKind::player)
		{
			if (!detail.empty()) detail += " -> ";
			detail += (item.target.id == human_player) ? "Target: You" : "Target: Opp";
		}
		else if (item.target.kind == rules::TargetKind::permanent)
		{
			if (!detail.empty()) detail += " -> ";
			const rules::Permanent* perm = rules::find_permanent(this->match_, item.target.id);
			const rules::CardDef* tdef = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
			detail += "Target: " + (tdef != nullptr ? tdef->name : ("#" + std::to_string(item.target.id)));
		}
		else if (item.target.kind == rules::TargetKind::stack_item)
		{
			if (!detail.empty()) detail += " -> ";
			std::string spell_name = "Spell#" + std::to_string(item.target.id);
			for (const rules::StackItem& s : this->match_.stack)
			{
				if (s.stack_id == item.target.id)
				{
					const rules::CardDef* sdef = this->catalog_.find(s.card_id);
					if (sdef != nullptr)
					{
						spell_name += " (" + sdef->name + ")";
					}
					break;
				}
			}
			detail += "Target: " + spell_name;
		}
		else if (item.kind == rules::StackItemKind::triggered_ability)
		{
			const std::string eff = effect_short_summary(item.trigger_effect);
			if (!eff.empty())
			{
				if (!detail.empty()) detail += " | ";
				detail += eff;
			}
		}
		else if (item.kind == rules::StackItemKind::activated_ability)
		{
			if (!detail.empty()) detail += " | ";
			detail += "Equip";
		}
		else
		{
			const rules::CardDef* sdef = this->catalog_.find(item.card_id);
			if (sdef != nullptr && sdef->type != rules::CardType::creature)
			{
				detail = effect_short_summary(sdef->effect);
			}
		}
		return detail;
	}

	std::vector<DuelState::CardLayoutItem> DuelState::compute_hand_layout() const
	{
		std::vector<CardLayoutItem> items;
		const auto& hand = this->match_.players[human_player].hand;
		const std::vector<labrador::RectangleF> rects = compute_duel_hand_rects(
			hand.size(),
			this->view_height_,
			this->selected_hand_index_,
			this->safe_top_,
			this->safe_bottom_);
		items.reserve(rects.size());
		for (std::size_t i = 0; i < rects.size(); ++i)
		{
			items.push_back(CardLayoutItem{ i, rects[i] });
		}
		return items;
	}

	std::vector<labrador::RectangleF> DuelState::compute_slot_frames(float y) const
	{
		return compute_duel_slot_frames(
			y,
			this->match_.max_creature_slots,
			this->current_layout().slot_height);
	}

	std::vector<DuelState::BoardSlotItem> DuelState::compute_board_slots(
		int controller,
		float y) const
	{
		std::vector<BoardSlotItem> slots;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller != controller)
			{
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(perm.card_id);
			if (def == nullptr || def->type != rules::CardType::creature)
			{
				continue;
			}
			if (perm.is_token)
			{
				bool merged = false;
				for (BoardSlotItem& slot : slots)
				{
					if (slot.is_token_stack && slot.card_id == perm.card_id)
					{
						slot.instance_ids.push_back(perm.instance_id);
						merged = true;
						break;
					}
				}
				if (!merged)
				{
					BoardSlotItem slot;
					slot.is_token_stack = true;
					slot.card_id = perm.card_id;
					slot.instance_ids.push_back(perm.instance_id);
					slots.push_back(std::move(slot));
				}
			}
			else
			{
				BoardSlotItem slot;
				slot.is_token_stack = false;
				slot.card_id = perm.card_id;
				slot.instance_ids.push_back(perm.instance_id);
				slots.push_back(std::move(slot));
			}
		}

		const std::vector<labrador::RectangleF> frames = this->compute_slot_frames(y);
		if (slots.size() > frames.size())
		{
			slots.resize(frames.size());
		}

		for (std::size_t i = 0; i < slots.size(); ++i)
		{
			labrador::RectangleF rect = frames[i];
			bool committed_atk = false;
			bool pending_atk = false;
			for (const int perm_id : slots[i].instance_ids)
			{
				if (contains_id(this->match_.combat.attackers, perm_id))
				{
					committed_atk = true;
					break;
				}
				if (controller == human_player && contains_id(this->pending_attackers_, perm_id))
				{
					pending_atk = true;
				}
			}
			if (committed_atk)
			{
				rect.y += (controller == human_player) ? -6.0f : 6.0f;
			}
			else if (pending_atk)
			{
				rect.y += -3.0f;
			}
			slots[i].rect = rect;
		}
		return slots;
	}

	TokenStackVisual DuelState::summarize_token_stack(const BoardSlotItem& slot) const
	{
		TokenStackVisual vis;
		vis.total_count = static_cast<int>(slot.instance_ids.size());
		if (slot.instance_ids.empty())
		{
			return vis;
		}
		const rules::CardDef* def = this->catalog_.find(slot.card_id);
		const bool has_haste = def != nullptr && def->keywords.has(rules::Keyword::haste);
		const auto& active_blocks = this->pending_blocks_.empty()
			? this->match_.combat.blocks
			: this->pending_blocks_;

		for (const int id : slot.instance_ids)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, id);
			if (perm == nullptr)
			{
				continue;
			}
			if (!perm->tapped)
			{
				++vis.untapped_count;
				if (!perm->summoning_sick || has_haste)
				{
					++vis.ready_count;
				}
			}
			if (contains_id(this->match_.combat.attackers, id) ||
				contains_id(this->pending_attackers_, id))
			{
				++vis.attacking_count;
			}
			bool is_blk = false;
			bool is_blocked = contains_id(this->match_.combat.blocked_attackers, id);
			for (const auto& b : active_blocks)
			{
				if (b.blocker_id == id)
				{
					is_blk = true;
				}
				if (b.attacker_id == id)
				{
					is_blocked = true;
				}
			}
			if (is_blk)
			{
				++vis.blocking_count;
			}
			if (is_blocked)
			{
				++vis.blocked_count;
			}
			vis.max_plus_counters = std::max(vis.max_plus_counters, perm->plus_one_counters);
			vis.max_damage = std::max(vis.max_damage, perm->damage);
		}
		vis.has_mixed_stats = false;
		if (slot.instance_ids.size() > 1)
		{
			const rules::Permanent* first = rules::find_permanent(this->match_, slot.instance_ids.front());
			if (first != nullptr)
			{
				for (std::size_t i = 1; i < slot.instance_ids.size(); ++i)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, slot.instance_ids[i]);
					if (p == nullptr) continue;
					if (p->damage != first->damage ||
						p->plus_one_counters != first->plus_one_counters ||
						p->temp_power != first->temp_power ||
						p->temp_toughness != first->temp_toughness)
					{
						vis.has_mixed_stats = true;
						break;
					}
				}
			}
		}
		return vis;
	}

	int DuelState::representative_perm_id(const BoardSlotItem& slot) const noexcept
	{
		if (slot.instance_ids.empty())
		{
			return -1;
		}
		int best_id = slot.instance_ids.front();
		int best_score = -1;
		for (const int id : slot.instance_ids)
		{
			const rules::Permanent* perm = rules::find_permanent(this->match_, id);
			if (perm == nullptr) continue;
			const int score = perm->plus_one_counters * 10 + perm->temp_power * 4 +
				perm->temp_toughness * 4 + perm->damage;
			if (score > best_score)
			{
				best_score = score;
				best_id = id;
			}
		}
		return best_id;
	}

	std::string DuelState::format_token_stack_summary(const BoardSlotItem& slot) const
	{
		const TokenStackVisual vis = this->summarize_token_stack(slot);
		std::string s = "x" + std::to_string(vis.total_count) +
			" | " + std::to_string(vis.ready_count) + " rdy";
		if (vis.attacking_count > 0)
		{
			s += " | " + std::to_string(vis.attacking_count) + " atk";
		}
		else if (vis.blocking_count > 0)
		{
			s += " | " + std::to_string(vis.blocking_count) + " blk";
		}
		else if (vis.untapped_count < vis.total_count)
		{
			s += " | " + std::to_string(vis.total_count - vis.untapped_count) + " tap";
		}
		return s;
	}

	std::vector<int> DuelState::eligible_stack_attackers(const std::string& card_id) const
	{
		std::vector<int> eligible;
		for (const rules::Permanent& perm : this->match_.battlefield)
		{
			if (perm.controller == human_player &&
				perm.is_token &&
				perm.card_id == card_id &&
				rules::can_attack(this->match_, perm, this->catalog_))
			{
				eligible.push_back(perm.instance_id);
			}
		}
		std::sort(eligible.begin(), eligible.end(),
			[this](int a, int b) noexcept
			{
				const rules::Permanent* pa = rules::find_permanent(this->match_, a);
				const rules::Permanent* pb = rules::find_permanent(this->match_, b);
				const int pw_a = (pa != nullptr) ? rules::effective_power(this->match_, *pa, this->catalog_) : 0;
				const int pw_b = (pb != nullptr) ? rules::effective_power(this->match_, *pb, this->catalog_) : 0;
				if (pw_a != pw_b)
				{
					return pw_a > pw_b;
				}
				return a < b;
			});
		return eligible;
	}

	void DuelState::adjust_attacker_stack(
		const std::string& card_id,
		int delta,
		bool toggle_all)
	{
		const std::vector<int> eligible = this->eligible_stack_attackers(card_id);
		if (eligible.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Tokens can't attack");
			return;
		}
		int current = 0;
		for (const int id : eligible)
		{
			if (contains_id(this->pending_attackers_, id))
			{
				++current;
			}
		}

		int next = current;
		const int max_n = static_cast<int>(eligible.size());
		if (toggle_all)
		{
			next = (current == max_n) ? 0 : max_n;
		}
		else if (delta > 0)
		{
			next = (current >= max_n) ? 0 : (current + delta);
		}
		else if (delta < 0)
		{
			next = std::max(0, current + delta);
		}

		// Rebuild pending attackers for this stack cleanly.
		this->pending_attackers_.erase(
			std::remove_if(this->pending_attackers_.begin(), this->pending_attackers_.end(),
				[&eligible](int id) { return contains_id(eligible, id); }),
			this->pending_attackers_.end());
		for (int i = 0; i < next && i < max_n; ++i)
		{
			this->pending_attackers_.push_back(eligible[static_cast<std::size_t>(i)]);
		}

		const rules::CardDef* def = this->catalog_.find(card_id);
		const std::string label = def != nullptr ? def->name : card_id;
		this->session_->audio.play_sfx(next >= current ? SfxId::ui_tap : SfxId::ui_back);
		this->show_toast("Attacking: " + std::to_string(next) + "/" +
			std::to_string(max_n) + " " + label);
	}

	std::vector<DuelState::CombatTradeBadge> DuelState::compute_combat_trade_badges(
		const std::vector<rules::BlockAssignment>& active_blocks) const
	{
		std::vector<CombatTradeBadge> badges;
		if (this->match_.phase != rules::Phase::combat_blockers ||
			this->match_.combat.attackers.empty())
		{
			return badges;
		}
		const auto previews = rules::preview_combat_outcomes(
			this->match_, this->catalog_, this->match_.combat.attackers, active_blocks);
		for (const rules::CombatOutcomePreview& pv : previews)
		{
			if (pv.blocker_ids.empty())
			{
				continue;
			}
			const bool kills_any = !pv.dead_blocker_ids.empty();
			const std::string atk_label = format_combat_trade_badge(
				pv.attacker_dies, kills_any, pv.trample_damage_to_player);
			if (!atk_label.empty())
			{
				const rules::Permanent* atk_perm = rules::find_permanent(this->match_, pv.attacker_id);
				const bool human_atk = (atk_perm != nullptr && atk_perm->controller == human_player);
				const bool is_trmp = (pv.trample_damage_to_player > 0);
				const bool is_trade = !is_trmp && pv.attacker_dies && kills_any;
				const bool is_good = (!is_trade && !is_trmp)
					? (human_atk ? kills_any : pv.attacker_dies)
					: (is_trmp && human_atk);
				const bool is_danger = (!is_trade && !is_good);
				badges.push_back(CombatTradeBadge{
					pv.attacker_id,
					atk_label,
					is_danger,
					is_trade,
					is_good,
					is_trmp,
				});
			}

			for (const int blk_id : pv.blocker_ids)
			{
				const bool blk_dies = contains_id(pv.dead_blocker_ids, blk_id);
				const std::string blk_label = format_combat_trade_badge(
					blk_dies, pv.attacker_dies, 0);
				if (!blk_label.empty())
				{
					const rules::Permanent* blk_perm = rules::find_permanent(this->match_, blk_id);
					const bool human_blk = (blk_perm != nullptr && blk_perm->controller == human_player);
					const bool is_trade = blk_dies && pv.attacker_dies;
					const bool is_good = !is_trade && (human_blk ? pv.attacker_dies : blk_dies);
					const bool is_danger = !is_trade && !is_good;
					badges.push_back(CombatTradeBadge{
						blk_id,
						blk_label,
						is_danger,
						is_trade,
						is_good,
						false,
					});
				}
			}
		}
		return badges;
	}

	std::vector<DuelLandBadge> DuelState::compute_land_badges(
		int controller,
		const DuelLayoutRects& layout) const
	{
		const std::vector<int> auto_preview = (controller == human_player)
			? this->target_flow_.auto_tap_preview(
				this->match_, this->catalog_, human_player, this->selected_hand_index_)
			: std::vector<int>{};
		return compute_duel_land_badges(
			this->match_, this->catalog_, controller, human_player, layout, auto_preview);
	}

	void DuelState::clear_primary_confirm() noexcept
	{
		this->primary_confirm_armed_ = false;
		this->primary_confirm_timer_ = 0.0f;
	}

	bool DuelState::primary_action_has_playable_land() const noexcept
	{
		if (this->match_.active_player != human_player ||
			this->match_.priority_player != human_player ||
			!this->match_.stack.empty() ||
			(this->match_.phase != rules::Phase::main_1 &&
				this->match_.phase != rules::Phase::main_2))
		{
			return false;
		}
		const auto& p0 = this->match_.players[human_player];
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (rules::can_play_land(this->match_, this->catalog_, human_player, i))
			{
				return true;
			}
		}
		return false;
	}

	int DuelState::incoming_unblocked_damage() const noexcept
	{
		if (!rules::needs_blocker_declaration(this->match_) ||
			this->match_.active_player == human_player ||
			this->match_.combat.attackers.empty())
		{
			return 0;
		}
		const auto outcomes = rules::preview_combat_outcomes(
			this->match_, this->catalog_, this->match_.combat.attackers, this->pending_blocks_);
		int dmg = 0;
		for (const rules::CombatOutcomePreview& o : outcomes)
		{
			dmg += o.unblocked_damage_to_player + o.trample_damage_to_player;
		}
		return dmg;
	}

	bool DuelState::has_instant_priority_play() const noexcept
	{
		if (this->match_.priority_player != human_player)
		{
			return false;
		}
		if (this->match_.active_player == human_player &&
			this->match_.stack.empty() &&
			(this->match_.phase == rules::Phase::main_1 ||
				this->match_.phase == rules::Phase::main_2))
		{
			return false;
		}
		const auto& p0 = this->match_.players[human_player];
		for (std::size_t i = 0; i < p0.hand.size(); ++i)
		{
			if (rules::can_cast_card(this->match_, this->catalog_, human_player, i))
			{
				return true;
			}
		}
		return false;
	}

	bool DuelState::primary_action_needs_confirm() const noexcept
	{
		if (rules::match_over(this->match_) ||
			this->human_needs_trigger_target() ||
			this->target_flow_.state().active ||
			this->match_.phase == rules::Phase::mulligan)
		{
			return false;
		}
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == human_player)
		{
			if (!this->pending_attackers_.empty())
			{
				return false;
			}
			for (const rules::Permanent& perm : this->match_.battlefield)
			{
				if (perm.controller == human_player &&
					rules::can_attack(this->match_, perm, this->catalog_))
				{
					return true;
				}
			}
			return false;
		}
		if (rules::needs_blocker_declaration(this->match_) &&
			this->match_.active_player != human_player)
		{
			if (this->pending_blocks_.empty() && !this->match_.combat.attackers.empty())
			{
				return true;
			}
			const int inc = this->incoming_unblocked_damage();
			if (inc > 0 && inc >= this->match_.players[human_player].life)
			{
				return true;
			}
			return false;
		}
		if (rules::needs_cleanup_discard(this->match_))
		{
			return false;
		}
		if ((this->match_.phase == rules::Phase::main_1 ||
			this->match_.phase == rules::Phase::main_2) &&
			this->match_.active_player == human_player &&
			this->match_.priority_player == human_player &&
			this->match_.stack.empty())
		{
			const auto& p0 = this->match_.players[human_player];
			if (p0.mana_pool.total() > 0)
			{
				return true;
			}
			if (this->primary_action_has_playable_land())
			{
				return true;
			}
			for (std::size_t i = 0; i < p0.hand.size(); ++i)
			{
				if (rules::can_cast_card(this->match_, this->catalog_, human_player, i))
				{
					return true;
				}
			}
			if (this->has_flashback_in_graveyard())
			{
				return true;
			}
		}
		else if (this->has_instant_priority_play())
		{
			return true;
		}
		return false;
	}

	bool DuelState::primary_confirm_active() const noexcept
	{
		return this->primary_confirm_armed_ &&
			this->primary_confirm_phase_ == this->match_.phase &&
			this->primary_confirm_turn_ == this->match_.turn_number &&
			this->primary_confirm_stack_size_ == this->match_.stack.size() &&
			this->primary_confirm_pending_attackers_ == this->pending_attackers_.size() &&
			this->primary_confirm_priority_player_ == this->match_.priority_player &&
			this->primary_action_needs_confirm();
	}

	std::string DuelState::primary_button_label() const
	{
		if (this->primary_confirm_active()) return "SURE?";
		if (rules::match_over(this->match_)) return "DONE";
		if (this->human_needs_trigger_target()) return "TARGET";
		if (this->target_flow_.state().active) return "CANCEL";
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
			this->match_.active_player == human_player)
		{
			return "END";
		}
		return "PASS";
	}

	bool DuelState::primary_button_enabled() const
	{
		if (rules::match_over(this->match_)) return false;
		if (this->human_needs_trigger_target()) return false;
		if (this->target_flow_.state().active) return true;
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

	bool DuelState::has_flashback_in_graveyard() const noexcept
	{
		const auto& gy = this->match_.players[human_player].graveyard;
		for (std::size_t i = 0; i < gy.size(); ++i)
		{
			if (rules::can_cast_flashback(this->match_, this->catalog_, human_player, i))
			{
				return true;
			}
		}
		return false;
	}

	void DuelState::try_cycle_selected_card()
	{
		if (!this->selected_hand_index_.has_value())
		{
			return;
		}
		const std::size_t idx = *this->selected_hand_index_;
		const auto& hand = this->match_.players[human_player].hand;
		if (idx >= hand.size())
		{
			return;
		}
		const rules::CardDef* def = this->catalog_.find(hand[idx]);
		if (def == nullptr || !def->cycling_cost.has_value())
		{
			return;
		}
		if (rules::cycle_card(this->match_, this->catalog_, human_player, idx))
		{
			this->clear_primary_confirm();
			this->session_->audio.play_sfx(SfxId::cycling_swoosh);
			this->show_toast("Cycled " + def->name);
			this->selected_hand_index_.reset();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->checkpoint_resume_state();
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't cycle right now");
		}
	}

	void DuelState::handle_modal_picker_tap(const labrador::Vector2F& pos)
	{
		const rules::CardDef* def = this->target_flow_.active_card_def(
			this->match_, this->catalog_, human_player);
		if (def == nullptr || def->modal_options.empty())
		{
			this->apply_target_flow_result(this->target_flow_.cancel());
			return;
		}
		const float modal_dy = this->clamped_modal_dy(modal_frame_rect);
		if (contains(offset_rect_y(modal_cancel_btn, modal_dy), pos) ||
			!contains(offset_rect_y(modal_frame_rect, modal_dy), pos))
		{
			this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			return;
		}
		const int count = static_cast<int>(def->modal_options.size());
		for (int i = 0; i < count; ++i)
		{
			if (contains(offset_rect_y(modal_option_rect(i, count), modal_dy), pos))
			{
				const TargetFlowResult res = this->target_flow_.select_modal_mode(
					this->match_, this->catalog_, human_player, i);
				if (res.status == TargetFlowStatus::advanced)
				{
					this->session_->audio.play_sfx(SfxId::modal_select);
					if (!res.toast.empty())
					{
						this->show_toast(res.toast, res.toast_duration);
					}
					return;
				}
				this->apply_target_flow_result(res);
				return;
			}
		}
	}

	void DuelState::handle_x_stepper_tap(const labrador::Vector2F& pos)
	{
		const float x_dy = this->clamped_modal_dy(x_frame_rect);
		if (contains(offset_rect_y(x_cancel_btn, x_dy), pos) ||
			!contains(offset_rect_y(x_frame_rect, x_dy), pos))
		{
			this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			return;
		}
		if (contains(offset_rect_y(x_minus_btn, x_dy), pos))
		{
			this->target_flow_.adjust_x(-1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(x_plus_btn, x_dy), pos))
		{
			this->target_flow_.adjust_x(1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(x_max_btn, x_dy), pos))
		{
			this->target_flow_.set_x_to_max();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(x_cast_btn, x_dy), pos))
		{
			this->apply_target_flow_result(
				this->target_flow_.confirm_x(this->match_, this->catalog_, human_player));
		}
	}

	void DuelState::handle_additional_cost_sac_tap(const labrador::Vector2F& pos)
	{
		const DuelLayoutRects layout = this->current_layout();
		const auto plr_slots = this->compute_board_slots(human_player, layout.player_creature_y);
		for (const BoardSlotItem& slot : plr_slots)
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			if (slot.is_token_stack &&
				slot.instance_ids.size() > 1 &&
				DuelTargetFlow::tokens_have_mixed_state(this->match_, slot.instance_ids, this->pending_blocks_))
			{
				this->open_stack_picker(
					StackPickerMode::sacrifice_target, slot.card_id, slot.instance_ids);
				return;
			}
			this->apply_target_flow_result(this->target_flow_.select_additional_cost_sac(
				this->match_, this->catalog_, human_player, slot.instance_ids.front()));
			return;
		}
		this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
	}

	void DuelState::handle_additional_cost_discard_tap(const labrador::Vector2F& pos)
	{
		const auto layout = this->compute_hand_layout();
		for (auto it = layout.rbegin(); it != layout.rend(); ++it)
		{
			if (!contains(it->rect, pos))
			{
				continue;
			}
			this->apply_target_flow_result(this->target_flow_.select_additional_cost_discard(
				this->match_, this->catalog_, human_player, it->hand_index));
			return;
		}
		this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
	}

	void DuelState::try_play_or_begin_targeting(std::size_t hand_index)
	{
		if (this->human_needs_trigger_target())
		{
			this->show_toast("Pick trigger target first");
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		const auto& hand = this->match_.players[human_player].hand;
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
				this->clear_primary_confirm();
				this->session_->audio.play_sfx(SfxId::land_tap);
				this->show_toast("Played " + def->name);
				this->selected_hand_index_.reset();
				this->checkpoint_resume_state();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Can't play land now");
			}
			return;
		}

		if (!rules::can_cast_card(this->match_, this->catalog_, human_player, hand_index))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			if (def->type == rules::CardType::creature &&
				!rules::has_slot_for_creature(this->match_, this->catalog_, human_player))
			{
				this->show_toast(
					"Board full (" + std::to_string(this->match_.max_creature_slots) + "/" +
					std::to_string(this->match_.max_creature_slots) + " slots)");
			}
			else if (def->type == rules::CardType::artifact ||
				(def->type == rules::CardType::enchantment && !def->is_aura))
			{
				if (!rules::has_slot_for_support(this->match_, this->catalog_, human_player))
				{
					this->show_toast(
						"Supports full (" + std::to_string(this->match_.max_support_slots) + "/" +
						std::to_string(this->match_.max_support_slots) + ")");
				}
				else
				{
					this->show_toast("Can't cast right now");
				}
			}
			else if (def->type != rules::CardType::creature &&
				def->effect.kind == rules::EffectKind::create_tokens &&
				!rules::has_slot_for_token(
					this->match_, this->catalog_, human_player, def->effect.token_card_id))
			{
				this->show_toast("No open slot for tokens");
			}
			else if (def->effect.kind == rules::EffectKind::counter_spell)
			{
				this->show_toast("No spell on stack to counter");
			}
			else
			{
				this->show_toast("Can't cast right now");
			}
			return;
		}

		this->clear_primary_confirm();
		this->apply_target_flow_result(this->target_flow_.begin_cast_from_hand(
			this->match_, this->catalog_, human_player, hand_index));
	}

	void DuelState::trigger_primary_action()
	{
		if (this->human_needs_trigger_target())
		{
			return;
		}
		if (this->target_flow_.state().active)
		{
			this->clear_primary_confirm();
			const TargetingMode mode = this->target_flow_.state().mode;
			const char* msg = "Cast cancelled";
			if (mode == TargetingMode::activated_ability)
			{
				msg = "Ability cancelled";
			}
			else if (mode == TargetingMode::equip_ability)
			{
				msg = "Equip cancelled";
			}
			else if (this->target_flow_.awaiting_target())
			{
				msg = "Targeting cancelled";
			}
			this->apply_target_flow_result(this->target_flow_.cancel(msg));
			return;
		}

		if (this->primary_action_needs_confirm() && !this->primary_confirm_active())
		{
			this->primary_confirm_armed_ = true;
			this->primary_confirm_timer_ = primary_confirm_duration;
			this->primary_confirm_phase_ = this->match_.phase;
			this->primary_confirm_turn_ = this->match_.turn_number;
			this->primary_confirm_stack_size_ = this->match_.stack.size();
			this->primary_confirm_pending_attackers_ = this->pending_attackers_.size();
			this->primary_confirm_priority_player_ = this->match_.priority_player;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			if (rules::needs_attacker_declaration(this->match_) &&
				this->match_.active_player == human_player)
			{
				this->show_toast("Tap SURE? to skip attack", 2.4f);
			}
			else if (rules::needs_blocker_declaration(this->match_) &&
				this->match_.active_player != human_player)
			{
				const int inc = this->incoming_unblocked_damage();
				if (inc > 0 && inc >= this->match_.players[human_player].life)
				{
					this->show_toast("Lethal dmg! Tap SURE? to pass", 2.6f);
				}
				else
				{
					this->show_toast("No blockers! Tap SURE? to pass", 2.4f);
				}
			}
			else if (this->match_.players[human_player].mana_pool.total() > 0)
			{
				this->show_toast("Floating mana! Tap SURE? to pass", 2.4f);
			}
			else if (this->primary_action_has_playable_land())
			{
				this->show_toast("Land playable! Tap SURE? to pass", 2.4f);
			}
			else if (this->has_instant_priority_play())
			{
				this->show_toast("Instant playable! Tap SURE? to pass", 2.4f);
			}
			else
			{
				this->show_toast("Spells playable! Tap SURE? to pass", 2.4f);
			}
			return;
		}
		this->clear_primary_confirm();

		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == human_player)
		{
			const std::size_t n = this->pending_attackers_.size();
			if (rules::declare_attackers(this->match_, this->catalog_, human_player, this->pending_attackers_))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(n == 0 ? "No attackers" : "Attacking with " + std::to_string(n));
				this->pending_attackers_.clear();
				this->selected_attacker_stack_card_id_.clear();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
			}
			return;
		}

		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == human_player)
		{
			const std::size_t n = this->pending_blocks_.size();
			if (rules::declare_blockers(this->match_, this->catalog_, human_player, this->pending_blocks_))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(n == 0 ? "No blockers" : "Assigned " + std::to_string(n) + " block(s)");
				this->pending_blocks_.clear();
				this->selected_blocker_id_ = -1;
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
			}
			return;
		}

		if (rules::needs_cleanup_discard(this->match_) &&
			this->match_.active_player == human_player &&
			this->selected_hand_index_.has_value())
		{
			if (rules::discard_card(this->match_, this->catalog_, human_player, *this->selected_hand_index_))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->selected_hand_index_.reset();
				this->show_toast("Discarded card");
				this->checkpoint_resume_state();
				this->check_match_finished();
			}
			return;
		}

		if (this->match_.priority_player == human_player)
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			rules::pass_priority(this->match_, this->catalog_, human_player);
			this->selected_hand_index_.reset();
			this->ai_timer_ = this->current_ai_step_delay();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->enforce_puzzle_turn_limit();
			this->checkpoint_resume_state();
			this->check_match_finished();
		}
	}

	void DuelState::handle_board_tap(const labrador::Vector2F& pos)
	{
		this->clear_primary_confirm();
		const DuelLayoutRects layout = this->current_layout();

		// Undo manual land taps.
		if (!this->match_.players[human_player].manual_tapped_lands.empty() &&
			contains(layout.undo_tap_rect, pos))
		{
			if (rules::undo_last_land_tap(this->match_, this->catalog_, human_player))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Untapped land");
			}
			return;
		}

		// Manual land badge tapping (prefer single-color lands before dual lands).
		for (const DuelLandBadge& badge : this->compute_land_badges(human_player, layout))
		{
			if (contains(badge.rect, pos))
			{
				int chosen_land_id = -1;
				for (const rules::Permanent& perm : this->match_.battlefield)
				{
					if (perm.controller == human_player && !perm.tapped)
					{
						const rules::CardDef* def = this->catalog_.find(perm.card_id);
						if (def != nullptr && def->type == rules::CardType::land &&
							rules::card_produces_color(*def, badge.color))
						{
							if (def->produces_colors.empty())
							{
								chosen_land_id = perm.instance_id;
								break;
							}
							if (chosen_land_id < 0)
							{
								chosen_land_id = perm.instance_id;
							}
						}
					}
				}
				if (chosen_land_id >= 0 &&
					rules::tap_land_for_mana(this->match_, this->catalog_, human_player, chosen_land_id, badge.color))
				{
					this->session_->audio.play_sfx(SfxId::land_tap);
					this->show_toast(std::string("Floated +") + rules::to_char(badge.color));
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("All lands of color tapped");
				}
				return;
			}
		}

		// Player creature / token stack taps (declare attackers / pick blocker / inspect).
		for (const BoardSlotItem& slot : this->compute_board_slots(human_player, layout.player_creature_y))
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			if (rules::needs_attacker_declaration(this->match_) &&
				this->match_.active_player == human_player)
			{
				if (slot.is_token_stack)
				{
					const std::vector<int> eligible = this->eligible_stack_attackers(slot.card_id);
					if (eligible.empty())
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("Tokens can't attack");
						return;
					}
					if (eligible.size() == 1)
					{
						this->selected_attacker_stack_card_id_.clear();
						const int id = eligible.front();
						auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), id);
						if (it != this->pending_attackers_.end())
						{
							this->pending_attackers_.erase(it);
							this->session_->audio.play_sfx(SfxId::ui_back);
						}
						else
						{
							this->pending_attackers_.push_back(id);
							this->session_->audio.play_sfx(SfxId::ui_tap);
						}
					}
					else
					{
						this->selected_attacker_stack_card_id_ = slot.card_id;
						this->adjust_attacker_stack(slot.card_id, 1, false);
					}
					return;
				}
				this->selected_attacker_stack_card_id_.clear();
				const rules::Permanent* perm = rules::find_permanent(this->match_, slot.instance_ids.front());
				if (perm == nullptr)
				{
					return;
				}
				auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), perm->instance_id);
				if (it != this->pending_attackers_.end())
				{
					this->pending_attackers_.erase(it);
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else if (rules::can_attack(this->match_, *perm, this->catalog_))
				{
					this->pending_attackers_.push_back(perm->instance_id);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Creature can't attack");
				}
				return;
			}
			if (rules::needs_blocker_declaration(this->match_) &&
				(1 - this->match_.active_player) == human_player)
			{
				if (slot.is_token_stack)
				{
					auto is_assigned = [this](int id) noexcept
					{
						for (const auto& b : this->pending_blocks_)
						{
							if (b.blocker_id == id) return true;
						}
						return false;
					};
					std::vector<int> unassigned;
					for (const int id : slot.instance_ids)
					{
						const rules::Permanent* p = rules::find_permanent(this->match_, id);
						if (p != nullptr && !p->tapped && !is_assigned(id))
						{
							unassigned.push_back(id);
						}
					}
					if (!unassigned.empty())
					{
						this->selected_blocker_id_ = unassigned.front();
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->show_toast("Tap attacker (" + std::to_string(unassigned.size()) + " left)", 2.0f);
					}
					else
					{
						const std::size_t before = this->pending_blocks_.size();
						this->pending_blocks_.erase(
							std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
								[&slot](const rules::BlockAssignment& b)
								{
									return contains_id(slot.instance_ids, b.blocker_id);
								}),
							this->pending_blocks_.end());
						this->selected_blocker_id_ = -1;
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast(
							this->pending_blocks_.size() < before
								? "Cleared stack blocks"
								: "No untapped tokens");
					}
					return;
				}
				const int perm_id = slot.instance_ids.front();
				if (this->selected_blocker_id_ == perm_id)
				{
					this->pending_blocks_.erase(
						std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
							[id = perm_id](const rules::BlockAssignment& b) { return b.blocker_id == id; }),
						this->pending_blocks_.end());
					this->selected_blocker_id_ = -1;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else
				{
					this->selected_blocker_id_ = perm_id;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("Tap attacker to block", 2.0f);
				}
				return;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(
				slot.card_id,
				this->representative_perm_id(slot),
				slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
			return;
		}

		// Opponent creature / token stack taps (assign block target / inspect).
		for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, layout.opp_creature_y))
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			if (rules::needs_blocker_declaration(this->match_) &&
				(1 - this->match_.active_player) == human_player &&
				this->selected_blocker_id_ >= 0)
			{
				const rules::Permanent* blk = rules::find_permanent(this->match_, this->selected_blocker_id_);
				if (blk == nullptr)
				{
					this->selected_blocker_id_ = -1;
					return;
				}
				int chosen_atk_id = -1;
				int fewest_blockers = 1000000;
				int attacking_in_stack = 0;
				for (const int atk_id : slot.instance_ids)
				{
					const rules::Permanent* atk = rules::find_permanent(this->match_, atk_id);
					if (atk == nullptr) continue;
					if (contains_id(this->match_.combat.attackers, atk_id))
					{
						++attacking_in_stack;
					}
					if (!rules::can_block(this->match_, *blk, *atk, this->catalog_))
					{
						continue;
					}
					int blk_count = 0;
					for (const auto& b : this->pending_blocks_)
					{
						if (b.attacker_id == atk_id && b.blocker_id != blk->instance_id)
						{
							++blk_count;
						}
					}
					if (blk_count < fewest_blockers)
					{
						fewest_blockers = blk_count;
						chosen_atk_id = atk_id;
					}
				}
				if (chosen_atk_id >= 0)
				{
					this->pending_blocks_.erase(
						std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
							[id = blk->instance_id](const rules::BlockAssignment& b) { return b.blocker_id == id; }),
						this->pending_blocks_.end());
					this->pending_blocks_.push_back(rules::BlockAssignment{ blk->instance_id, chosen_atk_id });
					this->selected_blocker_id_ = -1;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					if (slot.is_token_stack && attacking_in_stack > 1)
					{
						int blocked_in_stack = 0;
						for (const int atk_id : slot.instance_ids)
						{
							for (const auto& b : this->pending_blocks_)
							{
								if (b.attacker_id == atk_id)
								{
									++blocked_in_stack;
									break;
								}
							}
						}
						const rules::CardDef* def = this->catalog_.find(slot.card_id);
						this->show_toast("Blocking " + std::to_string(blocked_in_stack) + "/" +
							std::to_string(attacking_in_stack) + " " +
							(def != nullptr ? def->name : slot.card_id));
					}
					else
					{
						this->show_toast("Block assigned");
					}
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Illegal block");
				}
				return;
			}
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(
				slot.card_id,
				this->representative_perm_id(slot),
				slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
			return;
		}
	}

	void DuelState::handle_hand_tap(const labrador::Vector2F& pos)
	{
		const std::vector<CardLayoutItem> layout = this->compute_hand_layout();
		std::optional<std::size_t> hit_index;
		labrador::RectangleF hit_rect{};
		if (this->selected_hand_index_.has_value())
		{
			for (const CardLayoutItem& item : layout)
			{
				if (item.hand_index == *this->selected_hand_index_ && contains(item.rect, pos))
				{
					hit_index = item.hand_index;
					hit_rect = item.rect;
					break;
				}
			}
		}
		if (!hit_index.has_value())
		{
			for (auto it = layout.rbegin(); it != layout.rend(); ++it)
			{
				if (contains(it->rect, pos))
				{
					hit_index = it->hand_index;
					hit_rect = it->rect;
					break;
				}
			}
		}
		if (!hit_index.has_value())
		{
			return;
		}
		if (this->selected_hand_index_.has_value() && *this->selected_hand_index_ == *hit_index)
		{
			if (this->match_.players[human_player].hand.size() >= 7u)
			{
				float min_other_y = hit_rect.y + 24.0f;
				for (const CardLayoutItem& item : layout)
				{
					if (item.hand_index != *hit_index)
					{
						min_other_y = std::min(min_other_y, item.rect.y);
					}
				}
				const float upper_body_bottom = std::max(hit_rect.y + 16.0f, min_other_y);
				if (pos.y > upper_body_bottom)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->show_toast("Tap upper card, PLAY, or drag up", 1.8f);
					return;
				}
			}
			if (rules::needs_cleanup_discard(this->match_) &&
				this->match_.active_player == human_player)
			{
				this->trigger_primary_action();
			}
			else
			{
				this->try_play_or_begin_targeting(*hit_index);
			}
		}
		else
		{
			this->clear_primary_confirm();
			this->selected_hand_index_ = *hit_index;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
	}

	bool DuelState::inspect_card_at(const labrador::Vector2F& pos)
	{
		if (this->match_.phase == rules::Phase::mulligan)
		{
			const auto& hand = this->match_.players[human_player].hand;
			constexpr int cols = 4;
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				const int row = static_cast<int>(i) / cols;
				const int col = static_cast<int>(i) % cols;
				const labrador::RectangleF card_rect(
					28.0f + static_cast<float>(col) * 58.0f,
					146.0f + static_cast<float>(row) * 102.0f,
					52.0f, 94.0f);
				if (contains(card_rect, pos))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(hand[i]);
					return true;
				}
			}
			return false;
		}
		const std::vector<CardLayoutItem> hand_layout = this->compute_hand_layout();
		if (this->selected_hand_index_.has_value())
		{
			for (const CardLayoutItem& item : hand_layout)
			{
				if (item.hand_index == *this->selected_hand_index_ && contains(item.rect, pos))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(this->match_.players[human_player].hand[item.hand_index]);
					return true;
				}
			}
		}
		for (auto it = hand_layout.rbegin(); it != hand_layout.rend(); ++it)
		{
			if (contains(it->rect, pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(this->match_.players[human_player].hand[it->hand_index]);
				return true;
			}
		}
		const DuelLayoutRects layout = this->current_layout();
		for (const BoardSlotItem& slot : this->compute_board_slots(human_player, layout.player_creature_y))
		{
			if (contains(slot.rect, pos) && !slot.instance_ids.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return true;
			}
		}
		for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, layout.opp_creature_y))
		{
			if (contains(slot.rect, pos) && !slot.instance_ids.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return true;
			}
		}
		return false;
	}

	bool DuelState::inspect_focused_target()
	{
		if (this->inspected_card_id_.has_value())
		{
			this->close_inspector();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return true;
		}
		if (this->show_menu_overlay_ || rules::match_over(this->match_) ||
			this->show_rules_help_ || this->show_log_modal_)
		{
			return false;
		}
		if (this->show_graveyard_modal_)
		{
			const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
			const int pages = total_pages(gy.size(), gy_items_per_page);
			const int page = std::clamp(this->graveyard_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * gy_items_per_page);
			const int visible = page_start < gy.size()
				? static_cast<int>(std::min<std::size_t>(gy_items_per_page, gy.size() - page_start))
				: 0;
			if (visible > 0)
			{
				const std::size_t offset = page_start +
					static_cast<std::size_t>(std::clamp(this->gy_cursor_, 0, visible - 1));
				if (offset < gy.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(gy[gy.size() - 1u - offset]);
					return true;
				}
			}
			return false;
		}
		if (this->show_support_modal_)
		{
			const auto ids = this->support_perm_ids_for(this->support_owner_);
			const int pages = total_pages(ids.size(), sup_items_per_page);
			const int page = std::clamp(this->support_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * sup_items_per_page);
			const int visible = page_start < ids.size()
				? static_cast<int>(std::min<std::size_t>(sup_items_per_page, ids.size() - page_start))
				: 0;
			if (visible > 0)
			{
				const int pid = ids[page_start +
					static_cast<std::size_t>(std::clamp(this->sup_cursor_, 0, visible - 1))];
				if (const rules::Permanent* p = rules::find_permanent(this->match_, pid))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, pid);
					return true;
				}
			}
			return false;
		}
		if (this->stack_picker_mode_ != StackPickerMode::none)
		{
			const int pages = total_pages(this->stack_picker_ids_.size(), picker_items_per_page);
			const int page = std::clamp(this->stack_picker_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * picker_items_per_page);
			const int visible = page_start < this->stack_picker_ids_.size()
				? static_cast<int>(std::min<std::size_t>(picker_items_per_page, this->stack_picker_ids_.size() - page_start))
				: 0;
			if (visible > 0)
			{
				const int pid = this->stack_picker_ids_[page_start +
					static_cast<std::size_t>(std::clamp(this->picker_cursor_, 0, visible - 1))];
				if (const rules::Permanent* p = rules::find_permanent(this->match_, pid))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, pid);
					return true;
				}
			}
			return false;
		}
		if (this->show_stack_popup_)
		{
			const int pages = total_pages(this->match_.stack.size(), stack_items_per_page);
			const int page = std::clamp(this->stack_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * stack_items_per_page);
			const int visible = page_start < this->match_.stack.size()
				? static_cast<int>(std::min<std::size_t>(stack_items_per_page, this->match_.stack.size() - page_start))
				: 0;
			if (visible > 0)
			{
				const std::size_t offset = page_start +
					static_cast<std::size_t>(std::clamp(this->stack_cursor_, 0, visible - 1));
				const std::size_t idx = this->match_.stack.size() - 1u - offset;
				const rules::StackItem& item = this->match_.stack[idx];
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(item.card_id, item.source_permanent_id);
				return true;
			}
			return false;
		}
		if (this->match_.phase == rules::Phase::mulligan)
		{
			const auto& hand = this->match_.players[human_player].hand;
			if (this->mull_cursor_ >= 2)
			{
				const std::size_t idx = static_cast<std::size_t>(this->mull_cursor_ - 2);
				if (idx < hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(hand[idx]);
					return true;
				}
			}
			return false;
		}

		auto inspect_board_cursor = [this]() -> bool
		{
			if (this->cursor_zone_ != CursorZone::player_board &&
				this->cursor_zone_ != CursorZone::opp_board)
			{
				return false;
			}
			const DuelLayoutRects layout = this->current_layout();
			const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? human_player : ai_player;
			const float row_y = (ctrl == human_player) ? layout.player_creature_y : layout.opp_creature_y;
			const auto slots = this->compute_board_slots(ctrl, row_y);
			if (this->cursor_index_ < slots.size())
			{
				const BoardSlotItem& slot = slots[this->cursor_index_];
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return true;
			}
			return false;
		};

		const bool nav_focus = this->session_->last_ui_input().show_focus_ring();
		if (nav_focus && inspect_board_cursor())
		{
			return true;
		}
		const auto& hand = this->match_.players[human_player].hand;
		if (this->selected_hand_index_.has_value() && *this->selected_hand_index_ < hand.size())
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(hand[*this->selected_hand_index_]);
			return true;
		}
		if (inspect_board_cursor())
		{
			return true;
		}
		if (this->cursor_zone_ == CursorZone::hand && this->cursor_index_ < hand.size())
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(hand[this->cursor_index_]);
			return true;
		}
		return false;
	}

	bool DuelState::handle_digit_hotkey(int digit)
	{
		if (digit < 1 || digit > 9)
		{
			return false;
		}
		const std::size_t idx = static_cast<std::size_t>(digit - 1);
		if (this->inspected_card_id_.has_value() ||
			this->show_menu_overlay_ ||
			rules::match_over(this->match_) ||
			this->show_rules_help_ ||
			this->show_log_modal_ ||
			this->human_needs_scry() ||
			this->target_flow_.awaiting_x())
		{
			return false;
		}

		auto rect_center = [](const labrador::RectangleF& r) noexcept
		{
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};

		if (this->target_flow_.awaiting_mode())
		{
			const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, human_player);
			if (def != nullptr && idx < def->modal_options.size())
			{
				const int count = static_cast<int>(def->modal_options.size());
				this->modal_cursor_ = static_cast<int>(idx);
				this->handle_modal_picker_tap(
					rect_center(offset_rect_y(
						modal_option_rect(static_cast<int>(idx), count),
						this->clamped_modal_dy(modal_frame_rect))));
				return true;
			}
			return false;
		}
		if (this->human_needs_land_fetch())
		{
			const auto& colors = this->match_.pending_land_fetch->available_colors;
			if (idx < colors.size())
			{
				const int n = static_cast<int>(colors.size());
				constexpr float btn_w = 38.0f;
				constexpr float btn_h = 44.0f;
				constexpr float gap = 8.0f;
				const float total_w = static_cast<float>(n) * btn_w + static_cast<float>(n - 1) * gap;
				const float start_x = std::floor((logical_width - total_w) * 0.5f);
				const float btn_y = fetch_modal_frame.y + this->clamped_modal_dy(fetch_modal_frame) + 52.0f;
				this->fetch_cursor_ = static_cast<int>(idx);
				this->handle_land_fetch_tap(rect_center(labrador::RectangleF(
					start_x + static_cast<float>(idx) * (btn_w + gap), btn_y, btn_w, btn_h)));
				return true;
			}
			return false;
		}
		if (this->stack_picker_mode_ != StackPickerMode::none)
		{
			const int pages = total_pages(this->stack_picker_ids_.size(), picker_items_per_page);
			const int page = std::clamp(this->stack_picker_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * picker_items_per_page);
			const std::size_t visible = page_start < this->stack_picker_ids_.size()
				? std::min<std::size_t>(picker_items_per_page, this->stack_picker_ids_.size() - page_start)
				: 0u;
			if (idx < visible)
			{
				this->picker_cursor_ = static_cast<int>(idx);
				this->handle_stack_picker_tap(rect_center(picker_row_rect(static_cast<int>(idx))));
				return true;
			}
			return false;
		}
		if (this->show_stack_popup_)
		{
			const int pages = total_pages(this->match_.stack.size(), stack_items_per_page);
			const int page = std::clamp(this->stack_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * stack_items_per_page);
			const std::size_t visible = page_start < this->match_.stack.size()
				? std::min<std::size_t>(stack_items_per_page, this->match_.stack.size() - page_start)
				: 0u;
			if (idx < visible)
			{
				this->stack_cursor_ = static_cast<int>(idx);
				if (this->target_flow_.counter_target_mode())
				{
					this->handle_stack_popup_tap(rect_center(stack_row_rect(static_cast<int>(idx))));
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				return true;
			}
			return false;
		}
		if (this->show_graveyard_modal_)
		{
			const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
			const int pages = total_pages(gy.size(), gy_items_per_page);
			const int page = std::clamp(this->graveyard_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * gy_items_per_page);
			const std::size_t visible = page_start < gy.size()
				? std::min<std::size_t>(gy_items_per_page, gy.size() - page_start)
				: 0u;
			if (idx < visible)
			{
				this->gy_cursor_ = static_cast<int>(idx);
				const std::size_t offset = page_start + idx;
				const std::size_t card_idx = gy.size() - 1 - offset;
				// Digit hotkeys in the graveyard modal inspect safely rather than
				// immediately casting flashback without an explicit click/confirm.
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(gy[card_idx]);
				return true;
			}
			return false;
		}
		if (this->show_support_modal_)
		{
			const auto ids = this->support_perm_ids_for(this->support_owner_);
			const int pages = total_pages(ids.size(), sup_items_per_page);
			const int page = std::clamp(this->support_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * sup_items_per_page);
			const std::size_t visible = page_start < ids.size()
				? std::min<std::size_t>(sup_items_per_page, ids.size() - page_start)
				: 0u;
			if (idx < visible)
			{
				this->sup_cursor_ = static_cast<int>(idx);
				this->handle_support_tap(rect_center(gy_row_rect(static_cast<int>(idx))));
				return true;
			}
			return false;
		}
		if (this->target_flow_.awaiting_sac_perm() || this->human_needs_forced_sacrifice())
		{
			const DuelLayoutRects layout = this->current_layout();
			const auto slots = this->compute_board_slots(human_player, layout.player_creature_y);
			if (idx < slots.size())
			{
				this->cursor_zone_ = CursorZone::player_board;
				this->cursor_index_ = idx;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return true;
			}
			return false;
		}
		const auto& hand = this->match_.players[human_player].hand;
		if (this->match_.phase == rules::Phase::mulligan)
		{
			if (idx < hand.size())
			{
				this->mull_cursor_ = 2 + static_cast<int>(idx);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return true;
			}
			return false;
		}
		if (idx < hand.size())
		{
			this->clear_primary_confirm();
			this->cursor_zone_ = CursorZone::hand;
			this->cursor_index_ = idx;
			this->selected_hand_index_ = idx;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return true;
		}
		return false;
	}

	void DuelState::handle_right_click(const labrador::Vector2F& pos)
	{
		if (this->drag_kind_ != DragKind::none)
		{
			this->clear_drag();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (this->inspected_card_id_.has_value() ||
			this->show_menu_overlay_ ||
			this->show_rules_help_ ||
			this->show_log_modal_ ||
			this->show_support_modal_ ||
			this->show_graveyard_modal_ ||
			this->stack_picker_mode_ != StackPickerMode::none ||
			this->show_stack_popup_)
		{
			this->close_top_modal();
			return;
		}
		if (this->puzzle_mode_ && this->show_puzzle_hint_)
		{
			this->show_puzzle_hint_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (this->target_flow_.state().active && !this->human_needs_trigger_target())
		{
			this->close_top_modal();
			return;
		}
		if (rules::match_over(this->match_) ||
			this->human_needs_scry() ||
			this->human_needs_land_fetch() ||
			this->human_needs_forced_sacrifice() ||
			this->human_needs_forced_discard() ||
			this->human_needs_trigger_target())
		{
			return;
		}
		if (this->inspect_card_at(pos))
		{
			return;
		}
		if (this->primary_confirm_armed_)
		{
			this->clear_primary_confirm();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (this->selected_hand_index_.has_value())
		{
			this->selected_hand_index_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	void DuelState::handle_long_press(const labrador::Vector2F& pos)
	{
		(void)this->inspect_card_at(pos);
	}

	void DuelState::clear_drag() noexcept
	{
		this->drag_kind_ = DragKind::none;
		this->drag_hand_index_ = 0;
		this->drag_perm_id_ = -1;
		this->drag_card_id_.clear();
		this->drag_origin_ = labrador::Vector2F::zero;
		this->drag_pos_ = labrador::Vector2F::zero;
		this->drag_hover_target_.reset();
		this->drag_hover_attacker_id_ = -1;
	}

	labrador::Vector2F DuelState::board_slot_center_for(int controller, int perm_id) const
	{
		const DuelLayoutRects layout = this->current_layout();
		const float row_y = (controller == human_player) ? layout.player_creature_y : layout.opp_creature_y;
		for (const BoardSlotItem& slot : this->compute_board_slots(controller, row_y))
		{
			if (contains_id(slot.instance_ids, perm_id))
			{
				return labrador::Vector2F(
					slot.rect.x + slot.rect.width * 0.5f,
					slot.rect.y + slot.rect.height * 0.5f);
			}
		}
		return labrador::Vector2F(logical_width * 0.5f, row_y + 30.0f);
	}

	labrador::Colour DuelState::flight_colour_for_card(const std::string& card_id) const noexcept
	{
		const rules::CardDef* def = this->catalog_.find(card_id);
		if (def == nullptr)
		{
			return this->session_->palette.border;
		}
		return card_accent_colour(*def, this->session_->palette);
	}

	std::string DuelState::flight_label_for_card(const std::string& card_id) const
	{
		const rules::CardDef* def = this->catalog_.find(card_id);
		if (def == nullptr || def->name.empty())
		{
			return "";
		}
		std::string label;
		for (const char ch : def->name)
		{
			if (ch == ' ') continue;
			label.push_back((ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - 'a' + 'A') : ch);
			if (label.size() >= 3) break;
		}
		return label;
	}

	bool DuelState::hand_card_needs_drag_target(std::size_t hand_index) const noexcept
	{
		return this->target_flow_.hand_card_needs_drag_target(
			this->match_, this->catalog_, human_player, hand_index);
	}

	std::optional<rules::Target> DuelState::hit_test_legal_target(
		const labrador::Vector2F& pos,
		const std::vector<rules::Target>& legal) const
	{
		const DuelLayoutRects layout = this->current_layout();
		const auto opp_hits = this->to_slot_hits(
			this->compute_board_slots(ai_player, layout.opp_creature_y));
		const auto plr_hits = this->to_slot_hits(
			this->compute_board_slots(human_player, layout.player_creature_y));
		return DuelTargetFlow::hit_test_legal_target(pos, layout, opp_hits, plr_hits, legal);
	}

	int DuelState::hit_test_blockable_attacker(
		const labrador::Vector2F& pos,
		int blocker_id) const
	{
		const rules::Permanent* blk = rules::find_permanent(this->match_, blocker_id);
		if (blk == nullptr)
		{
			return -1;
		}
		const DuelLayoutRects layout = this->current_layout();
		for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, layout.opp_creature_y))
		{
			if (!contains(slot.rect, pos)) continue;
			int chosen_atk_id = -1;
			int fewest_blockers = 1000000;
			for (const int atk_id : slot.instance_ids)
			{
				const rules::Permanent* atk = rules::find_permanent(this->match_, atk_id);
				if (atk == nullptr || !rules::can_block(this->match_, *blk, *atk, this->catalog_))
				{
					continue;
				}
				int blk_count = 0;
				for (const auto& b : this->pending_blocks_)
				{
					if (b.attacker_id == atk_id && b.blocker_id != blocker_id)
					{
						++blk_count;
					}
				}
				if (blk_count < fewest_blockers)
				{
					fewest_blockers = blk_count;
					chosen_atk_id = atk_id;
				}
			}
			if (chosen_atk_id >= 0)
			{
				return chosen_atk_id;
			}
		}
		return -1;
	}

	void DuelState::handle_drag_started(const PointerSnapshot& ptr)
	{
		this->clear_drag();
		if (this->target_flow_.is_busy(this->match_, human_player))
		{
			return;
		}

		const DuelLayoutRects layout = this->current_layout();

		// 1. Hand card drag-to-play / drag-to-cast / drag-to-target.
		if (in_duel_hand_band(layout, ptr.press_pos.y))
		{
			const std::vector<CardLayoutItem> hand_layout = this->compute_hand_layout();
			std::optional<std::size_t> hit_index;
			if (this->selected_hand_index_.has_value())
			{
				for (const CardLayoutItem& item : hand_layout)
				{
					if (item.hand_index == *this->selected_hand_index_ &&
						contains(item.rect, ptr.press_pos))
					{
						hit_index = item.hand_index;
						this->drag_origin_ = labrador::Vector2F(
							item.rect.x + item.rect.width * 0.5f,
							item.rect.y + item.rect.height * 0.5f);
						break;
					}
				}
			}
			if (!hit_index.has_value())
			{
				for (auto it = hand_layout.rbegin(); it != hand_layout.rend(); ++it)
				{
					if (contains(it->rect, ptr.press_pos))
					{
						hit_index = it->hand_index;
						this->drag_origin_ = labrador::Vector2F(
							it->rect.x + it->rect.width * 0.5f,
							it->rect.y + it->rect.height * 0.5f);
						break;
					}
				}
			}
			if (hit_index.has_value() &&
				*hit_index < this->match_.players[human_player].hand.size())
			{
				this->drag_kind_ = DragKind::hand_card;
				this->drag_hand_index_ = *hit_index;
				this->drag_card_id_ = this->match_.players[human_player].hand[*hit_index];
				this->drag_pos_ = ptr.pos;
				this->selected_hand_index_ = *hit_index;
				this->handle_drag_move(ptr);
			}
			return;
		}

		// 2. Combat drag-to-attack.
		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == human_player)
		{
			for (const BoardSlotItem& slot : this->compute_board_slots(human_player, layout.player_creature_y))
			{
				if (!contains(slot.rect, ptr.press_pos) || slot.instance_ids.empty())
				{
					continue;
				}
				int chosen_id = -1;
				if (slot.is_token_stack)
				{
					const auto eligible = this->eligible_stack_attackers(slot.card_id);
					if (!eligible.empty())
					{
						chosen_id = eligible.front();
					}
				}
				else
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, slot.instance_ids.front());
					if (p != nullptr && rules::can_attack(this->match_, *p, this->catalog_))
					{
						chosen_id = p->instance_id;
					}
				}
				if (chosen_id >= 0)
				{
					this->drag_kind_ = DragKind::attacker;
					this->drag_perm_id_ = chosen_id;
					this->drag_card_id_ = slot.card_id;
					this->drag_origin_ = labrador::Vector2F(
						slot.rect.x + slot.rect.width * 0.5f,
						slot.rect.y + 4.0f);
					this->drag_pos_ = ptr.pos;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
				}
				return;
			}
		}

		// 3. Combat drag-to-block.
		if (rules::needs_blocker_declaration(this->match_) &&
			(1 - this->match_.active_player) == human_player)
		{
			auto is_assigned = [this](int id) noexcept
			{
				for (const auto& b : this->pending_blocks_)
				{
					if (b.blocker_id == id) return true;
				}
				return false;
			};
			for (const BoardSlotItem& slot : this->compute_board_slots(human_player, layout.player_creature_y))
			{
				if (!contains(slot.rect, ptr.press_pos) || slot.instance_ids.empty())
				{
					continue;
				}
				int chosen_id = -1;
				if (slot.is_token_stack)
				{
					for (const int id : slot.instance_ids)
					{
						const rules::Permanent* p = rules::find_permanent(this->match_, id);
						if (p != nullptr && !p->tapped && !is_assigned(id))
						{
							chosen_id = id;
							break;
						}
					}
					if (chosen_id < 0)
					{
						for (const int id : slot.instance_ids)
						{
							const rules::Permanent* p = rules::find_permanent(this->match_, id);
							if (p != nullptr && !p->tapped)
							{
								chosen_id = id;
								break;
							}
						}
					}
				}
				else
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, slot.instance_ids.front());
					if (p != nullptr && !p->tapped)
					{
						chosen_id = p->instance_id;
					}
				}
				if (chosen_id >= 0)
				{
					this->drag_kind_ = DragKind::blocker;
					this->drag_perm_id_ = chosen_id;
					this->drag_card_id_ = slot.card_id;
					this->drag_origin_ = labrador::Vector2F(
						slot.rect.x + slot.rect.width * 0.5f,
						slot.rect.y + 4.0f);
					this->drag_pos_ = ptr.pos;
					this->session_->audio.play_sfx(SfxId::ui_tap, 0.45f);
					this->handle_drag_move(ptr);
				}
				return;
			}
		}
	}

	void DuelState::handle_drag_move(const PointerSnapshot& ptr)
	{
		this->drag_pos_ = ptr.pos;
		this->drag_hover_target_.reset();
		this->drag_hover_attacker_id_ = -1;

		if (this->drag_kind_ == DragKind::hand_card)
		{
			if (this->hand_card_needs_drag_target(this->drag_hand_index_))
			{
				const std::vector<rules::Target> legal = this->target_flow_.legal_targets(
					this->match_, this->catalog_, human_player, this->drag_hand_index_);
				this->drag_hover_target_ = this->hit_test_legal_target(ptr.pos, legal);
			}
		}
		else if (this->drag_kind_ == DragKind::blocker)
		{
			this->drag_hover_attacker_id_ =
				this->hit_test_blockable_attacker(ptr.pos, this->drag_perm_id_);
		}
	}

	void DuelState::handle_drag_released(const PointerSnapshot& ptr)
	{
		const DragKind kind = this->drag_kind_;
		const std::size_t hand_idx = this->drag_hand_index_;
		const int perm_id = this->drag_perm_id_;
		const std::string card_id = this->drag_card_id_;
		const std::optional<rules::Target> hover_tgt = this->drag_hover_target_;
		const int hover_atk = this->drag_hover_attacker_id_;
		this->clear_drag();

		const DuelLayoutRects layout = this->current_layout();
		const bool over_hand = in_duel_hand_band(layout, ptr.pos.y);

		if (kind == DragKind::hand_card)
		{
			const auto& hand = this->match_.players[human_player].hand;
			if (hand_idx >= hand.size())
			{
				return;
			}
			if (over_hand)
			{
				return;
			}
			const rules::CardDef* def = this->catalog_.find(hand[hand_idx]);
			if (def == nullptr)
			{
				return;
			}
			if (this->hand_card_needs_drag_target(hand_idx))
			{
				const std::vector<rules::Target> legal = this->target_flow_.legal_targets(
					this->match_, this->catalog_, human_player, hand_idx);
				const std::optional<rules::Target> hit_now = this->hit_test_legal_target(ptr.pos, legal);
				const std::optional<rules::Target> target = hover_tgt.has_value() ? hover_tgt : hit_now;
				if (!target.has_value() || !contains_target(legal, *target))
				{
					this->session_->audio.play_sfx(SfxId::ui_back, 0.5f);
					return;
				}
				const TargetFlowResult start = this->target_flow_.begin_cast_from_hand(
					this->match_, this->catalog_, human_player, hand_idx);
				if (start.status != TargetFlowStatus::advanced || !this->target_flow_.awaiting_target())
				{
					this->apply_target_flow_result(start);
					return;
				}
				if (hit_now.has_value())
				{
					this->dispatch_target_tap(ptr.pos);
				}
				else
				{
					this->dispatch_target_choice(*target);
				}
				return;
			}
			if (ptr.pos.y < layout.hand_area.y)
			{
				this->try_play_or_begin_targeting(hand_idx);
			}
			return;
		}

		if (kind == DragKind::attacker)
		{
			if (!rules::needs_attacker_declaration(this->match_) ||
				this->match_.active_player != human_player)
			{
				return;
			}
			if (ptr.pos.y >= layout.drag_attack_threshold_y)
			{
				return;
			}
			const auto eligible = this->eligible_stack_attackers(card_id);
			if (eligible.size() > 1)
			{
				this->selected_attacker_stack_card_id_ = card_id;
				this->adjust_attacker_stack(card_id, 1, false);
				return;
			}
			auto it = std::find(this->pending_attackers_.begin(), this->pending_attackers_.end(), perm_id);
			if (it != this->pending_attackers_.end())
			{
				this->pending_attackers_.erase(it);
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else
			{
				const rules::Permanent* p = rules::find_permanent(this->match_, perm_id);
				if (p != nullptr && rules::can_attack(this->match_, *p, this->catalog_))
				{
					this->pending_attackers_.push_back(perm_id);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
			}
			return;
		}

		if (kind == DragKind::blocker)
		{
			if (!rules::needs_blocker_declaration(this->match_) ||
				(1 - this->match_.active_player) != human_player)
			{
				return;
			}
			const int chosen_atk = (hover_atk >= 0)
				? hover_atk
				: this->hit_test_blockable_attacker(ptr.pos, perm_id);
			if (chosen_atk < 0)
			{
				return;
			}
			this->pending_blocks_.erase(
				std::remove_if(this->pending_blocks_.begin(), this->pending_blocks_.end(),
					[perm_id](const rules::BlockAssignment& b) { return b.blocker_id == perm_id; }),
				this->pending_blocks_.end());
			this->pending_blocks_.push_back(rules::BlockAssignment{ perm_id, chosen_atk });
			this->selected_blocker_id_ = -1;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Block assigned");
		}
	}

	void DuelState::handle_mulligan_tap(const labrador::Vector2F& pos)
	{
		if (contains(this->current_layout().menu_btn_rect, pos))
		{
			this->show_menu_overlay_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		auto& p0 = this->match_.players[human_player];
		const float mull_dy = this->clamped_modal_dy(mull_frame_rect);
		if (!p0.mulligan_kept)
		{
			if (contains(offset_rect_y(mull_keep_btn, mull_dy), pos))
			{
				rules::keep_hand(this->match_, human_player);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(p0.bottom_cards_needed > 0
					? "Bottom " + std::to_string(p0.bottom_cards_needed) + " card(s)"
					: "Waiting for opponent...");
				this->checkpoint_resume_state();
				return;
			}
			if (contains(offset_rect_y(mull_redraw_btn, mull_dy), pos))
			{
				if (rules::mulligan_hand(this->match_, human_player))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("Mulligan #" + std::to_string(p0.mulligans_taken));
					this->checkpoint_resume_state();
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
				146.0f + mull_dy + static_cast<float>(row) * 102.0f,
				52.0f, 94.0f);
			if (contains(card_rect, pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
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
					this->checkpoint_resume_state();
				}
				else
				{
					this->open_inspector(p0.hand[i]);
				}
				return;
			}
		}
	}

	void DuelState::handle_stack_popup_tap(const labrador::Vector2F& pos)
	{
		const float stack_dy = this->clamped_modal_dy(stack_frame_rect);
		const int pages = total_pages(this->match_.stack.size(), stack_items_per_page);
		const bool counter_mode = this->target_flow_.counter_target_mode();
		if (contains(offset_rect_y(stack_close_btn, stack_dy), pos) ||
			!contains(offset_rect_y(stack_frame_rect, stack_dy), pos))
		{
			this->show_stack_popup_ = false;
			if (counter_mode)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Counter cancelled"));
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}
		if (pages > 1 && contains(offset_rect_y(stack_prev_btn, stack_dy), pos))
		{
			this->stack_page_ = std::max(0, this->stack_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(offset_rect_y(stack_next_btn, stack_dy), pos))
		{
			this->stack_page_ = std::min(pages - 1, this->stack_page_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		if (counter_mode && this->target_flow_.awaiting_target())
		{
			const int page = std::clamp(this->stack_page_, 0, pages - 1);
			const std::size_t start = static_cast<std::size_t>(page * stack_items_per_page);
			for (int row = 0; row < stack_items_per_page; ++row)
			{
				const std::size_t offset = start + static_cast<std::size_t>(row);
				if (offset >= this->match_.stack.size())
				{
					break;
				}
				if (!contains(offset_rect_y(stack_row_rect(row), stack_dy), pos))
				{
					continue;
				}
				const std::size_t idx = this->match_.stack.size() - 1 - offset;
				const rules::StackItem& item = this->match_.stack[idx];
				if (item.kind != rules::StackItemKind::spell)
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Can only counter spells");
					return;
				}
				this->dispatch_target_choice(
					rules::Target{ rules::TargetKind::stack_item, item.stack_id });
				return;
			}
		}
	}

	void DuelState::handle_stack_picker_tap(const labrador::Vector2F& pos)
	{
		const float picker_dy = this->clamped_modal_dy(picker_frame_rect);
		if (contains(offset_rect_y(picker_close_btn, picker_dy), pos) ||
			!contains(offset_rect_y(picker_frame_rect, picker_dy), pos))
		{
			this->close_stack_picker();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		const int pages = total_pages(this->stack_picker_ids_.size(), picker_items_per_page);
		if (pages > 1 && contains(offset_rect_y(picker_prev_btn, picker_dy), pos))
		{
			this->stack_picker_page_ = std::max(0, this->stack_picker_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(offset_rect_y(picker_next_btn, picker_dy), pos))
		{
			this->stack_picker_page_ = std::min(pages - 1, this->stack_picker_page_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		const int clamped_page = std::clamp(this->stack_picker_page_, 0, pages - 1);
		const std::size_t start = static_cast<std::size_t>(clamped_page * picker_items_per_page);
		for (int row = 0; row < picker_items_per_page; ++row)
		{
			const std::size_t idx = start + static_cast<std::size_t>(row);
			if (idx >= this->stack_picker_ids_.size())
			{
				break;
			}
			if (!contains(offset_rect_y(picker_row_rect(row), picker_dy), pos))
			{
				continue;
			}
			const int chosen_id = this->stack_picker_ids_[idx];
			this->close_stack_picker();
			this->dispatch_target_choice(rules::Target{ rules::TargetKind::permanent, chosen_id });
			return;
		}
	}

	void DuelState::handle_graveyard_tap(const labrador::Vector2F& pos)
	{
		const float gy_dy = this->clamped_modal_dy(gy_frame_rect);
		if (contains(offset_rect_y(gy_close_btn, gy_dy), pos) ||
			!contains(offset_rect_y(gy_frame_rect, gy_dy), pos))
		{
			this->show_graveyard_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (contains(offset_rect_y(gy_tab_you_btn, gy_dy), pos))
		{
			this->graveyard_owner_ = human_player;
			this->graveyard_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(gy_tab_opp_btn, gy_dy), pos))
		{
			this->graveyard_owner_ = ai_player;
			this->graveyard_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
		const int pages = total_pages(gy.size(), gy_items_per_page);
		if (pages > 1 && contains(offset_rect_y(gy_prev_btn, gy_dy), pos))
		{
			this->graveyard_page_ = std::max(0, this->graveyard_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(offset_rect_y(gy_next_btn, gy_dy), pos))
		{
			this->graveyard_page_ = std::min(pages - 1, this->graveyard_page_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		const int clamped_page = std::clamp(this->graveyard_page_, 0, pages - 1);
		const std::size_t start = static_cast<std::size_t>(clamped_page * gy_items_per_page);
		for (int row = 0; row < gy_items_per_page; ++row)
		{
			const std::size_t offset = start + static_cast<std::size_t>(row);
			if (offset >= gy.size())
			{
				break;
			}
			if (contains(offset_rect_y(gy_row_rect(row), gy_dy), pos))
			{
				// Display newest graveyard entries first.
				const std::size_t card_idx = gy.size() - 1 - offset;
				if (this->graveyard_owner_ == human_player &&
					rules::can_cast_flashback(this->match_, this->catalog_, human_player, card_idx))
				{
					this->apply_target_flow_result(this->target_flow_.begin_flashback_from_graveyard(
						this->match_, this->catalog_, human_player, card_idx));
					return;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(gy[card_idx]);
				return;
			}
		}
	}

	void DuelState::handle_support_tap(const labrador::Vector2F& pos)
	{
		const float sup_dy = this->clamped_modal_dy(sup_frame_rect);
		if (contains(offset_rect_y(sup_close_btn, sup_dy), pos) ||
			!contains(offset_rect_y(sup_frame_rect, sup_dy), pos))
		{
			this->show_support_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (contains(offset_rect_y(sup_tab_you_btn, sup_dy), pos))
		{
			this->support_owner_ = human_player;
			this->support_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(sup_tab_opp_btn, sup_dy), pos))
		{
			this->support_owner_ = ai_player;
			this->support_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		const std::vector<int> ids = this->support_perm_ids_for(this->support_owner_);
		const int pages = total_pages(ids.size(), sup_items_per_page);
		if (pages > 1 && contains(offset_rect_y(sup_prev_btn, sup_dy), pos))
		{
			this->support_page_ = std::max(0, this->support_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(offset_rect_y(sup_next_btn, sup_dy), pos))
		{
			this->support_page_ = std::min(pages - 1, this->support_page_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		const int clamped_page = std::clamp(this->support_page_, 0, pages - 1);
		const std::size_t start = static_cast<std::size_t>(clamped_page * sup_items_per_page);
		for (int row = 0; row < sup_items_per_page; ++row)
		{
			const std::size_t idx = start + static_cast<std::size_t>(row);
			if (idx >= ids.size())
			{
				break;
			}
			if (!contains(offset_rect_y(gy_row_rect(row), sup_dy), pos))
			{
				continue;
			}
			const int perm_id = ids[idx];
			const rules::Permanent* perm = rules::find_permanent(this->match_, perm_id);
			const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
			if (perm == nullptr || def == nullptr)
			{
				return;
			}
			if (this->support_owner_ == human_player)
			{
				if (const std::optional<std::size_t> ab_idx = this->first_activatable_ability(perm_id))
				{
					this->show_support_modal_ = false;
					this->try_activate_human_ability(perm_id, *ab_idx);
					return;
				}
			}
			if (this->support_owner_ == human_player &&
				def->type == rules::CardType::artifact &&
				def->is_equipment)
			{
				const TargetFlowResult equip_res = this->target_flow_.begin_equip(
					this->match_, this->catalog_, human_player, perm_id);
				if (equip_res.status == TargetFlowStatus::advanced)
				{
					this->apply_target_flow_result(equip_res);
					return;
				}
			}
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(perm->card_id, perm_id);
			return;
		}
	}

	void DuelState::handle_log_tap(const labrador::Vector2F& pos)
	{
		const float log_dy = this->clamped_modal_dy(log_frame_rect);
		if (contains(offset_rect_y(log_close_btn, log_dy), pos) ||
			!contains(offset_rect_y(log_frame_rect, log_dy), pos))
		{
			this->show_log_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		const int pages = total_pages(this->match_.action_log.size(), log_items_per_page);
		if (pages > 1 && contains(offset_rect_y(log_prev_btn, log_dy), pos))
		{
			this->log_page_ = std::max(0, this->log_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(offset_rect_y(log_next_btn, log_dy), pos))
		{
			this->log_page_ = std::min(pages - 1, this->log_page_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
	}

	void DuelState::handle_help_tap(const labrador::Vector2F& pos)
	{
		const float help_dy = this->clamped_modal_dy(help_frame_rect);
		if (contains(offset_rect_y(help_close_btn, help_dy), pos) ||
			!contains(offset_rect_y(help_frame_rect, help_dy), pos))
		{
			this->show_rules_help_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	void DuelState::handle_menu_tap(const labrador::Vector2F& pos)
	{
		const float menu_dy = this->clamped_modal_dy(menu_frame_rect);
		const float confirm_dy = this->clamped_modal_dy(menu_confirm_frame_rect);
		if (this->menu_confirm_action_ != MenuConfirmAction::none)
		{
			if (contains(offset_rect_y(menu_confirm_yes_btn, confirm_dy), pos))
			{
				const MenuConfirmAction action = this->menu_confirm_action_;
				this->menu_confirm_action_ = MenuConfirmAction::none;
				this->menu_confirm_cursor_ = 1;
				this->clear_drag();
				this->session_->stop_rumble();
				if (action == MenuConfirmAction::puzzle_reset)
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_menu_overlay_ = false;
					this->start_match(this->seed_);
				}
				else if (action == MenuConfirmAction::restart)
				{
					if (!this->is_bracket_or_limited_mode())
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						++this->seed_;
						this->start_match(this->seed_);
					}
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_menu_overlay_ = false;
					this->match_.winner = ai_player;
					this->check_match_finished();
				}
				return;
			}
			if (contains(offset_rect_y(menu_confirm_cancel_btn, confirm_dy), pos) ||
				!contains(offset_rect_y(menu_confirm_frame_rect, confirm_dy), pos))
			{
				const bool was_puzzle_reset = (this->menu_confirm_action_ == MenuConfirmAction::puzzle_reset);
				this->menu_confirm_action_ = MenuConfirmAction::none;
				this->menu_confirm_cursor_ = 1;
				if (was_puzzle_reset)
				{
					this->show_menu_overlay_ = false;
				}
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}
		if (contains(offset_rect_y(menu_resume_btn, menu_dy), pos))
		{
			this->show_menu_overlay_ = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(menu_settings_btn, menu_dy), pos))
		{
			this->clear_drag();
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<SettingsState>(
				this->session_, false, std::function<void()>{}, false));
			return;
		}
		if (contains(offset_rect_y(menu_restart_btn, menu_dy), pos))
		{
			if (this->is_bracket_or_limited_mode())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				return;
			}
			this->menu_confirm_action_ = this->puzzle_mode_
				? MenuConfirmAction::puzzle_reset
				: MenuConfirmAction::restart;
			this->menu_confirm_cursor_ = 1;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(offset_rect_y(menu_concede_btn, menu_dy), pos))
		{
			this->menu_confirm_action_ = MenuConfirmAction::concede;
			this->menu_confirm_cursor_ = 1;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	void DuelState::handle_result_tap(const labrador::Vector2F& pos)
	{
		const float res_dy = this->clamped_modal_dy(res_frame_rect);
		if (!this->is_bracket_or_limited_mode() &&
			contains(offset_rect_y(res_rematch_btn, res_dy), pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			++this->seed_;
			this->start_match(this->seed_);
			return;
		}
		if (contains(this->result_exit_btn_rect(), pos))
		{
			this->leave_to_club_hall();
		}
	}

	void DuelState::update(float dt)
	{
		this->session_->poll_audio(dt);
		this->focus_pulse_ += dt;

		if (this->toast_timer_ > 0.0f)
		{
			this->toast_timer_ = std::max(0.0f, this->toast_timer_ - dt);
		}
		this->player_life_flash_ = std::max(0.0f, this->player_life_flash_ - dt * 2.5f);
		this->opp_life_flash_ = std::max(0.0f, this->opp_life_flash_ - dt * 2.5f);
		decay_anim_list(this->perm_flashes_, dt);
		decay_anim_list(this->perm_pop_ins_, dt);
		decay_anim_list(this->trigger_pulses_, dt);

		// Clamp selected hand index if hand shrank.
		if (this->selected_hand_index_.has_value() &&
			*this->selected_hand_index_ >= this->match_.players[human_player].hand.size())
		{
			this->selected_hand_index_.reset();
		}

		// Close stack popup automatically if stack emptied.
		if (this->show_stack_popup_ && this->match_.stack.empty())
		{
			this->show_stack_popup_ = false;
		}
		if (!this->selected_attacker_stack_card_id_.empty() &&
			(!rules::needs_attacker_declaration(this->match_) ||
				this->match_.active_player != human_player))
		{
			this->selected_attacker_stack_card_id_.clear();
		}

		const labrador::Keyboard& keyboard = *this->session_->app->keyboard();
		const PointerSnapshot ptr = this->pointer_.update(
			dt, *this->session_->app->mouse(), *this->session_->app->touch(),
			this->camera_, this->viewport_);
		const bool pointer_active = ptr.pressed || ptr.held || ptr.released;
		const UiInputSnapshot ui = this->session_->poll_ui_input(dt, pointer_active);

		// Keyboard-only duel convenience shortcuts.
		if (keyboard.pressed(labrador::Key::c) &&
			this->can_toggle_utility_modal() &&
			!rules::match_over(this->match_))
		{
			this->clear_primary_confirm();
			this->full_control_ = !this->full_control_;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(this->full_control_ ? "Full Control ON" : "Auto-Pass ON");
		}
		if (keyboard.pressed(labrador::Key::i))
		{
			(void)this->inspect_focused_target();
		}
		if (this->can_toggle_utility_modal())
		{
			if (keyboard.pressed(labrador::Key::h))
			{
				this->toggle_rules_help();
			}
			else if (keyboard.pressed(labrador::Key::l) &&
				this->match_.phase != rules::Phase::mulligan)
			{
				if (this->show_log_modal_)
				{
					this->show_log_modal_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else
				{
					this->open_log_modal();
				}
			}
			else if (keyboard.pressed(labrador::Key::g) &&
				this->match_.phase != rules::Phase::mulligan)
			{
				if (this->show_graveyard_modal_)
				{
					this->show_graveyard_modal_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else
				{
					this->open_graveyard_modal(human_player);
				}
			}
		}
		if (const int digit = pressed_digit_hotkey(keyboard); digit > 0)
		{
			(void)this->handle_digit_hotkey(digit);
		}

		if (this->primary_confirm_armed_)
		{
			this->primary_confirm_timer_ = std::max(0.0f, this->primary_confirm_timer_ - dt);
			if (this->primary_confirm_timer_ <= 0.0f || !this->primary_confirm_active())
			{
				this->clear_primary_confirm();
			}
		}
		if (this->self_target_confirm_armed_)
		{
			this->self_target_confirm_timer_ = std::max(0.0f, this->self_target_confirm_timer_ - dt);
			if (this->self_target_confirm_timer_ <= 0.0f || !this->target_flow_.awaiting_target())
			{
				this->clear_self_target_confirm();
			}
		}

		// Unified keyboard/gamepad navigation & cursoring across main zones and all overlays.
		this->handle_ui_nav(ui);

		// Right-click cancels active drag / top overlay / targeting, or immediately inspects card.
		bool right_handled = false;
		if (ptr.right_pressed)
		{
			this->handle_right_click(ptr.pos);
			right_handled = true;
		}

		// Handle pointer input (highest overlay wins).
		if (right_handled)
		{
		}
		else if (this->inspected_card_id_.has_value())
		{
			if (ptr.tap_released)
			{
				const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				const labrador::RectangleF act_btn(24.0f, frame_y + 332.0f, 240.0f, 34.0f);
				const int insp_pid = this->inspected_perm_id_;
				const std::optional<std::size_t> ab_idx = insp_pid >= 0
					? this->first_activatable_ability(insp_pid)
					: std::nullopt;
				if (ab_idx.has_value() && contains(act_btn, ptr.pos))
				{
					this->close_inspector();
					this->try_activate_human_ability(insp_pid, *ab_idx);
				}
				else
				{
					this->close_inspector();
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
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
		else if (this->human_needs_scry())
		{
			if (ptr.tap_released)
			{
				this->handle_scry_tap(ptr.pos);
			}
		}
		else if (this->human_needs_land_fetch())
		{
			if (ptr.tap_released)
			{
				this->handle_land_fetch_tap(ptr.pos);
			}
		}
		else if (this->human_needs_forced_sacrifice())
		{
			if (ptr.tap_released)
			{
				if (contains(this->current_layout().menu_btn_rect, ptr.pos))
				{
					this->show_menu_overlay_ = true;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else
				{
					this->dispatch_target_tap(ptr.pos);
				}
			}
		}
		else if (this->human_needs_forced_discard())
		{
			if (ptr.tap_released)
			{
				const auto layout = this->compute_hand_layout();
				for (auto it = layout.rbegin(); it != layout.rend(); ++it)
				{
					if (contains(it->rect, ptr.pos))
					{
						if (rules::resolve_forced_discard(this->match_, this->catalog_, human_player, it->hand_index))
						{
							this->session_->audio.play_sfx(SfxId::card_flip);
							this->show_toast("Card discarded");
							this->checkpoint_resume_state();
						}
						break;
					}
				}
			}
		}
		else if (this->target_flow_.awaiting_mode())
		{
			if (ptr.tap_released)
			{
				this->handle_modal_picker_tap(ptr.pos);
			}
		}
		else if (this->target_flow_.awaiting_x())
		{
			if (ptr.tap_released)
			{
				this->handle_x_stepper_tap(ptr.pos);
			}
		}
		else if (this->target_flow_.awaiting_sac_perm())
		{
			if (ptr.tap_released)
			{
				if (contains(this->current_layout().pass_btn, ptr.pos))
				{
					this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				}
				else
				{
					this->handle_additional_cost_sac_tap(ptr.pos);
				}
			}
		}
		else if (this->target_flow_.awaiting_discard_hand())
		{
			if (ptr.tap_released)
			{
				if (contains(this->current_layout().pass_btn, ptr.pos))
				{
					this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				}
				else
				{
					this->handle_additional_cost_discard_tap(ptr.pos);
				}
			}
		}
		else if (this->show_rules_help_)
		{
			if (ptr.tap_released)
			{
				this->handle_help_tap(ptr.pos);
			}
		}
		else if (this->show_log_modal_)
		{
			if (ptr.tap_released)
			{
				this->handle_log_tap(ptr.pos);
			}
		}
		else if (this->show_support_modal_)
		{
			if (ptr.tap_released)
			{
				this->handle_support_tap(ptr.pos);
			}
		}
		else if (this->show_graveyard_modal_)
		{
			if (ptr.tap_released)
			{
				this->handle_graveyard_tap(ptr.pos);
			}
		}
		else if (this->show_stack_popup_)
		{
			if (ptr.tap_released)
			{
				this->handle_stack_popup_tap(ptr.pos);
			}
		}
		else if (this->stack_picker_mode_ != StackPickerMode::none)
		{
			if (ptr.tap_released)
			{
				this->handle_stack_picker_tap(ptr.pos);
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
			if (ptr.drag_started)
			{
				this->handle_drag_started(ptr);
			}
			else if (this->drag_kind_ != DragKind::none)
			{
				if (ptr.dragging)
				{
					this->handle_drag_move(ptr);
				}
				if (ptr.drag_released)
				{
					this->handle_drag_released(ptr);
				}
				else if (!ptr.held)
				{
					this->clear_drag();
				}
			}
			else if (ptr.long_pressed)
			{
				this->handle_long_press(ptr.pos);
			}
			else if (ptr.tap_released)
			{
				const DuelLayoutRects layout = this->current_layout();
				if (this->handle_puzzle_hud_tap(ptr.pos))
				{
				}
				else if (contains(layout.menu_btn_rect, ptr.pos))
				{
					this->clear_primary_confirm();
					this->clear_drag();
					this->session_->stop_rumble();
					this->menu_confirm_action_ = MenuConfirmAction::none;
					this->menu_confirm_cursor_ = 1;
					this->show_menu_overlay_ = true;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (contains(layout.help_btn_rect, ptr.pos))
				{
					this->toggle_rules_help();
				}
				else if (contains(layout.log_btn_rect, ptr.pos))
				{
					this->open_log_modal();
				}
				else if (contains(layout.opp_gy_btn_rect, ptr.pos))
				{
					this->open_graveyard_modal(ai_player);
				}
				else if (contains(layout.player_gy_btn_rect, ptr.pos))
				{
					this->open_graveyard_modal(human_player);
				}
				else if (contains(layout.player_sup_btn_rect, ptr.pos))
				{
					this->open_support_modal(human_player);
				}
				else if (!this->match_.stack.empty() && contains(layout.stack_badge_rect, ptr.pos))
				{
					this->stack_page_ = 0;
					this->show_stack_popup_ = true;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (contains(layout.ctrl_btn, ptr.pos))
				{
					this->clear_primary_confirm();
					this->full_control_ = !this->full_control_;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast(this->full_control_ ? "Full Control ON" : "Auto-Pass ON");
				}
				else if (this->human_needs_trigger_target())
				{
					this->dispatch_target_tap(ptr.pos);
				}
				else if (contains(layout.pass_btn, ptr.pos) && this->primary_button_enabled())
				{
					this->trigger_primary_action();
				}
				else if (this->selected_hand_index_.has_value() &&
					!rules::needs_attacker_declaration(this->match_) &&
					this->match_.players[human_player].hand.size() > *this->selected_hand_index_ &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_]) != nullptr &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_])->cycling_cost.has_value() &&
					contains(layout.cycle_mid_btn, ptr.pos))
				{
					this->try_cycle_selected_card();
				}
				else if (this->selected_hand_index_.has_value() &&
					!rules::needs_attacker_declaration(this->match_) &&
					this->match_.players[human_player].hand.size() > *this->selected_hand_index_ &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_]) != nullptr &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_])->cycling_cost.has_value() &&
					contains(layout.cycle_left_btn, ptr.pos))
				{
					this->try_play_or_begin_targeting(*this->selected_hand_index_);
				}
				else if (contains(layout.mid_action_btn, ptr.pos))
				{
					if (rules::needs_attacker_declaration(this->match_) &&
						this->match_.active_player == human_player)
					{
						if (!this->selected_attacker_stack_card_id_.empty())
						{
							const auto elig = this->eligible_stack_attackers(this->selected_attacker_stack_card_id_);
							if (elig.size() > 1)
							{
								this->adjust_attacker_stack(this->selected_attacker_stack_card_id_, 0, true);
							}
						}
						else if (!this->pending_attackers_.empty())
						{
							this->pending_attackers_.clear();
							this->session_->audio.play_sfx(SfxId::ui_back);
							this->show_toast("Attackers cleared");
						}
					}
					else if (this->selected_hand_index_.has_value())
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(this->match_.players[human_player].hand[*this->selected_hand_index_]);
					}
				}
				else if (contains(layout.left_action_btn, ptr.pos))
				{
					if (rules::needs_attacker_declaration(this->match_) &&
						this->match_.active_player == human_player)
					{
						if (!this->selected_attacker_stack_card_id_.empty() &&
							this->eligible_stack_attackers(this->selected_attacker_stack_card_id_).size() > 1)
						{
							this->adjust_attacker_stack(this->selected_attacker_stack_card_id_, -1, false);
						}
						else
						{
							this->selected_attacker_stack_card_id_.clear();
							this->pending_attackers_.clear();
							for (const rules::Permanent& perm : this->match_.battlefield)
							{
								if (rules::can_attack(this->match_, perm, this->catalog_))
								{
									this->pending_attackers_.push_back(perm.instance_id);
								}
							}
							this->session_->audio.play_sfx(SfxId::ui_tap);
							this->show_toast("All eligible selected");
						}
					}
					else if (this->selected_hand_index_.has_value())
					{
						this->try_play_or_begin_targeting(*this->selected_hand_index_);
					}
				}
				else if (this->target_flow_.is_targeting(this->match_, human_player))
				{
					this->dispatch_target_tap(ptr.pos);
				}
				else if (in_duel_hand_band(layout, ptr.pos.y))
				{
					this->handle_hand_tap(ptr.pos);
				}
				else
				{
					this->handle_board_tap(ptr.pos);
				}
			}
		}

		// AI stepping (pauses during overlays / match over).
		const bool modal_open =
			this->show_menu_overlay_ ||
			this->show_rules_help_ ||
			this->show_log_modal_ ||
			this->show_support_modal_ ||
			this->show_graveyard_modal_ ||
			this->stack_picker_mode_ != StackPickerMode::none ||
			this->show_stack_popup_ ||
			this->target_flow_.awaits_modal_overlay() ||
			this->inspected_card_id_.has_value();

		this->vfx_.update(dt, this->session_->save.reduce_motion);
		this->transition_.update(dt, this->session_->save.reduce_motion);
		if (modal_open || rules::match_over(this->match_) ||
			this->match_.phase == rules::Phase::mulligan)
		{
			this->clear_drag();
		}

		if (!modal_open && !rules::match_over(this->match_))
		{
			const bool ai_needs_mull =
				this->match_.phase == rules::Phase::mulligan &&
				(!this->match_.players[ai_player].mulligan_kept ||
					this->match_.players[ai_player].bottom_cards_needed > 0);
			const bool ai_needs_scry =
				rules::needs_scry_choice(this->match_) &&
				this->match_.pending_scry->player == ai_player;
			const bool ai_needs_fdisc =
				rules::needs_forced_discard(this->match_) &&
				this->match_.pending_discard->player == ai_player;
			const bool ai_needs_fsac =
				rules::needs_forced_sacrifice(this->match_) &&
				this->match_.pending_sacrifice->player == ai_player;
			const bool ai_needs_fetch =
				rules::needs_land_fetch(this->match_) &&
				this->match_.pending_land_fetch->player == ai_player;
			const bool ai_needs_trig = this->ai_needs_trigger_target();
			const bool ai_needs_action =
				ai_needs_mull ||
				ai_needs_scry ||
				ai_needs_fdisc ||
				ai_needs_fsac ||
				ai_needs_fetch ||
				ai_needs_trig ||
				(rules::needs_attacker_declaration(this->match_) && this->match_.active_player == ai_player) ||
				(rules::needs_blocker_declaration(this->match_) && (1 - this->match_.active_player) == ai_player) ||
				(rules::needs_cleanup_discard(this->match_) && this->match_.active_player == ai_player) ||
				(this->match_.phase != rules::Phase::mulligan &&
					!rules::needs_scry_choice(this->match_) &&
					!rules::needs_forced_discard(this->match_) &&
					!rules::needs_forced_sacrifice(this->match_) &&
					!rules::needs_land_fetch(this->match_) &&
					!rules::needs_trigger_target(this->match_) &&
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
					if (rules::step_ai(this->match_, this->catalog_, ai_player, &summary, this->ai_tier_))
					{
						if (!summary.empty() && summary != "AI waits")
						{
							this->show_toast(summary, 1.4f);
						}
						this->enforce_puzzle_turn_limit();
						this->check_match_finished();
					}
					this->ai_timer_ = this->current_ai_step_delay();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
				}
			}
			else if (!this->target_flow_.is_busy(this->match_, human_player) &&
				rules::should_auto_pass(this->match_, this->catalog_, human_player, this->full_control_))
			{
				this->auto_pass_timer_ -= dt;
				if (this->auto_pass_timer_ <= 0.0f)
				{
					rules::pass_priority(this->match_, this->catalog_, human_player);
					this->ai_timer_ = this->current_ai_step_delay();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->enforce_puzzle_turn_limit();
					this->check_match_finished();
				}
			}
		}

		// Observe all state deltas for SFX & visual pop-in/flash/pulse juice.
		this->observe_match_feedback();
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
		const labrador::RenderResources& resources = *this->session_->app->render_resources();
		const PaletteColours& pal = this->session_->palette;
		const labrador::FontHandle title_font = this->session_->title_font;
		const labrador::FontHandle mono_font = this->session_->mono_font;
		const labrador::FontHandle small_font = this->session_->small_font;
		const PackAssets* assets = &this->session_->assets;

		list.set_viewport(this->viewport_);
		const labrador::Vector2F shake = this->vfx_.shake_offset(this->session_->save.reduce_motion);
		labrador::Camera shaken_cam = this->camera_;
		shaken_cam.translation = labrador::Vector2F(
			this->camera_.translation.x + shake.x,
			this->camera_.translation.y + shake.y);
		list.set_camera(shaken_cam);
		list.set_filter(labrador::TextureFilter::point);

		// Base background.
		const float cam_scale = this->camera_.scale;
		const DuelLayoutRects layout = this->current_layout();
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		const bool human_trig = this->human_needs_trigger_target();
		const bool human_sac = this->human_needs_forced_sacrifice();
		const bool human_fetch = this->human_needs_land_fetch();
		const std::optional<std::size_t> drag_hand_idx =
			(this->drag_kind_ == DragKind::hand_card &&
				this->hand_card_needs_drag_target(this->drag_hand_index_))
				? std::optional<std::size_t>(this->drag_hand_index_)
				: std::nullopt;
		const bool is_drag_targeting = drag_hand_idx.has_value();
		const bool is_targeting = this->target_flow_.is_targeting(this->match_, human_player, drag_hand_idx);
		const std::vector<rules::Target> legal_targets = is_targeting
			? this->target_flow_.legal_targets(this->match_, this->catalog_, human_player, drag_hand_idx)
			: std::vector<rules::Target>{};
		const PendingCastState& pc = this->target_flow_.state();
		const rules::Target active_primary_target = this->target_flow_.primary_target();
		const TargetPromptInfo prompt = this->target_flow_.active_prompt_text(
			this->match_, this->catalog_, human_player);
		std::vector<rules::BlockAssignment> preview_blocks = this->pending_blocks_.empty()
			? this->match_.combat.blocks
			: this->pending_blocks_;
		if (this->drag_kind_ == DragKind::blocker &&
			this->drag_perm_id_ >= 0 &&
			this->drag_hover_attacker_id_ >= 0)
		{
			preview_blocks.erase(
				std::remove_if(preview_blocks.begin(), preview_blocks.end(),
					[id = this->drag_perm_id_](const rules::BlockAssignment& b)
					{
						return b.blocker_id == id;
					}),
				preview_blocks.end());
			preview_blocks.push_back(rules::BlockAssignment{
				this->drag_perm_id_,
				this->drag_hover_attacker_id_,
			});
		}
		const std::vector<CombatTradeBadge> trade_badges =
			this->compute_combat_trade_badges(preview_blocks);

		const auto& p0 = this->match_.players[human_player];
		const auto& p1 = this->match_.players[ai_player];

		// === Opponent Top Bar (extracted to DuelHud) ===
		const std::vector<DuelLandBadge> opp_lands = this->compute_land_badges(ai_player, layout);
		const std::string_view mod_tag = (this->match_.modifier != rules::DuelModifier::none)
			? std::string_view(world::modifier_info(this->match_.modifier).short_tag)
			: std::string_view{};
		draw_duel_top_bar(list, resources, mono_font, small_font, assets, layout, pal,
			DuelHudTopBarModel{
				this->npc_.name,
				this->npc_.portrait,
				p1.life,
				static_cast<int>(p1.hand.size()),
				static_cast<int>(p1.library.size()),
				static_cast<int>(p1.graveyard.size()),
				static_cast<int>(p1.exile.size()),
				contains_target(legal_targets, rules::Target{ rules::TargetKind::player, ai_player }),
				this->opp_life_flash_ > 0.05f,
				this->show_rules_help_,
				this->show_log_modal_,
				this->show_menu_overlay_,
				this->show_graveyard_modal_ && this->graveyard_owner_ == ai_player,
				mod_tag,
				opp_lands,
				cam_scale,
			});

		// === Opponent & Player Creature Slots (fixed portrait cap, no scroll) ===
		const auto opp_slot_frames = this->compute_slot_frames(layout.opp_creature_y);
		const auto plr_slot_frames = this->compute_slot_frames(layout.player_creature_y);
		for (const labrador::RectangleF& frame : opp_slot_frames)
		{
			draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f), 1.0f);
		}
		for (const labrador::RectangleF& frame : plr_slot_frames)
		{
			draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f), 1.0f);
		}

		const auto opp_slots = this->compute_board_slots(ai_player, layout.opp_creature_y);
		const auto plr_slots = this->compute_board_slots(human_player, layout.player_creature_y);

		auto draw_slot_row = [&](int controller, const std::vector<BoardSlotItem>& slots)
		{
			for (const BoardSlotItem& slot : slots)
			{
				const int rep_id = this->representative_perm_id(slot);
				const rules::Permanent* perm = rules::find_permanent(this->match_, rep_id);
				const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
				if (perm == nullptr || def == nullptr)
				{
					continue;
				}

				TileHighlight hl = TileHighlight::normal;
				bool any_target = false;
				bool any_selected_blk = false;
				bool any_atk = false;
				bool any_can_atk = false;
				bool any_blocking = false;
				float pop = 0.0f;
				float hit_flash = 0.0f;
				float trig_pulse = 0.0f;

				for (const int id : slot.instance_ids)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, id);
					if (p == nullptr) continue;
					if (is_targeting &&
						contains_target(legal_targets, rules::Target{ rules::TargetKind::permanent, id }))
					{
						any_target = true;
					}
					if (controller == human_player && this->selected_blocker_id_ == id)
					{
						any_selected_blk = true;
					}
					if ((controller == human_player && contains_id(this->pending_attackers_, id)) ||
						contains_id(this->match_.combat.attackers, id))
					{
						any_atk = true;
					}
					if (controller == human_player &&
						rules::needs_attacker_declaration(this->match_) &&
						this->match_.active_player == human_player &&
						rules::can_attack(this->match_, *p, this->catalog_))
					{
						any_can_atk = true;
					}
					if (controller == human_player)
					{
						for (const auto& b : this->pending_blocks_)
						{
							if (b.blocker_id == id) any_blocking = true;
						}
						for (const auto& b : this->match_.combat.blocks)
						{
							if (b.blocker_id == id) any_blocking = true;
						}
					}
					pop = std::max(pop, anim_ratio(this->perm_pop_ins_, id));
					hit_flash = std::max(hit_flash, anim_ratio(this->perm_flashes_, id) * 0.65f);
					trig_pulse = std::max(trig_pulse, anim_ratio(this->trigger_pulses_, id));
				}

				const bool selected_stk = controller == human_player &&
					slot.is_token_stack &&
					rules::needs_attacker_declaration(this->match_) &&
					this->selected_attacker_stack_card_id_ == slot.card_id;

				const bool is_primary_fight =
					active_primary_target.kind == rules::TargetKind::permanent &&
					contains_id(slot.instance_ids, active_primary_target.id);
				const bool is_sac_candidate =
					(human_sac || this->target_flow_.awaiting_sac_perm()) &&
					controller == human_player;

				if (is_sac_candidate) hl = TileHighlight::danger;
				else if (is_primary_fight) hl = TileHighlight::selected;
				else if (any_target) hl = TileHighlight::target;
				else if (any_selected_blk || selected_stk) hl = TileHighlight::selected;
				else if (any_atk) hl = TileHighlight::attacking;
				else if (any_can_atk) hl = TileHighlight::playable;
				else if (any_blocking) hl = TileHighlight::blocking;

				const float pop_offset_y = (controller == human_player ? 1.0f : -1.0f) * std::round(pop * 6.0f);
				const labrador::RectangleF draw_rect(
					slot.rect.x,
					slot.rect.y + pop_offset_y,
					slot.rect.width,
					slot.rect.height);
				const float flash_alpha = std::max(hit_flash, pop * 0.42f);

				if (trig_pulse > 0.02f)
				{
					const float expand = 2.0f + std::round(trig_pulse * 2.0f);
					const labrador::RectangleF glow_rect(
						draw_rect.x - expand,
						draw_rect.y - expand,
						draw_rect.width + expand * 2.0f,
						draw_rect.height + expand * 2.0f);
					list.draw_rect(glow_rect, pal.accent.premultiplied(trig_pulse * 0.85f));
				}

				if (slot.is_token_stack)
				{
					const TokenStackVisual stack_vis = this->summarize_token_stack(slot);
					draw_compact_creature_tile(list, resources, small_font, draw_rect,
						*perm, *def, pal, hl, flash_alpha, assets, &stack_vis,
						&this->match_, &this->catalog_, this->attached_count_for(perm->instance_id));
				}
				else
				{
					const bool show_act = (controller == human_player &&
						this->first_activatable_ability(perm->instance_id).has_value());
					draw_compact_creature_tile(list, resources, small_font, draw_rect,
						*perm, *def, pal, hl, flash_alpha, assets, nullptr,
						&this->match_, &this->catalog_, this->attached_count_for(perm->instance_id),
						show_act);
				}

				// Ward surcharge badge while human is targeting an opponent's warded permanent.
				if (is_targeting && any_target && controller == ai_player)
				{
					const int ward = rules::effective_ward_cost(this->match_, *perm, this->catalog_);
					if (ward > 0)
					{
						const std::string wt = "+W" + std::to_string(ward);
						const float ww = std::max(20.0f, measure_ui_text(resources, small_font, wt, cam_scale).x + 4.0f);
						const float ward_min_y = layout.opp_bar.y + layout.opp_bar.height + 1.0f;
						const labrador::RectangleF wbox(
							draw_rect.x + draw_rect.width - ww - 1.0f,
							std::max(ward_min_y, draw_rect.y - 9.0f),
							ww, 9.5f);
						list.draw_rect(wbox, pal.mana_colors[1]);
						draw_centered_text(list, resources, small_font, wbox,
							wt, contrasting_ink(pal.mana_colors[1]));
					}
				}

				// Combat lethality / trade preview badge during combat_blockers.
				// Placed facing the center bar so it never collides with Ward, opp_bar, or player_land_bar.
				for (const CombatTradeBadge& tb : trade_badges)
				{
					if (!contains_id(slot.instance_ids, tb.perm_id))
					{
						continue;
					}
					const labrador::Colour badge_bg = tb.is_danger
						? pal.danger
						: (tb.is_trade ? pal.accent : (tb.is_trample ? pal.mana_colors[4] : pal.success));
					const float bw = std::min(
						draw_rect.width + 6.0f,
						std::max(28.0f, measure_ui_text(resources, small_font, tb.label, cam_scale).x + 6.0f));
					const float badge_y = (controller == ai_player)
						? (draw_rect.y + draw_rect.height - 1.0f)
						: std::min(layout.player_land_bar.y - 10.5f, draw_rect.y - 9.5f);
					const labrador::RectangleF bbox(
						std::floor(draw_rect.x + (draw_rect.width - bw) * 0.5f),
						badge_y,
						bw, 9.5f);
					list.draw_rect(bbox, badge_bg);
					draw_centered_text(list, resources, small_font, bbox,
						tb.label, contrasting_ink(badge_bg));
					break;
				}
			}
		};

		draw_slot_row(ai_player, opp_slots);

		// === Center Phase Bar (extracted to DuelHud) ===
		std::string status_line;
		bool status_accent = false;
		bool status_danger = false;
		if (human_trig || human_sac)
		{
			status_line = prompt.text;
			status_accent = prompt.is_accent;
			status_danger = prompt.is_danger;
		}
		else if (human_fetch)
		{
			status_line = "FETCH LAND: pick a color";
			status_accent = true;
		}
		else if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			status_line = this->toast_text_;
			status_accent = is_targeting;
		}
		else if (!prompt.text.empty())
		{
			status_line = prompt.text;
			status_accent = prompt.is_accent;
			status_danger = prompt.is_danger;
		}
		else
		{
			status_line = (this->match_.priority_player == human_player)
				? "Your priority"
				: "Opponent thinking...";
		}
		draw_duel_center_bar(list, resources, mono_font, small_font, layout, pal,
			DuelHudCenterBarModel{
				this->match_.turn_number,
				this->match_.active_player == human_player,
				this->match_.phase,
				status_line,
				status_accent || human_trig,
				status_danger,
				this->match_.stack.size(),
				cam_scale,
			});

		// === Player Creature Row ===
		draw_slot_row(human_player, plr_slots);

		// Deduplicated pixel attack / block arrows across center bar.
		auto find_slot_index = [](const std::vector<BoardSlotItem>& slots, int id) -> int
		{
			for (std::size_t i = 0; i < slots.size(); ++i)
			{
				if (contains_id(slots[i].instance_ids, id)) return static_cast<int>(i);
			}
			return -1;
		};

		struct ArrowGroup
		{
			bool player_blocking = true;
			int src_idx = 0;
			int dst_idx = 0;
			int count = 0;
		};
		std::vector<ArrowGroup> arrow_groups;
		const auto& active_blocks = this->pending_blocks_.empty()
			? this->match_.combat.blocks
			: this->pending_blocks_;
		for (const auto& b : active_blocks)
		{
			bool player_blk = true;
			int src_idx = find_slot_index(plr_slots, b.blocker_id);
			int dst_idx = find_slot_index(opp_slots, b.attacker_id);
			if (src_idx < 0 || dst_idx < 0)
			{
				player_blk = false;
				src_idx = find_slot_index(opp_slots, b.blocker_id);
				dst_idx = find_slot_index(plr_slots, b.attacker_id);
			}
			if (src_idx < 0 || dst_idx < 0)
			{
				continue;
			}
			bool merged = false;
			for (ArrowGroup& g : arrow_groups)
			{
				if (g.player_blocking == player_blk && g.src_idx == src_idx && g.dst_idx == dst_idx)
				{
					++g.count;
					merged = true;
					break;
				}
			}
			if (!merged)
			{
				arrow_groups.push_back(ArrowGroup{ player_blk, src_idx, dst_idx, 1 });
			}
		}

		for (const ArrowGroup& g : arrow_groups)
		{
			const labrador::RectangleF& br = g.player_blocking
				? plr_slots[static_cast<std::size_t>(g.src_idx)].rect
				: opp_slots[static_cast<std::size_t>(g.src_idx)].rect;
			const labrador::RectangleF& ar = g.player_blocking
				? opp_slots[static_cast<std::size_t>(g.dst_idx)].rect
				: plr_slots[static_cast<std::size_t>(g.dst_idx)].rect;
			const labrador::Vector2F from(
				br.x + br.width * 0.5f,
				g.player_blocking ? br.y : (br.y + br.height));
			const labrador::Vector2F to(
				ar.x + ar.width * 0.5f,
				g.player_blocking ? (ar.y + ar.height) : ar.y);
			const labrador::Colour col = g.player_blocking ? pal.mana_colors[1] : pal.danger;
			draw_pixel_arrow(list, from, to, col, 2.5f);
			if (g.count > 1)
			{
				const std::string mult = "x" + std::to_string(g.count);
				const float mw = std::max(16.0f, measure_ui_text(resources, small_font, mult, cam_scale).x + 6.0f);
				const labrador::RectangleF pill(
					std::floor((from.x + to.x - mw) * 0.5f),
					std::floor((from.y + to.y - 10.0f) * 0.5f),
					mw, 10.0f);
				if (colorblind_mode())
				{
					draw_panel(list, pill, labrador::Colour(8, 10, 14), col, 1.0f);
				}
				else
				{
					list.draw_rect(pill, col);
				}
				draw_centered_text(list, resources, small_font, pill, mult, contrasting_ink(col));
			}
		}

		// === Player Grouped Lands & Floating Mana (extracted to DuelHud) ===
		const std::vector<DuelLandBadge> plr_lands = this->compute_land_badges(human_player, layout);
		draw_duel_land_strip(list, resources, small_font, layout, pal,
			DuelHudLandStripModel{
				plr_lands,
				&p0.mana_pool,
				!p0.manual_tapped_lands.empty(),
			});

		// === Player Status Strip (extracted to DuelHud) ===
		const int total_supports =
			static_cast<int>(this->support_perm_ids_for(human_player).size());
		draw_duel_player_bar(list, resources, mono_font, small_font, layout, pal,
			DuelHudPlayerBarModel{
				p0.life,
				static_cast<int>(p0.hand.size()),
				static_cast<int>(p0.library.size()),
				total_supports,
				static_cast<int>(p0.exile.size()),
				static_cast<int>(p0.graveyard.size()),
				contains_target(legal_targets, rules::Target{ rules::TargetKind::player, human_player }),
				this->player_life_flash_ > 0.05f,
				this->show_support_modal_ ||
					this->target_flow_.active_mode(this->match_, human_player) == TargetingMode::equip_ability,
				this->show_graveyard_modal_ && this->graveyard_owner_ == human_player,
				this->has_flashback_in_graveyard(),
			});

		// === Puzzle / Tutorial Banner Strip (extracted to DuelHud) ===
		std::string puzzle_diff_txt;
		int puzzle_turns_left = 0;
		std::string tutorial_hint;
		if (this->puzzle_mode_)
		{
			puzzle_turns_left = std::max(0, this->puzzle_.turn_limit - this->match_.turn_number + 1);
			puzzle_diff_txt = std::string(world::to_string(this->puzzle_.difficulty));
			for (char& ch : puzzle_diff_txt)
			{
				if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
			}
		}
		else if (this->tutorial_mode_ && this->match_.phase != rules::Phase::mulligan)
		{
			tutorial_hint = tutorial_hint_for_state(
				this->match_, this->catalog_, is_targeting, this->selected_hand_index_.has_value());
		}
		draw_duel_banner_strip(list, resources, small_font, layout, pal,
			DuelHudBannerModel{
				this->puzzle_mode_,
				puzzle_turns_left,
				!this->puzzle_.hint.empty(),
				this->show_puzzle_hint_,
				puzzle_diff_txt,
				this->tutorial_mode_ && this->match_.phase != rules::Phase::mulligan,
				tutorial_hint,
				cam_scale,
			});

		// === Overlapping Hand Fan (zero scroll arrows) ===
		const auto hand_layout = this->compute_hand_layout();
		const CardLayoutItem* selected_hand_item = nullptr;
		for (const CardLayoutItem& item : hand_layout)
		{
			const bool selected = this->selected_hand_index_.has_value() &&
				*this->selected_hand_index_ == item.hand_index;
			if (selected)
			{
				selected_hand_item = &item;
				continue;
			}
			const rules::CardDef* def = this->catalog_.find(p0.hand[item.hand_index]);
			if (def == nullptr) continue;
			const bool playable = !human_trig &&
				(rules::can_play_land(this->match_, this->catalog_, human_player, item.hand_index) ||
					rules::can_cast_card(this->match_, this->catalog_, human_player, item.hand_index));
			draw_hand_card_tile(list, resources, small_font, item.rect, *def,
				pal, playable, false, assets);
		}
		if (selected_hand_item != nullptr)
		{
			const rules::CardDef* def = this->catalog_.find(p0.hand[selected_hand_item->hand_index]);
			if (def != nullptr)
			{
				const bool playable = !human_trig &&
					(rules::can_play_land(this->match_, this->catalog_, human_player, selected_hand_item->hand_index) ||
						rules::can_cast_card(this->match_, this->catalog_, human_player, selected_hand_item->hand_index));
				draw_hand_card_tile(list, resources, small_font, selected_hand_item->rect, *def,
					pal, playable, true, assets);
			}
		}

		// === Bottom Action Bar (extracted to DuelHud) ===
		DuelHudBottomBarModel bottom_model;
		std::string left_lbl;
		std::string mid_lbl;
		const std::string primary_lbl = this->primary_button_label();
		bottom_model.full_control = this->full_control_;
		bottom_model.primary_label = primary_lbl;
		bottom_model.primary_enabled = this->primary_button_enabled();
		bottom_model.primary_accent = bottom_model.primary_enabled && !pc.active;

		if (rules::needs_attacker_declaration(this->match_) &&
			this->match_.active_player == human_player)
		{
			const std::vector<int> elig = !this->selected_attacker_stack_card_id_.empty()
				? this->eligible_stack_attackers(this->selected_attacker_stack_card_id_)
				: std::vector<int>{};
			if (elig.size() > 1)
			{
				int cur_atk = 0;
				for (const int id : elig)
				{
					if (contains_id(this->pending_attackers_, id)) ++cur_atk;
				}
				left_lbl = "-1 TKN";
				mid_lbl = "ALL " + std::to_string(elig.size());
				bottom_model.left_visible = true;
				bottom_model.left_label = left_lbl;
				bottom_model.left_enabled = cur_atk > 0;
				bottom_model.mid_visible = true;
				bottom_model.mid_label = mid_lbl;
				bottom_model.mid_enabled = true;
				bottom_model.mid_active = cur_atk == static_cast<int>(elig.size());
			}
			else
			{
				left_lbl = "ALL ATK";
				bottom_model.left_visible = true;
				bottom_model.left_label = left_lbl;
				bottom_model.left_enabled = true;
				if (!this->pending_attackers_.empty())
				{
					mid_lbl = "CLEAR";
					bottom_model.mid_visible = true;
					bottom_model.mid_label = mid_lbl;
					bottom_model.mid_enabled = true;
				}
			}
		}
		else if (this->selected_hand_index_.has_value())
		{
			const rules::CardDef* sel = this->catalog_.find(p0.hand[*this->selected_hand_index_]);
			const bool is_land = sel != nullptr && sel->type == rules::CardType::land;
			const bool can_act = !human_trig && (is_land
				? rules::can_play_land(this->match_, this->catalog_, human_player, *this->selected_hand_index_)
				: rules::can_cast_card(this->match_, this->catalog_, human_player, *this->selected_hand_index_));
			left_lbl = is_land ? "PLAY" : "CAST";
			bottom_model.left_visible = true;
			bottom_model.left_label = left_lbl;
			bottom_model.left_enabled = can_act;
			bottom_model.left_active = can_act;
			if (sel != nullptr && sel->cycling_cost.has_value())
			{
				const bool can_cyc = !human_trig &&
					rules::can_cycle_card(this->match_, this->catalog_, human_player, *this->selected_hand_index_);
				mid_lbl = "CYC " + rules::format_mana_cost(*sel->cycling_cost);
				bottom_model.use_cycle_widths = true;
				bottom_model.mid_visible = true;
				bottom_model.mid_label = mid_lbl;
				bottom_model.mid_enabled = can_cyc;
				bottom_model.mid_accent = can_cyc;
			}
			else
			{
				mid_lbl = "INFO";
				bottom_model.mid_visible = true;
				bottom_model.mid_label = mid_lbl;
				bottom_model.mid_enabled = true;
			}
		}
		draw_duel_bottom_bar(list, resources, mono_font, small_font, layout, pal, bottom_model);
		if (this->primary_confirm_active())
		{
			draw_outline_rect(list, layout.pass_btn, pal.danger, 2.0f);
		}

		// === Overlays ===
		if (this->match_.phase == rules::Phase::mulligan)
		{
			const float mull_dy = this->clamped_modal_dy(mull_frame_rect);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.75f));
			draw_panel(list, offset_rect_y(mull_frame_rect, mull_dy),
				pal.accent, pal.panel, 2.0f);
			const std::string hdr = !p0.mulligan_kept
				? "OPENING HAND"
				: (p0.bottom_cards_needed > 0
					? "BOTTOM " + std::to_string(p0.bottom_cards_needed) + " CARD(S)"
					: "WAITING...");
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(16.0f, 88.0f + mull_dy, 256.0f, 26.0f), hdr, pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(16.0f, 118.0f + mull_dy, 256.0f, 18.0f),
				p0.mulligan_kept ? "Tap card to put on bottom" : "Tap card to inspect",
				pal.text_muted);

			const int cols = 4;
			for (std::size_t i = 0; i < p0.hand.size(); ++i)
			{
				const rules::CardDef* def = this->catalog_.find(p0.hand[i]);
				if (def == nullptr) continue;
				const int row = static_cast<int>(i) / cols;
				const int col = static_cast<int>(i) % cols;
				const labrador::RectangleF rect(
					28.0f + static_cast<float>(col) * 58.0f,
					146.0f + mull_dy + static_cast<float>(row) * 102.0f,
					52.0f, 94.0f);
				draw_hand_card_tile(list, resources, small_font, rect, *def,
					pal, p0.mulligan_kept && p0.bottom_cards_needed > 0, false, assets);
			}

			if (!p0.mulligan_kept)
			{
				draw_button(list, resources, mono_font, offset_rect_y(mull_keep_btn, mull_dy), "KEEP",
					pal, true, false, true);
				draw_button(list, resources, mono_font, offset_rect_y(mull_redraw_btn, mull_dy),
					"MULL (" + std::to_string(p0.mulligans_taken) + ")", pal);
			}

			if (this->tutorial_mode_)
			{
				const std::string hint = tutorial_hint_for_state(
					this->match_, this->catalog_, false, false);
				const labrador::RectangleF mull_hint_rect(22.0f, 448.0f + mull_dy, 244.0f, 18.0f);
				draw_panel(list, mull_hint_rect, pal.accent, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, mull_hint_rect,
					truncate_text(resources, small_font, hint, mull_hint_rect.width - 10.0f, cam_scale),
					pal.accent);
			}

			draw_button(list, resources, small_font, layout.menu_btn_rect, "MENU",
				pal, true, this->show_menu_overlay_);
		}

		if (this->show_stack_popup_ && !this->match_.stack.empty())
		{
			const float stack_dy = this->clamped_modal_dy(stack_frame_rect);
			const labrador::RectangleF s_frame = offset_rect_y(stack_frame_rect, stack_dy);
			const bool counter_mode = this->target_flow_.counter_target_mode();
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.74f));
			draw_panel(list, s_frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(s_frame.x, s_frame.y + 8.0f, s_frame.width, 22.0f),
				counter_mode ? "PICK SPELL TO COUNTER" : "STACK (TOP RESOLVES 1ST)",
				pal.accent);

			const int pages = total_pages(this->match_.stack.size(), stack_items_per_page);
			const int page = std::clamp(this->stack_page_, 0, pages - 1);
			const std::size_t start = static_cast<std::size_t>(page * stack_items_per_page);
			for (int row = 0; row < stack_items_per_page; ++row)
			{
				const std::size_t offset = start + static_cast<std::size_t>(row);
				if (offset >= this->match_.stack.size())
				{
					break;
				}
				const std::size_t idx = this->match_.stack.size() - 1 - offset;
				const rules::StackItem& item = this->match_.stack[idx];
				const rules::CardDef* def = this->catalog_.find(item.card_id);
				const bool is_trigger = (item.kind == rules::StackItemKind::triggered_ability);
				const bool is_activated = (item.kind == rules::StackItemKind::activated_ability);
				const bool can_counter_row =
					counter_mode && item.kind == rules::StackItemKind::spell;
				const std::string kind_tag = is_trigger
					? trigger_tag_text(item.trigger_event)
					: (is_activated ? "[EQUIP]" : "[SPELL]");
				const std::string line1 =
					std::to_string(offset + 1) + ". " + kind_tag + " " +
					(def != nullptr ? def->name : item.card_id) +
					(item.controller == human_player ? " [YOU]" : " [OPP]");
				const std::string line2 = this->format_stack_target_line(item);

				const labrador::RectangleF row_rect = offset_rect_y(stack_row_rect(row), stack_dy);
				draw_panel(list, row_rect,
					(can_counter_row || is_trigger) ? pal.accent : pal.border,
					pal.panel_alt,
					can_counter_row ? 2.0f : 1.0f);
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, line1, can_counter_row ? 182.0f : 220.0f, cam_scale),
					labrador::Vector2F(row_rect.x + 6.0f, row_rect.y + 6.0f),
					(can_counter_row || is_trigger) ? pal.accent : pal.text);
				if (!line2.empty())
				{
					draw_ui_text(list, small_font,
						truncate_text(resources, small_font, line2, can_counter_row ? 182.0f : 220.0f, cam_scale),
						labrador::Vector2F(row_rect.x + 6.0f, row_rect.y + 22.0f),
						pal.text_muted);
				}
				if (can_counter_row)
				{
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(row_rect.x + row_rect.width - 42.0f, row_rect.y, 38.0f, row_rect.height),
						"CNTR", pal.accent);
				}
			}

			if (pages > 1)
			{
				draw_button(list, resources, mono_font, offset_rect_y(stack_prev_btn, stack_dy), "<", pal, page > 0);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(84.0f, 374.0f + stack_dy, 60.0f, 36.0f),
					std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
				draw_button(list, resources, mono_font, offset_rect_y(stack_next_btn, stack_dy), ">", pal, page + 1 < pages);
			}
			draw_button(list, resources, small_font, offset_rect_y(stack_close_btn, stack_dy),
				counter_mode ? "CANCEL" : "CLOSE", pal, true, false, true);
		}

		if (this->stack_picker_mode_ != StackPickerMode::none &&
			!this->stack_picker_ids_.empty())
		{
			const float picker_dy = this->clamped_modal_dy(picker_frame_rect);
			const labrador::RectangleF p_frame = offset_rect_y(picker_frame_rect, picker_dy);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, p_frame, pal.accent, pal.panel, 2.0f);
			const rules::CardDef* tdef = this->catalog_.find(this->stack_picker_card_id_);
			const std::string title = "PICK " + (tdef != nullptr ? tdef->name : this->stack_picker_card_id_);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(p_frame.x + 8.0f, p_frame.y + 8.0f,
					p_frame.width - 16.0f, 22.0f),
				truncate_text(resources, mono_font, title, p_frame.width - 20.0f, cam_scale),
				pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(p_frame.x, p_frame.y + 30.0f,
					p_frame.width, 14.0f),
				"Mixed states in token stack", pal.text_muted);

			const int pages = total_pages(this->stack_picker_ids_.size(), picker_items_per_page);
			const int page = std::clamp(this->stack_picker_page_, 0, pages - 1);
			const std::size_t start = static_cast<std::size_t>(page * picker_items_per_page);
			for (int row = 0; row < picker_items_per_page; ++row)
			{
				const std::size_t idx = start + static_cast<std::size_t>(row);
				if (idx >= this->stack_picker_ids_.size())
				{
					break;
				}
				const int pid = this->stack_picker_ids_[idx];
				const rules::Permanent* p = rules::find_permanent(this->match_, pid);
				if (p == nullptr) continue;
				const labrador::RectangleF r = offset_rect_y(picker_row_rect(row), picker_dy);
				draw_panel(list, r, pal.border, pal.panel_alt, 1.0f);

				std::string label = "#" + std::to_string(pid);
				if (tdef != nullptr)
				{
					label += "  " + std::to_string(rules::effective_power(this->match_, *p, this->catalog_)) + "/" +
						std::to_string(rules::effective_toughness(this->match_, *p, this->catalog_));
				}
				std::string flags;
				if (p->plus_one_counters > 0) flags += "+" + std::to_string(p->plus_one_counters) + "ctr ";
				if (p->damage > 0) flags += "-" + std::to_string(p->damage) + "dmg ";
				if (p->tapped) flags += "TAP ";
				if (p->summoning_sick && !rules::effective_keywords(this->match_, *p, this->catalog_).has(rules::Keyword::haste))
				{
					flags += "SICK ";
				}
				if (contains_id(this->match_.combat.attackers, pid)) flags += "ATK ";
				for (const auto& b : this->match_.combat.blocks)
				{
					if (b.blocker_id == pid) { flags += "BLK "; break; }
				}
				if (flags.empty()) flags = "Ready";

				draw_ui_text(list, small_font, label,
					labrador::Vector2F(r.x + 8.0f, r.y + 6.0f), pal.text);
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, flags, 160.0f, cam_scale),
					labrador::Vector2F(r.x + 8.0f, r.y + 20.0f), pal.text_muted);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(r.x + r.width - 52.0f, r.y, 46.0f, r.height),
					"PICK", pal.accent);
			}

			if (pages > 1)
			{
				draw_button(list, resources, mono_font, offset_rect_y(picker_prev_btn, picker_dy), "<", pal, page > 0);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(84.0f, 378.0f + picker_dy, 60.0f, 36.0f),
					std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
				draw_button(list, resources, mono_font, offset_rect_y(picker_next_btn, picker_dy), ">", pal, page + 1 < pages);
			}
			draw_button(list, resources, small_font, offset_rect_y(picker_close_btn, picker_dy), "CANCEL", pal, true, false, true);
		}

		if (this->show_support_modal_)
		{
			const float sup_dy = this->clamped_modal_dy(sup_frame_rect);
			const labrador::RectangleF sp_frame = offset_rect_y(sup_frame_rect, sup_dy);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, sp_frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(sp_frame.x, sp_frame.y + 8.0f, sp_frame.width, 22.0f),
				"SUPPORTS & EQUIPMENT", pal.accent);

			const auto p0_sups = this->support_perm_ids_for(human_player);
			const auto p1_sups = this->support_perm_ids_for(ai_player);
			draw_button(list, resources, small_font, offset_rect_y(sup_tab_you_btn, sup_dy),
				"YOUR (" + std::to_string(p0_sups.size()) + ")",
				pal, true, this->support_owner_ == human_player);
			draw_button(list, resources, small_font, offset_rect_y(sup_tab_opp_btn, sup_dy),
				"OPP (" + std::to_string(p1_sups.size()) + ")",
				pal, true, this->support_owner_ == ai_player);

			const auto& ids = (this->support_owner_ == human_player) ? p0_sups : p1_sups;
			const int pages = total_pages(ids.size(), sup_items_per_page);
			const int page = std::clamp(this->support_page_, 0, pages - 1);

			if (ids.empty())
			{
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(28.0f, 180.0f + sup_dy, 232.0f, 120.0f),
					"No artifacts or enchantments", pal.text_muted);
			}
			else
			{
				const std::size_t start = static_cast<std::size_t>(page * sup_items_per_page);
				for (int row = 0; row < sup_items_per_page; ++row)
				{
					const std::size_t idx = start + static_cast<std::size_t>(row);
					if (idx >= ids.size())
					{
						break;
					}
					const int pid = ids[idx];
					const rules::Permanent* perm = rules::find_permanent(this->match_, pid);
					const rules::CardDef* def = perm != nullptr ? this->catalog_.find(perm->card_id) : nullptr;
					if (perm == nullptr || def == nullptr)
					{
						continue;
					}
					const labrador::RectangleF r = offset_rect_y(gy_row_rect(row), sup_dy);
					const labrador::Colour accent = card_accent_colour(*def, pal);
					const bool is_eq = (def->type == rules::CardType::artifact && def->is_equipment);
					bool can_equip_any = false;
					if (is_eq && this->support_owner_ == human_player)
					{
						for (const rules::Permanent& cand : this->match_.battlefield)
						{
							if (rules::can_activate_equip(
								this->match_, this->catalog_, human_player, pid, cand.instance_id))
							{
								can_equip_any = true;
								break;
							}
						}
					}

					const std::optional<std::size_t> ab_idx =
						(this->support_owner_ == human_player)
							? this->first_activatable_ability(pid)
							: std::nullopt;
					const bool can_act = ab_idx.has_value();
					draw_panel(list, r, (can_act || can_equip_any) ? pal.accent : pal.border, pal.panel_alt, 1.0f);
					list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f), accent);

					const char* tag = is_eq
						? "EQP"
						: (def->type == rules::CardType::enchantment
							? (rules::is_saga(*def) ? "SAGA" : (def->is_aura ? "AURA" : "ENCH"))
							: "ART");
					draw_ui_text(list, small_font,
						truncate_text(resources, small_font, std::string("[") + tag + "] " + def->name, 168.0f, cam_scale),
						labrador::Vector2F(r.x + 11.0f, r.y + 5.0f), pal.text);

					std::string status = "Unattached";
					if (rules::is_saga(*def))
					{
						const int max_ch = static_cast<int>(def->saga_chapters.size());
						const int cur_ch = std::clamp(perm->saga_lore_counters, 0, max_ch);
						status = "Chapter " + format_roman_numeral(std::max(1, cur_ch)) +
							"/" + format_roman_numeral(max_ch);
					}
					else if (perm->attached_to != 0)
					{
						const rules::Permanent* host = rules::find_permanent(this->match_, perm->attached_to);
						const rules::CardDef* hdef = host != nullptr ? this->catalog_.find(host->card_id) : nullptr;
						status = "On: " + (hdef != nullptr ? hdef->name : ("#" + std::to_string(perm->attached_to)));
					}
					else if (!is_eq && !def->is_aura)
					{
						status = perm->tapped ? "Tapped" : "Active";
					}
					if (can_act && !def->activated_abilities[*ab_idx].label.empty())
					{
						status = def->activated_abilities[*ab_idx].label;
					}
					else if (is_eq)
					{
						status += " | Eq:" + rules::format_mana_cost(def->equip_cost);
					}
					const std::string bonus = support_bonus_summary(*def);
					if (!can_act && !bonus.empty() && status.size() < 26)
					{
						status += " " + bonus;
					}
					draw_ui_text(list, small_font,
						truncate_text(resources, small_font, status, 168.0f, cam_scale),
						labrador::Vector2F(r.x + 11.0f, r.y + 19.0f), pal.text_muted);

					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(r.x + r.width - 50.0f, r.y, 46.0f, r.height),
						rules::is_saga(*def)
							? (format_roman_numeral(std::max(1, perm->saga_lore_counters)) + "/" +
								format_roman_numeral(static_cast<int>(def->saga_chapters.size())))
							: (can_act ? "ACT" : (can_equip_any ? "EQUIP" : "INFO")),
						(rules::is_saga(*def) || can_act || can_equip_any) ? pal.accent : pal.text_muted);
				}
			}

			draw_button(list, resources, mono_font, offset_rect_y(sup_prev_btn, sup_dy), "<", pal, page > 0);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(84.0f, 378.0f + sup_dy, 60.0f, 36.0f),
				std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
			draw_button(list, resources, mono_font, offset_rect_y(sup_next_btn, sup_dy), ">", pal, page + 1 < pages);
			draw_button(list, resources, small_font, offset_rect_y(sup_close_btn, sup_dy), "CLOSE", pal, true, false, true);
		}

		if (this->show_graveyard_modal_)
		{
			const float gy_dy = this->clamped_modal_dy(gy_frame_rect);
			const labrador::RectangleF g_frame = offset_rect_y(gy_frame_rect, gy_dy);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, g_frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(g_frame.x, g_frame.y + 8.0f, g_frame.width, 22.0f),
				"GRAVEYARD", pal.accent);

			draw_button(list, resources, small_font, offset_rect_y(gy_tab_you_btn, gy_dy),
				"YOUR GY (" + std::to_string(p0.graveyard.size()) + ")",
				pal, true, this->graveyard_owner_ == human_player);
			draw_button(list, resources, small_font, offset_rect_y(gy_tab_opp_btn, gy_dy),
				"OPP GY (" + std::to_string(p1.graveyard.size()) + ")",
				pal, true, this->graveyard_owner_ == ai_player);

			const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
			const int pages = total_pages(gy.size(), gy_items_per_page);
			const int page = std::clamp(this->graveyard_page_, 0, pages - 1);

			if (gy.empty())
			{
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(28.0f, 180.0f + gy_dy, 232.0f, 120.0f),
					"Graveyard is empty", pal.text_muted);
			}
			else
			{
				const std::size_t start = static_cast<std::size_t>(page * gy_items_per_page);
				for (int row = 0; row < gy_items_per_page; ++row)
				{
					const std::size_t offset = start + static_cast<std::size_t>(row);
					if (offset >= gy.size())
					{
						break;
					}
					const std::size_t card_idx = gy.size() - 1 - offset;
					const std::string& cid = gy[card_idx];
					const rules::CardDef* def = this->catalog_.find(cid);
					const bool can_fb = (this->graveyard_owner_ == human_player) &&
						rules::can_cast_flashback(this->match_, this->catalog_, human_player, card_idx);
					const labrador::RectangleF r = offset_rect_y(gy_row_rect(row), gy_dy);
					const labrador::Colour accent = def != nullptr ? card_accent_colour(*def, pal) : pal.border;
					draw_panel(list, r, can_fb ? pal.accent : pal.border, pal.panel_alt, can_fb ? 1.5f : 1.0f);
					list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f), accent);

					const std::string name = def != nullptr ? def->name : cid;
					draw_ui_text(list, small_font,
						truncate_text(resources, small_font, name, 152.0f, cam_scale),
						labrador::Vector2F(r.x + 12.0f, r.y + 6.0f), pal.text);

					if (def != nullptr)
					{
						std::string meta(rules::to_string(def->type));
						if (def->type == rules::CardType::creature)
						{
							meta = std::to_string(def->power) + "/" + std::to_string(def->toughness) + " crtr";
						}
						meta += " | " + std::string(rarity_letter(def->rarity));
						draw_ui_text(list, small_font, meta,
							labrador::Vector2F(r.x + 12.0f, r.y + 19.0f), pal.text_muted);
						const std::string right_lbl = can_fb && def->flashback_cost.has_value()
							? ("FB " + rules::format_mana_cost(*def->flashback_cost))
							: "INSPECT";
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(r.x + r.width - 58.0f, r.y, 52.0f, r.height),
							right_lbl, can_fb ? pal.success : pal.accent);
					}
				}
			}

			draw_button(list, resources, mono_font, offset_rect_y(gy_prev_btn, gy_dy), "<", pal, page > 0);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(84.0f, 378.0f + gy_dy, 60.0f, 36.0f),
				std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
			draw_button(list, resources, mono_font, offset_rect_y(gy_next_btn, gy_dy), ">", pal, page + 1 < pages);
			draw_button(list, resources, small_font, offset_rect_y(gy_close_btn, gy_dy), "CLOSE", pal, true, false, true);
		}

		if (pc.active && pc.awaiting_mode)
		{
			const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, human_player);
			if (def != nullptr && !def->modal_options.empty())
			{
				const float modal_dy = this->clamped_modal_dy(modal_frame_rect);
				const labrador::RectangleF m_frame = offset_rect_y(modal_frame_rect, modal_dy);
				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.76f));
				draw_panel(list, m_frame, pal.accent, pal.panel, 2.0f);
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(m_frame.x, m_frame.y + 10.0f, m_frame.width, 20.0f),
					"CHOOSE ONE", pal.accent);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(m_frame.x + 8.0f, m_frame.y + 30.0f, m_frame.width - 16.0f, 16.0f),
					truncate_text(resources, small_font, def->name, 224.0f, cam_scale), pal.text_muted);

				const int count = static_cast<int>(def->modal_options.size());
				for (int i = 0; i < count; ++i)
				{
					const auto& opt = def->modal_options[static_cast<std::size_t>(i)];
					const auto effs = rules::resolved_effects(opt.effect, opt.effects);
					bool needs_tgt = false;
					for (const auto& e : effs)
					{
						if (rules::effect_requires_target(e)) needs_tgt = true;
					}
					const bool has_legal = !needs_tgt ||
						!rules::legal_targets_for_mode(
							this->match_, this->catalog_, human_player, *def, i).empty();
					const labrador::RectangleF btn = offset_rect_y(modal_option_rect(i, count), modal_dy);
					draw_button(list, resources, small_font, btn,
						truncate_text(resources, small_font, opt.label, btn.width - 14.0f, cam_scale),
						pal, has_legal, false, has_legal);
				}
				draw_button(list, resources, small_font, offset_rect_y(modal_cancel_btn, modal_dy), "CANCEL", pal);
			}
		}

		if (pc.active && pc.awaiting_x)
		{
			const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, human_player);
			if (def != nullptr)
			{
				const float x_dy = this->clamped_modal_dy(x_frame_rect);
				const labrador::RectangleF xf = offset_rect_y(x_frame_rect, x_dy);
				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.72f));
				draw_panel(list, xf, pal.accent, pal.panel, 2.0f);
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(xf.x, xf.y + 10.0f, xf.width, 20.0f),
					"CHOOSE X", pal.accent);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(xf.x + 8.0f, xf.y + 32.0f, xf.width - 16.0f, 16.0f),
					truncate_text(resources, small_font, def->name, 220.0f, cam_scale), pal.text_muted);

				draw_button(list, resources, mono_font, offset_rect_y(x_minus_btn, x_dy), "-", pal,
					pc.chosen_x > 0);
				draw_panel(list, labrador::RectangleF(90.0f, 224.0f + x_dy, 46.0f, 38.0f),
					pal.accent, pal.bg, 1.5f);
				draw_centered_text(list, resources, title_font,
					labrador::RectangleF(90.0f, 224.0f + x_dy, 46.0f, 38.0f),
					std::to_string(pc.chosen_x), pal.accent);
				draw_button(list, resources, mono_font, offset_rect_y(x_plus_btn, x_dy), "+", pal,
					pc.chosen_x < pc.max_x);
				draw_button(list, resources, small_font, offset_rect_y(x_max_btn, x_dy), "MAX", pal,
					pc.chosen_x < pc.max_x);

				const std::size_t preview_lands =
					this->target_flow_.auto_tap_preview(
						this->match_, this->catalog_, human_player, this->selected_hand_index_).size();
				rules::ManaCost base =
					(pc.from_graveyard && def->flashback_cost.has_value())
						? *def->flashback_cost
						: def->cost;
				base.generic += pc.chosen_x;
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(xf.x + 8.0f, 272.0f + x_dy, xf.width - 16.0f, 18.0f),
					"Cost: " + rules::format_mana_cost(base) +
						" | Auto-tap: " + std::to_string(preview_lands) + " land(s)",
					pal.text_muted);

				draw_button(list, resources, small_font, offset_rect_y(x_cast_btn, x_dy),
					"CAST X=" + std::to_string(pc.chosen_x),
					pal, true, false, true);
				draw_button(list, resources, small_font, offset_rect_y(x_cancel_btn, x_dy), "CANCEL", pal);
			}
		}

		if (this->show_log_modal_)
		{
			const float log_dy = this->clamped_modal_dy(log_frame_rect);
			const labrador::RectangleF l_frame = offset_rect_y(log_frame_rect, log_dy);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, l_frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(l_frame.x, l_frame.y + 8.0f, l_frame.width, 22.0f),
				"ACTION LOG", pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(l_frame.x, l_frame.y + 30.0f, l_frame.width, 14.0f),
				"Newest first (" + std::to_string(this->match_.action_log.size()) + " entries)",
				pal.text_muted);

			const auto& entries = this->match_.action_log;
			const int pages = total_pages(entries.size(), log_items_per_page);
			const int page = std::clamp(this->log_page_, 0, pages - 1);

			if (entries.empty())
			{
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(24.0f, 180.0f + log_dy, 240.0f, 120.0f),
					"No actions logged yet", pal.text_muted);
			}
			else
			{
				const std::size_t start = static_cast<std::size_t>(page * log_items_per_page);
				for (int row = 0; row < log_items_per_page; ++row)
				{
					const std::size_t offset = start + static_cast<std::size_t>(row);
					if (offset >= entries.size())
					{
						break;
					}
					const std::string& raw = entries[entries.size() - 1 - offset];
					const labrador::RectangleF r = offset_rect_y(log_row_rect(row), log_dy);
					const bool is_trig = raw.find("Trigger") != std::string::npos ||
						raw.find("trigger") != std::string::npos;
					draw_panel(list, r, is_trig ? pal.accent : pal.border, pal.panel_alt, 1.0f);
					const std::string wrapped = wrap_ui_text(resources, small_font, raw, r.width - 10.0f, cam_scale);
					draw_clipped_text(
						list, small_font, wrapped,
						labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, r.width - 4.0f, r.height - 4.0f),
						labrador::Vector2F(std::floor(r.x + 5.0f), std::floor(r.y + 4.0f)),
						is_trig ? pal.accent : pal.text);
				}
			}

			draw_button(list, resources, mono_font, offset_rect_y(log_prev_btn, log_dy), "<", pal, page > 0);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(82.0f, 402.0f + log_dy, 62.0f, 36.0f),
				std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
			draw_button(list, resources, mono_font, offset_rect_y(log_next_btn, log_dy), ">", pal, page + 1 < pages);
			draw_button(list, resources, small_font, offset_rect_y(log_close_btn, log_dy), "CLOSE", pal, true, false, true);
		}

		if (this->show_rules_help_)
		{
			const float help_dy = this->clamped_modal_dy(help_frame_rect);
			const labrador::RectangleF h_frame = offset_rect_y(help_frame_rect, help_dy);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, h_frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(h_frame.x, h_frame.y + 8.0f, h_frame.width, 26.0f),
				"RULES & KEYWORDS", pal.accent);

			struct HelpRow
			{
				const char* tag;
				const char* text;
			};
			constexpr std::array<HelpRow, 13> rows = {{
				{ "FLY",  "Flying: Blocked by Flying/Reach." },
				{ "2ST",  "Double Strike: 1st + regular dmg." },
				{ "FST",  "First Strike: Dmg before regular." },
				{ "VIG",  "Vigilance: Doesn't tap to attack." },
				{ "DTH",  "Deathtouch: Any dmg is lethal." },
				{ "TRM",  "Trample: Excess dmg hits player." },
				{ "LFK",  "Lifelink: Dmg dealt heals you." },
				{ "MEN",  "Menace: Needs 2+ blockers." },
				{ "PRW",  "Prowess: +1/+1 on noncreature." },
				{ "WARD", "Ward N: Foes pay +N to target." },
				{ "IND",  "Indestructible: Survives lethal." },
				{ "DEF",  "Defender / !ATK / !BLK limits." },
				{ "ACT",  "ACT/SCRY/FIGHT/SAC/FETCH." },
			}};

			float y = 60.0f + help_dy;
			for (std::size_t i = 0; i < rows.size(); ++i)
			{
				const labrador::RectangleF row_box(20.0f, y, 248.0f, 26.0f);
				draw_panel(list, row_box, pal.border, pal.panel_alt, 1.0f);
				const labrador::RectangleF badge(row_box.x + 4.0f, row_box.y + 5.0f, 34.0f, 16.0f);
				const bool is_accent = (i == 0 || i >= 9);
				list.draw_rect(badge, is_accent ? pal.accent : pal.mana_colors[(i - 1) % rules::mana_color_count]);
				draw_centered_text(list, resources, small_font, badge, rows[i].tag,
					contrasting_ink(is_accent ? pal.accent : pal.mana_colors[(i - 1) % rules::mana_color_count]));
				draw_clipped_text(
					list, small_font,
					truncate_text(resources, small_font, rows[i].text, 198.0f, cam_scale),
					labrador::RectangleF(row_box.x + 42.0f, row_box.y + 2.0f, 202.0f, row_box.height - 4.0f),
					labrador::Vector2F(std::floor(row_box.x + 44.0f), std::floor(row_box.y + 7.0f)),
					pal.text);
				y += 29.0f;
			}

			draw_button(list, resources, mono_font, offset_rect_y(help_close_btn, help_dy), "CLOSE", pal, true, false, true);
		}

		if (this->show_menu_overlay_)
		{
			const float menu_dy = this->clamped_modal_dy(menu_frame_rect);
			const float confirm_dy = this->clamped_modal_dy(menu_confirm_frame_rect);
			const labrador::RectangleF mn_frame = offset_rect_y(menu_frame_rect, menu_dy);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.72f));
			if (this->menu_confirm_action_ != MenuConfirmAction::puzzle_reset)
			{
				draw_panel(list, mn_frame, pal.accent, pal.panel, 2.0f);
				draw_centered_text(list, resources, title_font,
					labrador::RectangleF(mn_frame.x, mn_frame.y + 12.0f, mn_frame.width, 28.0f),
					"DUEL MENU", pal.accent);
				draw_button(list, resources, mono_font, offset_rect_y(menu_resume_btn, menu_dy), "RESUME", pal, true, false, true);
				draw_button(list, resources, small_font, offset_rect_y(menu_settings_btn, menu_dy), "AUDIO / SETTINGS", pal);
				draw_button(list, resources, mono_font, offset_rect_y(menu_restart_btn, menu_dy),
					this->puzzle_mode_ ? "RESET" : "RESTART", pal, !this->is_bracket_or_limited_mode());
				draw_button(list, resources, mono_font, offset_rect_y(menu_concede_btn, menu_dy), "CONCEDE", pal);
			}

			if (this->menu_confirm_action_ != MenuConfirmAction::none)
			{
				const bool is_puzzle_reset = (this->menu_confirm_action_ == MenuConfirmAction::puzzle_reset);
				const bool is_restart = (this->menu_confirm_action_ == MenuConfirmAction::restart);
				const bool is_limited = (this->resume_kind_ == DuelResumeKind::limited);
				const bool is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
				std::string confirm_msg;
				if (is_puzzle_reset)
				{
					confirm_msg = "Reset this puzzle to its starting board?";
				}
				else if (is_restart)
				{
					confirm_msg = "Restart this duel from opening hands?";
				}
				else
				{
					if (is_limited)
					{
						confirm_msg = "Counts as a loss in your active Limited run!";
					}
					else if (is_cup)
					{
						confirm_msg = "Eliminates you from your active Cup bracket!";
					}
					else if (this->tutorial_mode_ || this->puzzle_mode_)
					{
						confirm_msg = "End this duel as a loss?";
					}
					else
					{
						confirm_msg = "Forfeit this duel and record a loss?";
					}
				}

				const labrador::RectangleF cf_frame = offset_rect_y(menu_confirm_frame_rect, confirm_dy);
				const labrador::RectangleF cf_yes = offset_rect_y(menu_confirm_yes_btn, confirm_dy);
				const labrador::RectangleF cf_cancel = offset_rect_y(menu_confirm_cancel_btn, confirm_dy);
				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.55f));
				draw_panel(list, cf_frame, pal.danger, pal.panel, 2.0f);
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(
						cf_frame.x + 8.0f,
						cf_frame.y + 10.0f,
						cf_frame.width - 16.0f, 22.0f),
					is_puzzle_reset ? "RESET PUZZLE?" : (is_restart ? "RESTART DUEL?" : "CONCEDE DUEL?"),
					pal.danger);
				const std::string wrapped_msg = wrap_ui_text(
					resources, small_font, confirm_msg, cf_frame.width - 24.0f, cam_scale);
				draw_clipped_text(
					list, small_font, wrapped_msg,
					labrador::RectangleF(
						cf_frame.x + 10.0f,
						cf_frame.y + 38.0f,
						cf_frame.width - 20.0f, 48.0f),
					labrador::Vector2F(
						std::floor(cf_frame.x + 12.0f),
						std::floor(cf_frame.y + 40.0f)),
					pal.text);
				draw_button(list, resources, mono_font, cf_yes,
					is_puzzle_reset ? "RESET" : (is_restart ? "RESTART" : "CONCEDE"), pal);
				draw_outline_rect(list, cf_yes, pal.danger, 1.0f);
				draw_button(list, resources, mono_font, cf_cancel,
					"CANCEL", pal, true, false, true);
			}
		}

		if (rules::match_over(this->match_))
		{
			const float res_dy = this->clamped_modal_dy(res_frame_rect);
			const labrador::RectangleF r_frame = offset_rect_y(res_frame_rect, res_dy);
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.78f));
			draw_panel(list, r_frame, pal.accent, pal.panel, 2.5f);
			const bool won = this->match_.winner.has_value() && *this->match_.winner == human_player;
			const std::string heading = this->match_.is_draw
				? "DRAW"
				: (won ? "VICTORY!" : "DEFEAT");
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(r_frame.x, r_frame.y + 12.0f, r_frame.width, 32.0f),
				heading, won ? pal.success : (this->match_.is_draw ? pal.accent : pal.danger));
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(r_frame.x, r_frame.y + 44.0f, r_frame.width, 16.0f),
				(this->rematch_mode_ ? "REMATCH * vs " : "vs ") + this->npc_.name, pal.text_muted);

			if (!this->result_wrapped_quote_.empty())
			{
				const labrador::RectangleF quote_box(28.0f, 186.0f + res_dy, 232.0f, 48.0f);
				draw_panel(list, quote_box, pal.border, pal.panel_alt, 1.0f);
				draw_clipped_text(
					list, small_font, this->result_wrapped_quote_,
					labrador::RectangleF(quote_box.x + 2.0f, quote_box.y + 2.0f, quote_box.width - 4.0f, quote_box.height - 4.0f),
					labrador::Vector2F(std::floor(quote_box.x + 6.0f), std::floor(quote_box.y + 6.0f)),
					pal.text);
			}

			auto draw_progression_lines = [&](float start_y, float step_y)
			{
				float row_y = start_y + res_dy;
				if (!this->last_progression_.achievements.newly_unlocked_ids.empty())
				{
					const auto& ids = this->last_progression_.achievements.newly_unlocked_ids;
					const world::AchievementDef* adef = world::find_achievement(ids.front());
					std::string ach_line = "Ach: " + (adef != nullptr ? adef->name : ids.front());
					if (ids.size() > 1u)
					{
						ach_line += " (+" + std::to_string(ids.size() - 1u) + ")";
					}
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(20.0f, row_y, 248.0f, 16.0f),
						truncate_text(resources, small_font, ach_line, 236.0f, cam_scale),
						pal.success);
					row_y += step_y;
				}
				if (this->last_progression_.bounties.completed_count > 0)
				{
					const int bc = this->last_progression_.bounties.completed_count;
					const int br = this->last_progression_.bounties.total_reward_currency;
					const std::string bounty_line = (bc > 1)
						? ("Bounties (" + std::to_string(bc) + "): +" + std::to_string(br) + " - claim at Board")
						: ("Bounty: +" + std::to_string(br) + " - claim at Board");
					draw_centered_text(list, resources, small_font,
						labrador::RectangleF(20.0f, row_y, 248.0f, 16.0f),
						truncate_text(resources, small_font, bounty_line, 236.0f, cam_scale),
						pal.accent);
				}
			};

			if (won)
			{
				if (this->puzzle_mode_)
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, 246.0f + res_dy, 248.0f, 24.0f),
						this->last_reward_.currency_earned > 0
							? ("+" + std::to_string(this->last_reward_.currency_earned) + " " +
								this->session_->pack.currency_name)
							: std::string("Already solved!"),
						pal.success);
					draw_progression_lines(278.0f, 18.0f);
				}
				else if (this->tutorial_mode_)
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, 250.0f + res_dy, 248.0f, 24.0f),
						"Practice Complete!", pal.success);
				}
				else
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, 240.0f + res_dy, 248.0f, 18.0f),
						"+" + std::to_string(this->last_reward_.currency_earned) + " " +
						this->session_->pack.currency_name, pal.accent);
					float row_y = 260.0f;
					if (this->last_reward_.new_badge_name.has_value())
					{
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, row_y + res_dy, 248.0f, 16.0f),
							truncate_text(resources, small_font,
								"Badge: " + *this->last_reward_.new_badge_name, 236.0f, cam_scale),
							pal.success);
						row_y += 17.0f;
					}
					if (!this->result_bonus_pack_name_.empty())
					{
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, row_y + res_dy, 248.0f, 16.0f),
							truncate_text(resources, small_font,
								"Bonus Pack: " + this->result_bonus_pack_name_, 236.0f, cam_scale),
							pal.accent);
						row_y += 17.0f;
					}
					draw_progression_lines(row_y, 17.0f);
				}
			}
			else
			{
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(20.0f, 248.0f + res_dy, 248.0f, 22.0f),
					this->puzzle_mode_
						? "Turn limit reached. Retry!"
						: (this->match_.is_draw ? "Even match! Rematch?" : "Adjust your deck and try again!"),
					pal.text_muted);
				if (!this->tutorial_mode_)
				{
					draw_progression_lines(278.0f, 18.0f);
				}
			}

			const bool is_cup = (this->resume_kind_ == DuelResumeKind::tournament);
			const bool is_limited = (this->resume_kind_ == DuelResumeKind::limited);
			if (!this->is_bracket_or_limited_mode())
			{
				draw_button(list, resources, mono_font, offset_rect_y(res_rematch_btn, res_dy),
					this->puzzle_mode_ ? "RETRY" : "REMATCH", pal, true, false, true);
			}
			const char* exit_lbl = this->puzzle_mode_
				? "PUZZLES"
				: (this->tutorial_mode_
					? "TITLE"
					: (is_cup
						? "CUP BRACKET"
						: (is_limited ? "LIMITED RUN" : "CLUB HALL")));
			draw_button(list, resources, mono_font, this->result_exit_btn_rect(), exit_lbl, pal);
		}

		this->vfx_.draw(list, resources, small_font, mono_font, pal, this->session_->save.reduce_motion);

		// Live drag previews (drop-zone dividers, mini-card ghost, target hover ring, attack/block arrows).
		if (this->drag_kind_ == DragKind::hand_card)
		{
			const bool over_hand = in_duel_hand_band(layout, this->drag_pos_.y);
			const rules::CardDef* def = this->catalog_.find(this->drag_card_id_);
			const bool is_land_card = (def != nullptr && def->type == rules::CardType::land);
			const bool armed = !over_hand && (!is_drag_targeting || this->drag_hover_target_.has_value());
			const std::string drop_label = over_hand
				? (is_drag_targeting
					? "DRAG TO TARGET"
					: (is_land_card ? "DRAG ABOVE TO PLAY" : "DRAG ABOVE TO CAST"))
				: (is_drag_targeting
					? (this->drag_hover_target_.has_value() ? "RELEASE ON TARGET" : "AIM AT LEGAL TARGET")
					: (is_land_card ? "RELEASE TO PLAY" : "RELEASE TO CAST"));
			draw_drag_drop_divider(
				list, resources, small_font,
				layout.hand_area.y,
				drop_label,
				armed ? pal.accent : pal.border,
				pal.accent.premultiplied(0.08f),
				layout.player_creature_y - 2.0f,
				!over_hand,
				cam_scale);
			if (is_drag_targeting && this->drag_hover_target_.has_value())
			{
				const rules::Target& ht = *this->drag_hover_target_;
				labrador::RectangleF ring_rect{};
				bool has_ring = false;
				if (ht.kind == rules::TargetKind::player)
				{
					ring_rect = (ht.id == ai_player) ? layout.opp_life_rect : layout.player_life_rect;
					has_ring = true;
				}
				else if (ht.kind == rules::TargetKind::permanent)
				{
					const rules::Permanent* tp = rules::find_permanent(this->match_, ht.id);
					if (tp != nullptr)
					{
						const float row_y = (tp->controller == human_player)
							? layout.player_creature_y
							: layout.opp_creature_y;
						for (const BoardSlotItem& slot : this->compute_board_slots(tp->controller, row_y))
						{
							if (contains_id(slot.instance_ids, ht.id))
							{
								ring_rect = slot.rect;
								has_ring = true;
								break;
							}
						}
					}
				}
				if (has_ring)
				{
					draw_panel(list,
						labrador::RectangleF(ring_rect.x - 2.0f, ring_rect.y - 2.0f,
							ring_rect.width + 4.0f, ring_rect.height + 4.0f),
						pal.accent, labrador::Colour::black.premultiplied(0.0f), 2.5f);
					draw_pixel_arrow(list, this->drag_pos_,
						labrador::Vector2F(ring_rect.x + ring_rect.width * 0.5f,
							ring_rect.y + ring_rect.height * 0.5f),
						pal.accent, 2.5f);
				}
			}

			const float gw = 44.0f;
			const float gh = 62.0f;
			const labrador::RectangleF ghost_rect(
				std::floor(this->drag_pos_.x - gw * 0.5f),
				std::floor(this->drag_pos_.y - gh * 0.5f),
				gw, gh);
			const bool ready_to_release = !over_hand &&
				(!is_drag_targeting || this->drag_hover_target_.has_value());
			const labrador::Colour ghost_border = ready_to_release ? pal.accent : pal.border;
			list.draw_rect(
				labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 4.0f, gw, gh),
				labrador::Colour::black.premultiplied(0.38f));
			draw_panel(list, ghost_rect, ghost_border, pal.panel.premultiplied(0.94f), 2.0f);
			if (def != nullptr)
			{
				const labrador::Colour card_col = card_accent_colour(*def, pal);
				list.draw_rect(
					labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 2.0f, gw - 4.0f, 18.0f),
					card_col.premultiplied(0.85f));
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(ghost_rect.x + 2.0f, ghost_rect.y + 22.0f, gw - 4.0f, 16.0f),
					truncate_text(resources, small_font, def->name, gw - 6.0f, cam_scale),
					pal.text);
				const std::string tag = over_hand
					? "CANCEL"
					: (is_drag_targeting
						? (this->drag_hover_target_.has_value() ? "CAST" : "TARGET")
						: (def->type == rules::CardType::land ? "PLAY" : "CAST"));
				const labrador::RectangleF pill(
					std::floor(ghost_rect.x + (gw - 40.0f) * 0.5f),
					ghost_rect.y - 13.0f,
					40.0f, 11.0f);
				const labrador::Colour pill_bg = over_hand
					? pal.panel_alt
					: (ready_to_release ? pal.accent : pal.border);
				list.draw_rect(pill, pill_bg);
				draw_centered_text(list, resources, small_font, pill, tag, contrasting_ink(pill_bg));
			}
		}
		else if (this->drag_kind_ == DragKind::attacker)
		{
			const bool armed = (this->drag_pos_.y < layout.drag_attack_threshold_y);
			const labrador::Colour arrow_col = armed ? pal.danger : pal.text_muted;
			draw_drag_drop_divider(
				list, resources, small_font,
				layout.drag_attack_threshold_y,
				armed ? "RELEASE TO ATTACK" : "DRAG ABOVE TO ATTACK",
				arrow_col,
				pal.danger.premultiplied(0.09f),
				layout.opp_creature_y - 2.0f,
				armed,
				cam_scale);
			draw_pixel_arrow(list, this->drag_origin_, this->drag_pos_, arrow_col, 2.5f);
			const labrador::RectangleF pill(
				std::floor(this->drag_pos_.x - 20.0f),
				std::floor(this->drag_pos_.y - 18.0f),
				40.0f, 12.0f);
			list.draw_rect(pill, arrow_col);
			draw_centered_text(list, resources, small_font, pill,
				armed ? "ATK" : "HOLD", contrasting_ink(arrow_col));
		}
		else if (this->drag_kind_ == DragKind::blocker)
		{
			const bool valid_hover = (this->drag_hover_attacker_id_ >= 0);
			labrador::Vector2F end_pt = this->drag_pos_;
			if (valid_hover)
			{
				for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, layout.opp_creature_y))
				{
					if (contains_id(slot.instance_ids, this->drag_hover_attacker_id_))
					{
						end_pt = labrador::Vector2F(
							slot.rect.x + slot.rect.width * 0.5f,
							slot.rect.y + slot.rect.height);
						draw_panel(list,
							labrador::RectangleF(slot.rect.x - 2.0f, slot.rect.y - 2.0f,
								slot.rect.width + 4.0f, slot.rect.height + 4.0f),
							pal.accent, labrador::Colour::black.premultiplied(0.0f), 2.5f);
						break;
					}
				}
			}
			draw_pixel_arrow(list, this->drag_origin_, end_pt,
				valid_hover ? pal.accent : pal.mana_colors[1], 2.5f);
		}

		if (this->human_needs_scry())
		{
			const float scry_dy = this->clamped_modal_dy(scry_frame_rect);
			const auto& scry = *this->match_.pending_scry;
			const std::string& cid = scry.cards.front();
			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.70f));
			const labrador::RectangleF panel = offset_rect_y(scry_frame_rect, scry_dy);
			draw_panel(list, panel, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(24.0f, 120.0f + scry_dy, 240.0f, 22.0f),
				"SCRY (" + std::to_string(scry.cards.size()) + " LEFT)", pal.accent);
			if (const rules::CardDef* def = this->catalog_.find(cid))
			{
				const labrador::RectangleF art_box(84.0f, 152.0f + scry_dy, 120.0f, 80.0f);
				draw_panel(list, art_box, card_accent_colour(*def, pal), pal.bg, 1.5f);
				assets->draw_card_art(list, resources, !def->art.empty() ? def->art : def->id,
					labrador::RectangleF(art_box.x + 2.0f, art_box.y + 2.0f, art_box.width - 4.0f, art_box.height - 4.0f));
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(26.0f, 240.0f + scry_dy, 236.0f, 22.0f), def->name, pal.text);
				const std::string wrapped = wrap_ui_text(resources, small_font, def->rules_text, 224.0f, cam_scale);
				draw_ui_text(list, small_font, wrapped,
					labrador::Vector2F(32.0f, 268.0f + scry_dy), pal.text_muted);
			}
			draw_button(list, resources, mono_font,
				offset_rect_y(scry_keep_btn, scry_dy), "KEEP TOP", pal, true, false, true);
			draw_button(list, resources, mono_font,
				offset_rect_y(scry_bot_btn, scry_dy), "BOTTOM", pal, true, false, false);
		}

		if (this->human_needs_forced_discard())
		{
			const int rem = this->match_.pending_discard->remaining;
			const labrador::RectangleF banner(24.0f, layout.hand_area.y + 38.0f, 240.0f, 26.0f);
			draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
			draw_centered_text(list, resources, mono_font, banner,
				"DISCARD " + std::to_string(rem) + " CARD(S) - TAP HAND", pal.danger);
		}

		if (human_sac)
		{
			const int rem = this->match_.pending_sacrifice->remaining;
			const labrador::RectangleF banner(18.0f, layout.hand_area.y + 38.0f, 252.0f, 26.0f);
			draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
			draw_centered_text(list, resources, mono_font, banner,
				"SACRIFICE " + std::to_string(rem) + " - TAP BOARD", pal.danger);
		}

		if (human_fetch)
		{
			const float fetch_dy = this->clamped_modal_dy(fetch_modal_frame);
			const labrador::RectangleF f_frame = offset_rect_y(fetch_modal_frame, fetch_dy);
			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.70f));
			draw_panel(list, f_frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(f_frame.x, f_frame.y + 10.0f,
					f_frame.width, 22.0f),
				"FETCH BASIC LAND", pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(f_frame.x, f_frame.y + 32.0f,
					f_frame.width, 16.0f),
				"Enters tapped onto battlefield", pal.text_muted);

			const auto& colors = this->match_.pending_land_fetch->available_colors;
			const int n = static_cast<int>(colors.size());
			constexpr float btn_w = 38.0f;
			constexpr float btn_h = 44.0f;
			constexpr float gap = 8.0f;
			const float total_w = static_cast<float>(n) * btn_w + static_cast<float>(n - 1) * gap;
			const float start_x = std::floor((logical_width - total_w) * 0.5f);
			const float btn_y = f_frame.y + 52.0f;
			for (int i = 0; i < n; ++i)
			{
				const rules::ManaColor mc = colors[static_cast<std::size_t>(i)];
				const labrador::Colour col = pal.mana_colors[rules::color_index(mc)];
				const labrador::RectangleF pip_rect(
					start_x + static_cast<float>(i) * (btn_w + gap),
					btn_y, btn_w, btn_h);
				draw_panel(list, pip_rect, pal.text, col, 1.5f);
				draw_centered_text(list, resources, title_font, pip_rect,
					std::string(1, rules::to_char(mc)), contrasting_ink(col));
			}
		}

		if (this->puzzle_mode_ && this->show_puzzle_hint_ && !this->puzzle_.hint.empty())
		{
			const labrador::RectangleF& ho = layout.puzzle_hint_overlay;
			draw_panel(list, ho, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(ho.x, ho.y + 6.0f, ho.width, 18.0f),
				"PUZZLE HINT", pal.accent);
			draw_clipped_text(
				list, small_font, this->puzzle_wrapped_hint_,
				labrador::RectangleF(ho.x + 8.0f, ho.y + 26.0f, ho.width - 16.0f, ho.height - 46.0f),
				labrador::Vector2F(std::floor(ho.x + 10.0f), std::floor(ho.y + 28.0f)),
				pal.text);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(ho.x, ho.y + ho.height - 18.0f, ho.width, 14.0f),
				"Tap hint to close", pal.text_muted);
		}

		if (this->inspected_card_id_.has_value())
		{
			if (const rules::CardDef* def = this->catalog_.find(*this->inspected_card_id_))
			{
				const rules::Permanent* perm = this->inspected_perm_id_ >= 0
					? rules::find_permanent(this->match_, this->inspected_perm_id_)
					: nullptr;
				draw_card_inspector_overlay(
					list, resources, title_font, mono_font, small_font,
					*def, perm, this->inspected_wrapped_rules_, this->inspected_wrapped_flavor_,
					pal, true, "Tap anywhere / Esc to close", assets,
					this->inspected_stack_summary_, &this->match_, &this->catalog_,
					this->inspected_attached_summary_, this->view_height_);
				if (perm != nullptr && perm->controller == human_player)
				{
					if (const std::optional<std::size_t> ab_idx = this->first_activatable_ability(perm->instance_id))
					{
						const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
						const labrador::RectangleF act_btn(24.0f, frame_y + 332.0f, 240.0f, 34.0f);
						const std::string& lbl = def->activated_abilities[*ab_idx].label;
						draw_button(list, resources, mono_font, act_btn,
							truncate_text(resources, mono_font,
								"ACTIVATE: " + (lbl.empty() ? std::string("USE") : lbl), 228.0f, cam_scale),
							pal, true, false, true);
					}
				}
			}
		}

		this->draw_nav_focus_ring(list);

		this->transition_.draw(
			list, logical_width, this->view_height_, this->session_->save.reduce_motion);
	}

	std::size_t DuelState::cursor_zone_count(CursorZone zone) const
	{
		const DuelLayoutRects layout = this->current_layout();
		const bool targeting_player = this->target_flow_.is_targeting(this->match_, human_player);
		const std::vector<rules::Target> legal = targeting_player
			? this->target_flow_.legal_targets(this->match_, this->catalog_, human_player)
			: std::vector<rules::Target>{};

		switch (zone)
		{
		case CursorZone::hand:
			return this->match_.players[human_player].hand.size();
		case CursorZone::player_board:
		{
			std::size_t n = this->compute_board_slots(human_player, layout.player_creature_y).size();
			if (targeting_player &&
				contains_target(legal, rules::Target{ rules::TargetKind::player, human_player }))
			{
				++n;
			}
			return n;
		}
		case CursorZone::opp_board:
		{
			std::size_t n = this->compute_board_slots(ai_player, layout.opp_creature_y).size();
			if (targeting_player &&
				contains_target(legal, rules::Target{ rules::TargetKind::player, ai_player }))
			{
				++n;
			}
			return n;
		}
		case CursorZone::controls:
			return 5u; // 0=PASS/RESOLVE, 1=CTRL, 2=SUP:N, 3=G:N, 4=MENU
		}
		return 0u;
	}

	void DuelState::clamp_cursor_index()
	{
		const std::size_t count = this->cursor_zone_count(this->cursor_zone_);
		if (count == 0u)
		{
			this->cursor_index_ = 0u;
		}
		else if (this->cursor_index_ >= count)
		{
			this->cursor_index_ = count - 1u;
		}
	}

	std::optional<labrador::RectangleF> DuelState::focused_main_rect() const
	{
		const DuelLayoutRects layout = this->current_layout();
		const bool targeting_player = this->target_flow_.is_targeting(this->match_, human_player);
		const std::vector<rules::Target> legal = targeting_player
			? this->target_flow_.legal_targets(this->match_, this->catalog_, human_player)
			: std::vector<rules::Target>{};

		switch (this->cursor_zone_)
		{
		case CursorZone::hand:
		{
			const auto hand_layout = this->compute_hand_layout();
			if (hand_layout.empty())
			{
				return std::nullopt;
			}
			const std::size_t idx = std::min(this->cursor_index_, hand_layout.size() - 1u);
			return hand_layout[idx].rect;
		}
		case CursorZone::player_board:
		{
			const auto slots = this->compute_board_slots(human_player, layout.player_creature_y);
			const bool can_target_self = targeting_player &&
				contains_target(legal, rules::Target{ rules::TargetKind::player, human_player });
			const std::size_t total = slots.size() + (can_target_self ? 1u : 0u);
			if (total == 0u)
			{
				return std::nullopt;
			}
			const std::size_t idx = std::min(this->cursor_index_, total - 1u);
			if (idx < slots.size())
			{
				return slots[idx].rect;
			}
			return layout.player_life_rect;
		}
		case CursorZone::opp_board:
		{
			const auto slots = this->compute_board_slots(ai_player, layout.opp_creature_y);
			const bool can_target_opp = targeting_player &&
				contains_target(legal, rules::Target{ rules::TargetKind::player, ai_player });
			const std::size_t total = slots.size() + (can_target_opp ? 1u : 0u);
			if (total == 0u)
			{
				return std::nullopt;
			}
			const std::size_t idx = std::min(this->cursor_index_, total - 1u);
			if (idx < slots.size())
			{
				return slots[idx].rect;
			}
			return layout.opp_life_rect;
		}
		case CursorZone::controls:
		{
			switch (this->cursor_index_)
			{
			case 0u: return layout.pass_btn;
			case 1u: return layout.ctrl_btn;
			case 2u: return layout.player_sup_btn_rect;
			case 3u: return layout.player_gy_btn_rect;
			default: return layout.menu_btn_rect;
			}
		}
		}
		return std::nullopt;
	}

	void DuelState::handle_ui_nav(const UiInputSnapshot& ui)
	{
		if (!ui.any_nav_input)
		{
			return;
		}

		auto rect_center = [](const labrador::RectangleF& r) noexcept {
			return labrador::Vector2F(r.x + r.width * 0.5f, r.y + r.height * 0.5f);
		};
		auto wrap_i = [](int cur, int delta, int count) noexcept {
			if (count <= 0) return 0;
			int next = (cur + delta) % count;
			return next < 0 ? next + count : next;
		};
		auto wrap_sz = [](std::size_t cur, int delta, std::size_t count) noexcept -> std::size_t {
			if (count == 0u) return 0u;
			const int n = static_cast<int>(count);
			int next = (static_cast<int>(cur) + delta) % n;
			if (next < 0) next += n;
			return static_cast<std::size_t>(next);
		};

		const bool left = ui.is_pressed(UiNavAction::left);
		const bool right = ui.is_pressed(UiNavAction::right);
		const bool up = ui.is_pressed(UiNavAction::up);
		const bool down = ui.is_pressed(UiNavAction::down);
		const bool confirm = ui.is_pressed(UiNavAction::confirm);
		const bool cancel = ui.is_pressed(UiNavAction::cancel);
		const bool alt_x = ui.is_pressed(UiNavAction::alt_x);
		const bool alt_y = ui.is_pressed(UiNavAction::alt_y);
		const bool tab_prev = ui.is_pressed(UiNavAction::tab_prev);
		const bool tab_next = ui.is_pressed(UiNavAction::tab_next);
		const bool back = ui.is_pressed(UiNavAction::back);
		const bool start = ui.is_pressed(UiNavAction::start);
		const bool shift_held = this->session_->app->keyboard()->state().is_down(labrador::Key::shift);

		if (!left && !right && !up && !down && !confirm && !cancel &&
			!alt_x && !alt_y && !tab_prev && !tab_next && !back && !start)
		{
			return;
		}

		// 1. Card Inspector overlay
		if (this->inspected_card_id_.has_value())
		{
			if (cancel || alt_x || alt_y)
			{
				this->close_inspector();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (confirm || start)
			{
				const int insp_pid = this->inspected_perm_id_;
				const std::optional<std::size_t> ab_idx = insp_pid >= 0
					? this->first_activatable_ability(insp_pid)
					: std::nullopt;
				this->close_inspector();
				if (ab_idx.has_value())
				{
					this->try_activate_human_ability(insp_pid, *ab_idx);
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
			}
			return;
		}

		// 2. Duel Menu overlay
		if (this->show_menu_overlay_)
		{
			const float menu_dy = this->clamped_modal_dy(menu_frame_rect);
			const float confirm_dy = this->clamped_modal_dy(menu_confirm_frame_rect);
			if (this->menu_confirm_action_ != MenuConfirmAction::none)
			{
				if (cancel || alt_y)
				{
					const bool was_puzzle_reset = (this->menu_confirm_action_ == MenuConfirmAction::puzzle_reset);
					this->menu_confirm_action_ = MenuConfirmAction::none;
					this->menu_confirm_cursor_ = 1;
					if (was_puzzle_reset)
					{
						this->show_menu_overlay_ = false;
					}
					this->session_->audio.play_sfx(SfxId::ui_back);
				}
				else if (left || right || up || down)
				{
					this->menu_confirm_cursor_ = 1 - std::clamp(this->menu_confirm_cursor_, 0, 1);
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (confirm || start)
				{
					const labrador::RectangleF target = offset_rect_y(
						(this->menu_confirm_cursor_ == 0)
							? menu_confirm_yes_btn
							: menu_confirm_cancel_btn,
						confirm_dy);
					this->handle_menu_tap(rect_center(target));
				}
				return;
			}
			if (cancel || alt_y)
			{
				this->show_menu_overlay_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (up)
			{
				do
				{
					this->menu_cursor_ = wrap_i(this->menu_cursor_, -1, 4);
				} while (this->is_bracket_or_limited_mode() && this->menu_cursor_ == 2);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				do
				{
					this->menu_cursor_ = wrap_i(this->menu_cursor_, 1, 4);
				} while (this->is_bracket_or_limited_mode() && this->menu_cursor_ == 2);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				const std::array<labrador::RectangleF, 4> btns = {{
					menu_resume_btn, menu_settings_btn, menu_restart_btn, menu_concede_btn
				}};
				const int idx = std::clamp(this->menu_cursor_, 0, 3);
				if (!(this->is_bracket_or_limited_mode() && idx == 2))
				{
					this->handle_menu_tap(rect_center(offset_rect_y(btns[static_cast<std::size_t>(idx)], menu_dy)));
				}
			}
			return;
		}

		// 3. Result screen
		if (rules::match_over(this->match_))
		{
			const float res_dy = this->clamped_modal_dy(res_frame_rect);
			const bool no_rematch = this->is_bracket_or_limited_mode();
			if (no_rematch)
			{
				this->result_cursor_ = 1;
			}
			if (cancel)
			{
				this->leave_to_club_hall();
			}
			else if (!no_rematch && (left || right || up || down))
			{
				this->result_cursor_ = 1 - std::clamp(this->result_cursor_, 0, 1);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				const labrador::RectangleF target = (no_rematch || this->result_cursor_ != 0)
					? this->result_exit_btn_rect()
					: offset_rect_y(res_rematch_btn, res_dy);
				this->handle_result_tap(rect_center(target));
			}
			return;
		}

		// 4. Scry overlay
		if (this->human_needs_scry())
		{
			const float scry_dy = this->clamped_modal_dy(scry_frame_rect);
			if (left || right)
			{
				this->scry_cursor_ = 1 - std::clamp(this->scry_cursor_, 0, 1);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (start)
			{
				this->handle_scry_tap(rect_center(offset_rect_y(scry_keep_btn, scry_dy)));
			}
			else if (confirm)
			{
				const labrador::RectangleF target = offset_rect_y(
					(this->scry_cursor_ == 0) ? scry_keep_btn : scry_bot_btn, scry_dy);
				this->handle_scry_tap(rect_center(target));
			}
			else if (alt_y)
			{
				this->session_->stop_rumble();
				this->show_menu_overlay_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			return;
		}

		// 5. Land fetch modal
		if (this->human_needs_land_fetch())
		{
			const auto& colors = this->match_.pending_land_fetch->available_colors;
			const int n = static_cast<int>(colors.size());
			if (n <= 0) return;
			this->fetch_cursor_ = std::clamp(this->fetch_cursor_, 0, n - 1);
			if (left)
			{
				this->fetch_cursor_ = wrap_i(this->fetch_cursor_, -1, n);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->fetch_cursor_ = wrap_i(this->fetch_cursor_, 1, n);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				constexpr float btn_w = 38.0f;
				constexpr float btn_h = 44.0f;
				constexpr float gap = 8.0f;
				const float total_w = static_cast<float>(n) * btn_w + static_cast<float>(n - 1) * gap;
				const float start_x = std::floor((logical_width - total_w) * 0.5f);
				const float btn_y = fetch_modal_frame.y + this->clamped_modal_dy(fetch_modal_frame) + 52.0f;
				const labrador::RectangleF pip_rect(
					start_x + static_cast<float>(this->fetch_cursor_) * (btn_w + gap),
					btn_y, btn_w, btn_h);
				this->handle_land_fetch_tap(rect_center(pip_rect));
			}
			return;
		}

		// 6. Forced sacrifice
		if (this->human_needs_forced_sacrifice())
		{
			const DuelLayoutRects layout = this->current_layout();
			this->cursor_zone_ = CursorZone::player_board;
			const auto slots = this->compute_board_slots(human_player, layout.player_creature_y);
			if (alt_y)
			{
				this->session_->stop_rumble();
				this->show_menu_overlay_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
			if (slots.empty()) return;
			if (this->cursor_index_ >= slots.size()) this->cursor_index_ = slots.size() - 1u;
			if (left)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, -1, slots.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, 1, slots.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x)
			{
				const int rep_id = this->representative_perm_id(slots[this->cursor_index_]);
				if (const rules::Permanent* p = rules::find_permanent(this->match_, rep_id))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, rep_id);
				}
			}
			else if (confirm)
			{
				this->dispatch_target_tap(rect_center(slots[this->cursor_index_].rect));
			}
			return;
		}

		// 7. Forced discard
		if (this->human_needs_forced_discard())
		{
			this->cursor_zone_ = CursorZone::hand;
			const auto& hand = this->match_.players[human_player].hand;
			if (alt_y)
			{
				this->session_->stop_rumble();
				this->show_menu_overlay_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				return;
			}
			if (hand.empty()) return;
			if (this->cursor_index_ >= hand.size()) this->cursor_index_ = hand.size() - 1u;
			if (left)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, -1, hand.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, 1, hand.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x)
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(hand[this->cursor_index_]);
			}
			else if (confirm)
			{
				if (rules::resolve_forced_discard(this->match_, this->catalog_, human_player, this->cursor_index_))
				{
					this->session_->audio.play_sfx(SfxId::card_flip);
					this->show_toast("Card discarded");
					this->checkpoint_resume_state();
				}
			}
			return;
		}

		// 8. Modal ("Choose One") picker
		if (this->target_flow_.awaiting_mode())
		{
			const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, human_player);
			if (def == nullptr || def->modal_options.empty())
			{
				this->apply_target_flow_result(this->target_flow_.cancel());
				return;
			}
			const int count = static_cast<int>(def->modal_options.size());
			const int total = count + 1; // last entry = Cancel
			this->modal_cursor_ = std::clamp(this->modal_cursor_, 0, total - 1);
			if (cancel || alt_y)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else if (up)
			{
				this->modal_cursor_ = wrap_i(this->modal_cursor_, -1, total);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				this->modal_cursor_ = wrap_i(this->modal_cursor_, 1, total);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm)
			{
				const float modal_dy = this->clamped_modal_dy(modal_frame_rect);
				const labrador::RectangleF r = offset_rect_y(
					(this->modal_cursor_ < count)
						? modal_option_rect(this->modal_cursor_, count)
						: modal_cancel_btn,
					modal_dy);
				this->handle_modal_picker_tap(rect_center(r));
			}
			return;
		}

		// 9. X-Stepper modal
		if (this->target_flow_.awaiting_x())
		{
			const float x_dy = this->clamped_modal_dy(x_frame_rect);
			if (cancel)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
			}
			else if (left || down)
			{
				this->handle_x_stepper_tap(rect_center(offset_rect_y(x_minus_btn, x_dy)));
			}
			else if (right || up)
			{
				this->handle_x_stepper_tap(rect_center(offset_rect_y(x_plus_btn, x_dy)));
			}
			else if (alt_y)
			{
				this->handle_x_stepper_tap(rect_center(offset_rect_y(x_max_btn, x_dy)));
			}
			else if (confirm || start)
			{
				this->handle_x_stepper_tap(rect_center(offset_rect_y(x_cast_btn, x_dy)));
			}
			return;
		}

		// 10. Additional-cost sacrifice
		if (this->target_flow_.awaiting_sac_perm())
		{
			if (cancel || alt_y)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				return;
			}
			const DuelLayoutRects layout = this->current_layout();
			this->cursor_zone_ = CursorZone::player_board;
			const auto slots = this->compute_board_slots(human_player, layout.player_creature_y);
			if (slots.empty()) return;
			if (this->cursor_index_ >= slots.size()) this->cursor_index_ = slots.size() - 1u;
			if (left)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, -1, slots.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, 1, slots.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x)
			{
				const int rep_id = this->representative_perm_id(slots[this->cursor_index_]);
				if (const rules::Permanent* p = rules::find_permanent(this->match_, rep_id))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, rep_id);
				}
			}
			else if (confirm)
			{
				this->handle_additional_cost_sac_tap(rect_center(slots[this->cursor_index_].rect));
			}
			return;
		}

		// 11. Additional-cost discard
		if (this->target_flow_.awaiting_discard_hand())
		{
			if (cancel || alt_y)
			{
				this->apply_target_flow_result(this->target_flow_.cancel("Cast cancelled"));
				return;
			}
			this->cursor_zone_ = CursorZone::hand;
			const auto hand_layout = this->compute_hand_layout();
			if (hand_layout.empty()) return;
			if (this->cursor_index_ >= hand_layout.size()) this->cursor_index_ = hand_layout.size() - 1u;
			if (left)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, -1, hand_layout.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->cursor_index_ = wrap_sz(this->cursor_index_, 1, hand_layout.size());
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x)
			{
				const std::size_t hidx = hand_layout[this->cursor_index_].hand_index;
				if (hidx < this->match_.players[human_player].hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(this->match_.players[human_player].hand[hidx]);
				}
			}
			else if (confirm)
			{
				this->handle_additional_cost_discard_tap(rect_center(hand_layout[this->cursor_index_].rect));
			}
			return;
		}

		// 12. Rules help modal
		if (this->show_rules_help_)
		{
			if (cancel || confirm || alt_y)
			{
				this->show_rules_help_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			return;
		}

		// 13. Action log modal
		if (this->show_log_modal_)
		{
			const float log_dy = this->clamped_modal_dy(log_frame_rect);
			if (cancel || alt_y)
			{
				this->show_log_modal_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (left || up)
			{
				this->handle_log_tap(rect_center(offset_rect_y(log_prev_btn, log_dy)));
			}
			else if (right || down)
			{
				this->handle_log_tap(rect_center(offset_rect_y(log_next_btn, log_dy)));
			}
			return;
		}

		// 14. Support modal (incl. Equip / Activate!)
		if (this->show_support_modal_)
		{
			const float sup_dy = this->clamped_modal_dy(sup_frame_rect);
			const auto ids = this->support_perm_ids_for(this->support_owner_);
			const int pages = total_pages(ids.size(), sup_items_per_page);
			const int page = std::clamp(this->support_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * sup_items_per_page);
			const int visible = page_start < ids.size()
				? static_cast<int>(std::min<std::size_t>(sup_items_per_page, ids.size() - page_start))
				: 0;
			if (visible > 0) this->sup_cursor_ = std::clamp(this->sup_cursor_, 0, visible - 1);
			else this->sup_cursor_ = 0;

			if (cancel || alt_y)
			{
				this->show_support_modal_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (tab_prev || (back && shift_held))
			{
				this->handle_support_tap(rect_center(offset_rect_y(sup_tab_you_btn, sup_dy)));
				this->sup_cursor_ = 0;
			}
			else if (tab_next || back)
			{
				this->handle_support_tap(rect_center(offset_rect_y(sup_tab_opp_btn, sup_dy)));
				this->sup_cursor_ = 0;
			}
			else if (left && pages > 1)
			{
				this->handle_support_tap(rect_center(offset_rect_y(sup_prev_btn, sup_dy)));
				this->sup_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_support_tap(rect_center(offset_rect_y(sup_next_btn, sup_dy)));
				this->sup_cursor_ = 0;
			}
			else if (up && visible > 0)
			{
				this->sup_cursor_ = wrap_i(this->sup_cursor_, -1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down && visible > 0)
			{
				this->sup_cursor_ = wrap_i(this->sup_cursor_, 1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x && visible > 0)
			{
				const int pid = ids[page_start + static_cast<std::size_t>(this->sup_cursor_)];
				if (const rules::Permanent* p = rules::find_permanent(this->match_, pid))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p->card_id, pid);
				}
			}
			else if (confirm && visible > 0)
			{
				this->handle_support_tap(rect_center(offset_rect_y(gy_row_rect(this->sup_cursor_), sup_dy)));
			}
			return;
		}

		// 15. Graveyard modal (incl. Flashback!)
		if (this->show_graveyard_modal_)
		{
			const float gy_dy = this->clamped_modal_dy(gy_frame_rect);
			const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
			const int pages = total_pages(gy.size(), gy_items_per_page);
			const int page = std::clamp(this->graveyard_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * gy_items_per_page);
			const int visible = page_start < gy.size()
				? static_cast<int>(std::min<std::size_t>(gy_items_per_page, gy.size() - page_start))
				: 0;
			if (visible > 0) this->gy_cursor_ = std::clamp(this->gy_cursor_, 0, visible - 1);
			else this->gy_cursor_ = 0;

			if (cancel || alt_y)
			{
				this->show_graveyard_modal_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (tab_prev || (back && shift_held))
			{
				this->handle_graveyard_tap(rect_center(offset_rect_y(gy_tab_you_btn, gy_dy)));
				this->gy_cursor_ = 0;
			}
			else if (tab_next || back)
			{
				this->handle_graveyard_tap(rect_center(offset_rect_y(gy_tab_opp_btn, gy_dy)));
				this->gy_cursor_ = 0;
			}
			else if (left && pages > 1)
			{
				this->handle_graveyard_tap(rect_center(offset_rect_y(gy_prev_btn, gy_dy)));
				this->gy_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_graveyard_tap(rect_center(offset_rect_y(gy_next_btn, gy_dy)));
				this->gy_cursor_ = 0;
			}
			else if (up && visible > 0)
			{
				this->gy_cursor_ = wrap_i(this->gy_cursor_, -1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down && visible > 0)
			{
				this->gy_cursor_ = wrap_i(this->gy_cursor_, 1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x && visible > 0)
			{
				const std::size_t offset = page_start + static_cast<std::size_t>(this->gy_cursor_);
				if (offset < gy.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(gy[gy.size() - 1u - offset]);
				}
			}
			else if (confirm && visible > 0)
			{
				this->handle_graveyard_tap(rect_center(offset_rect_y(gy_row_rect(this->gy_cursor_), gy_dy)));
			}
			return;
		}

		// 16. Stack popup
		if (this->show_stack_popup_)
		{
			const float stack_dy = this->clamped_modal_dy(stack_frame_rect);
			const int pages = total_pages(this->match_.stack.size(), stack_items_per_page);
			const int page = std::clamp(this->stack_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * stack_items_per_page);
			const int visible = page_start < this->match_.stack.size()
				? static_cast<int>(std::min<std::size_t>(stack_items_per_page, this->match_.stack.size() - page_start))
				: 0;
			if (visible > 0) this->stack_cursor_ = std::clamp(this->stack_cursor_, 0, visible - 1);
			else this->stack_cursor_ = 0;

			if (cancel || alt_y)
			{
				this->handle_stack_popup_tap(rect_center(offset_rect_y(stack_close_btn, stack_dy)));
			}
			else if (left && pages > 1)
			{
				this->handle_stack_popup_tap(rect_center(offset_rect_y(stack_prev_btn, stack_dy)));
				this->stack_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_stack_popup_tap(rect_center(offset_rect_y(stack_next_btn, stack_dy)));
				this->stack_cursor_ = 0;
			}
			else if (up && visible > 0)
			{
				this->stack_cursor_ = wrap_i(this->stack_cursor_, -1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down && visible > 0)
			{
				this->stack_cursor_ = wrap_i(this->stack_cursor_, 1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm)
			{
				if (this->target_flow_.counter_target_mode() && visible > 0)
				{
					this->handle_stack_popup_tap(rect_center(offset_rect_y(stack_row_rect(this->stack_cursor_), stack_dy)));
				}
				else
				{
					this->handle_stack_popup_tap(rect_center(offset_rect_y(stack_close_btn, stack_dy)));
				}
			}
			return;
		}

		// 17. Mixed token stack picker
		if (this->stack_picker_mode_ != StackPickerMode::none)
		{
			const float picker_dy = this->clamped_modal_dy(picker_frame_rect);
			const int pages = total_pages(this->stack_picker_ids_.size(), picker_items_per_page);
			const int page = std::clamp(this->stack_picker_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * picker_items_per_page);
			const int visible = page_start < this->stack_picker_ids_.size()
				? static_cast<int>(std::min<std::size_t>(picker_items_per_page, this->stack_picker_ids_.size() - page_start))
				: 0;
			if (visible > 0) this->picker_cursor_ = std::clamp(this->picker_cursor_, 0, visible - 1);
			else this->picker_cursor_ = 0;

			if (cancel || alt_y)
			{
				this->close_stack_picker();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (left && pages > 1)
			{
				this->handle_stack_picker_tap(rect_center(offset_rect_y(picker_prev_btn, picker_dy)));
				this->picker_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_stack_picker_tap(rect_center(offset_rect_y(picker_next_btn, picker_dy)));
				this->picker_cursor_ = 0;
			}
			else if (up && visible > 0)
			{
				this->picker_cursor_ = wrap_i(this->picker_cursor_, -1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down && visible > 0)
			{
				this->picker_cursor_ = wrap_i(this->picker_cursor_, 1, visible);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm && visible > 0)
			{
				this->handle_stack_picker_tap(rect_center(offset_rect_y(picker_row_rect(this->picker_cursor_), picker_dy)));
			}
			return;
		}

		// 18. Mulligan overlay
		if (this->match_.phase == rules::Phase::mulligan)
		{
			const float mull_dy = this->clamped_modal_dy(mull_frame_rect);
			auto& p0 = this->match_.players[human_player];
			const int card_count = static_cast<int>(p0.hand.size());
			const int total = 2 + card_count; // 0=keep, 1=mull, 2..=cards
			if (p0.mulligan_kept && this->mull_cursor_ < 2)
			{
				this->mull_cursor_ = card_count > 0 ? 2 : 0;
			}
			this->mull_cursor_ = std::clamp(this->mull_cursor_, 0, std::max(0, total - 1));

			if (cancel || alt_y)
			{
				this->clear_drag();
				this->session_->stop_rumble();
				this->show_menu_overlay_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (start && !p0.mulligan_kept)
			{
				this->handle_mulligan_tap(rect_center(offset_rect_y(mull_keep_btn, mull_dy)));
			}
			else if (left)
			{
				this->mull_cursor_ = wrap_i(this->mull_cursor_, -1, total);
				if (p0.mulligan_kept && this->mull_cursor_ < 2 && card_count > 0) this->mull_cursor_ = total - 1;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (right)
			{
				this->mull_cursor_ = wrap_i(this->mull_cursor_, 1, total);
				if (p0.mulligan_kept && this->mull_cursor_ < 2 && card_count > 0) this->mull_cursor_ = 2;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (up)
			{
				if (this->mull_cursor_ < 2)
				{
					this->mull_cursor_ = card_count > 0 ? (total - 1) : this->mull_cursor_;
				}
				else if (this->mull_cursor_ - 2 >= 4)
				{
					this->mull_cursor_ -= 4;
				}
				else if (!p0.mulligan_kept)
				{
					this->mull_cursor_ = 0;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				if (this->mull_cursor_ < 2)
				{
					this->mull_cursor_ = card_count > 0 ? 2 : this->mull_cursor_;
				}
				else if (this->mull_cursor_ - 2 + 4 < card_count)
				{
					this->mull_cursor_ += 4;
				}
				else if (!p0.mulligan_kept)
				{
					this->mull_cursor_ = 0;
				}
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (alt_x && this->mull_cursor_ >= 2)
			{
				const std::size_t idx = static_cast<std::size_t>(this->mull_cursor_ - 2);
				if (idx < p0.hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(p0.hand[idx]);
				}
			}
			else if (confirm)
			{
				if (!p0.mulligan_kept && this->mull_cursor_ == 0)
				{
					this->handle_mulligan_tap(rect_center(offset_rect_y(mull_keep_btn, mull_dy)));
				}
				else if (!p0.mulligan_kept && this->mull_cursor_ == 1)
				{
					this->handle_mulligan_tap(rect_center(offset_rect_y(mull_redraw_btn, mull_dy)));
				}
				else if (this->mull_cursor_ >= 2)
				{
					const int idx = this->mull_cursor_ - 2;
					const int row = idx / 4;
					const int col = idx % 4;
					const labrador::RectangleF card_rect(
						28.0f + static_cast<float>(col) * 58.0f,
						146.0f + mull_dy + static_cast<float>(row) * 102.0f,
						52.0f, 94.0f);
					this->handle_mulligan_tap(rect_center(card_rect));
				}
			}
			return;
		}

		// 19. Active Duel: zones (Hand <-> Player Board <-> Opponent Board <-> Controls)
		const bool is_targeting = this->target_flow_.is_targeting(this->match_, human_player);

		if (cancel)
		{
			if (this->target_flow_.state().active)
			{
				this->close_top_modal();
			}
			else if (this->selected_hand_index_.has_value())
			{
				this->selected_hand_index_.reset();
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else
			{
				this->clear_drag();
				this->session_->stop_rumble();
				this->show_menu_overlay_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			return;
		}

		if (alt_y)
		{
			if (is_targeting && !this->human_needs_trigger_target())
			{
				const TargetingMode mode = this->target_flow_.state().mode;
				const char* msg = (mode == TargetingMode::activated_ability)
					? "Ability cancelled"
					: ((mode == TargetingMode::equip_ability)
						? "Equip cancelled"
						: "Cast cancelled");
				this->apply_target_flow_result(this->target_flow_.cancel(msg));
			}
			else
			{
				this->clear_drag();
				this->session_->stop_rumble();
				this->show_menu_overlay_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			return;
		}

		if (start && !is_targeting)
		{
			this->trigger_primary_action();
			return;
		}

		auto cycle_zone = [&](int delta) {
			constexpr std::array<CursorZone, 4> order = {{
				CursorZone::hand,
				CursorZone::player_board,
				CursorZone::opp_board,
				CursorZone::controls,
			}};
			int cur = 0;
			for (int i = 0; i < 4; ++i)
			{
				if (order[static_cast<std::size_t>(i)] == this->cursor_zone_)
				{
					cur = i;
					break;
				}
			}
			for (int step = 0; step < 4; ++step)
			{
				cur = wrap_i(cur, delta, 4);
				const CursorZone candidate = order[static_cast<std::size_t>(cur)];
				if (this->cursor_zone_count(candidate) > 0u)
				{
					this->cursor_zone_ = candidate;
					this->cursor_index_ = 0u;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					return;
				}
			}
		};

		if (tab_next || (back && !shift_held))
		{
			cycle_zone(1);
			return;
		}
		if (tab_prev || (back && shift_held))
		{
			cycle_zone(-1);
			return;
		}
		if (up)
		{
			// Visual order top-to-bottom: opp_board -> player_board -> hand -> controls
			cycle_zone(this->cursor_zone_ == CursorZone::controls ? -1 : 1);
			return;
		}
		if (down)
		{
			cycle_zone(this->cursor_zone_ == CursorZone::hand ? 3 : -1);
			return;
		}

		this->clamp_cursor_index();
		const std::size_t zone_count = this->cursor_zone_count(this->cursor_zone_);
		if (left && zone_count > 0u)
		{
			this->cursor_index_ = wrap_sz(this->cursor_index_, -1, zone_count);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (right && zone_count > 0u)
		{
			this->cursor_index_ = wrap_sz(this->cursor_index_, 1, zone_count);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		if (alt_x)
		{
			if (this->cursor_zone_ == CursorZone::hand)
			{
				const auto& hand = this->match_.players[human_player].hand;
				if (this->cursor_index_ < hand.size())
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(hand[this->cursor_index_]);
				}
			}
			else if (this->cursor_zone_ == CursorZone::player_board ||
				this->cursor_zone_ == CursorZone::opp_board)
			{
				const DuelLayoutRects layout = this->current_layout();
				const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? human_player : ai_player;
				const float row_y = (ctrl == human_player) ? layout.player_creature_y : layout.opp_creature_y;
				const auto slots = this->compute_board_slots(ctrl, row_y);
				if (this->cursor_index_ < slots.size())
				{
					const int rep_id = this->representative_perm_id(slots[this->cursor_index_]);
					if (const rules::Permanent* p = rules::find_permanent(this->match_, rep_id))
					{
						this->session_->audio.play_sfx(SfxId::ui_tap);
						this->open_inspector(p->card_id, rep_id);
					}
				}
			}
			return;
		}

		if (confirm)
		{
			const std::optional<labrador::RectangleF> rect = this->focused_main_rect();
			if (this->target_flow_.is_targeting(this->match_, human_player))
			{
				if (rect.has_value()) this->dispatch_target_tap(rect_center(*rect));
			}
			else if (this->cursor_zone_ == CursorZone::hand)
			{
				const auto hand_layout = this->compute_hand_layout();
				if (!hand_layout.empty())
				{
					const std::size_t idx = std::min(this->cursor_index_, hand_layout.size() - 1u);
					const std::size_t hidx = hand_layout[idx].hand_index;
					if (this->selected_hand_index_.has_value() && *this->selected_hand_index_ == hidx)
					{
						this->try_play_or_begin_targeting(hidx);
					}
					else
					{
						this->handle_hand_tap(rect_center(hand_layout[idx].rect));
					}
				}
			}
			else if (this->cursor_zone_ == CursorZone::player_board ||
				this->cursor_zone_ == CursorZone::opp_board)
			{
				if (rect.has_value())
				{
					this->handle_board_tap(rect_center(*rect));
				}
			}
			else if (this->cursor_zone_ == CursorZone::controls)
			{
				switch (this->cursor_index_)
				{
				case 0u:
					if (this->primary_button_enabled()) this->trigger_primary_action();
					break;
				case 1u:
					this->full_control_ = !this->full_control_;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast(this->full_control_ ? "Full Control ON" : "Auto-Pass ON");
					break;
				case 2u:
					this->open_support_modal(human_player);
					break;
				case 3u:
					this->open_graveyard_modal(human_player);
					break;
				default:
					this->clear_drag();
					this->session_->stop_rumble();
					this->show_menu_overlay_ = true;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					break;
				}
			}
		}
	}

	void DuelState::draw_nav_focus_ring(labrador::DrawList& list) const
	{
		if (!this->session_->last_ui_input().show_focus_ring())
		{
			return;
		}
		const PaletteColours& pal = this->session_->palette;
		const float pulse = this->focus_pulse_;

		if (this->inspected_card_id_.has_value())
		{
			const int insp_pid = this->inspected_perm_id_;
			if (insp_pid >= 0 && this->first_activatable_ability(insp_pid).has_value())
			{
				const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				draw_focus_ring(list, labrador::RectangleF(24.0f, frame_y + 332.0f, 240.0f, 34.0f), pal, pulse);
			}
			return;
		}
		if (this->show_menu_overlay_)
		{
			if (this->menu_confirm_action_ != MenuConfirmAction::none)
			{
				const float confirm_dy = this->clamped_modal_dy(menu_confirm_frame_rect);
				draw_focus_ring(
					list,
					offset_rect_y(
						this->menu_confirm_cursor_ == 0 ? menu_confirm_yes_btn : menu_confirm_cancel_btn,
						confirm_dy),
					pal, pulse);
				return;
			}
			const float menu_dy = this->clamped_modal_dy(menu_frame_rect);
			const std::array<labrador::RectangleF, 4> btns = {{
				menu_resume_btn, menu_settings_btn, menu_restart_btn, menu_concede_btn
			}};
			draw_focus_ring(list,
				offset_rect_y(btns[static_cast<std::size_t>(std::clamp(this->menu_cursor_, 0, 3))], menu_dy),
				pal, pulse);
			return;
		}
		if (rules::match_over(this->match_))
		{
			const float res_dy = this->clamped_modal_dy(res_frame_rect);
			const labrador::RectangleF target =
				(this->is_bracket_or_limited_mode() || this->result_cursor_ != 0)
					? this->result_exit_btn_rect()
					: offset_rect_y(res_rematch_btn, res_dy);
			draw_focus_ring(list, target, pal, pulse);
			return;
		}
		if (this->human_needs_scry())
		{
			const float scry_dy = this->clamped_modal_dy(scry_frame_rect);
			draw_focus_ring(
				list,
				offset_rect_y(this->scry_cursor_ == 0 ? scry_keep_btn : scry_bot_btn, scry_dy),
				pal, pulse);
			return;
		}
		if (this->human_needs_land_fetch())
		{
			const auto& colors = this->match_.pending_land_fetch->available_colors;
			if (!colors.empty())
			{
				const int n = static_cast<int>(colors.size());
				const int idx = std::clamp(this->fetch_cursor_, 0, n - 1);
				constexpr float btn_w = 38.0f;
				constexpr float btn_h = 44.0f;
				constexpr float gap = 8.0f;
				const float total_w = static_cast<float>(n) * btn_w + static_cast<float>(n - 1) * gap;
				const float start_x = std::floor((logical_width - total_w) * 0.5f);
				draw_focus_ring(
					list,
					labrador::RectangleF(start_x + static_cast<float>(idx) * (btn_w + gap),
						fetch_modal_frame.y + this->clamped_modal_dy(fetch_modal_frame) + 52.0f, btn_w, btn_h),
					pal, pulse);
			}
			return;
		}
		if (this->target_flow_.awaiting_mode())
		{
			const rules::CardDef* def = this->target_flow_.active_card_def(
				this->match_, this->catalog_, human_player);
			if (def != nullptr && !def->modal_options.empty())
			{
				const float modal_dy = this->clamped_modal_dy(modal_frame_rect);
				const int count = static_cast<int>(def->modal_options.size());
				const int idx = std::clamp(this->modal_cursor_, 0, count);
				draw_focus_ring(
					list,
					offset_rect_y(idx < count ? modal_option_rect(idx, count) : modal_cancel_btn, modal_dy),
					pal, pulse);
			}
			return;
		}
		if (this->target_flow_.awaiting_x())
		{
			draw_focus_ring(list, offset_rect_y(x_cast_btn, this->clamped_modal_dy(x_frame_rect)), pal, pulse);
			return;
		}
		if (this->show_rules_help_)
		{
			draw_focus_ring(list, offset_rect_y(help_close_btn, this->clamped_modal_dy(help_frame_rect)), pal, pulse);
			return;
		}
		if (this->show_log_modal_)
		{
			draw_focus_ring(list, offset_rect_y(log_close_btn, this->clamped_modal_dy(log_frame_rect)), pal, pulse);
			return;
		}
		if (this->show_support_modal_)
		{
			const float sup_dy = this->clamped_modal_dy(sup_frame_rect);
			const auto ids = this->support_perm_ids_for(this->support_owner_);
			const int pages = total_pages(ids.size(), sup_items_per_page);
			const int page = std::clamp(this->support_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * sup_items_per_page);
			const int visible = page_start < ids.size()
				? static_cast<int>(std::min<std::size_t>(sup_items_per_page, ids.size() - page_start))
				: 0;
			if (visible > 0)
			{
				draw_focus_ring(list, offset_rect_y(gy_row_rect(std::clamp(this->sup_cursor_, 0, visible - 1)), sup_dy), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, offset_rect_y(sup_close_btn, sup_dy), pal, pulse);
			}
			return;
		}
		if (this->show_graveyard_modal_)
		{
			const float gy_dy = this->clamped_modal_dy(gy_frame_rect);
			const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
			const int pages = total_pages(gy.size(), gy_items_per_page);
			const int page = std::clamp(this->graveyard_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * gy_items_per_page);
			const int visible = page_start < gy.size()
				? static_cast<int>(std::min<std::size_t>(gy_items_per_page, gy.size() - page_start))
				: 0;
			if (visible > 0)
			{
				draw_focus_ring(list, offset_rect_y(gy_row_rect(std::clamp(this->gy_cursor_, 0, visible - 1)), gy_dy), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, offset_rect_y(gy_close_btn, gy_dy), pal, pulse);
			}
			return;
		}
		if (this->show_stack_popup_)
		{
			const float stack_dy = this->clamped_modal_dy(stack_frame_rect);
			const int pages = total_pages(this->match_.stack.size(), stack_items_per_page);
			const int page = std::clamp(this->stack_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * stack_items_per_page);
			const int visible = page_start < this->match_.stack.size()
				? static_cast<int>(std::min<std::size_t>(stack_items_per_page, this->match_.stack.size() - page_start))
				: 0;
			if (visible > 0)
			{
				draw_focus_ring(list, offset_rect_y(stack_row_rect(std::clamp(this->stack_cursor_, 0, visible - 1)), stack_dy), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, offset_rect_y(stack_close_btn, stack_dy), pal, pulse);
			}
			return;
		}
		if (this->stack_picker_mode_ != StackPickerMode::none)
		{
			const float picker_dy = this->clamped_modal_dy(picker_frame_rect);
			const int pages = total_pages(this->stack_picker_ids_.size(), picker_items_per_page);
			const int page = std::clamp(this->stack_picker_page_, 0, pages - 1);
			const std::size_t page_start = static_cast<std::size_t>(page * picker_items_per_page);
			const int visible = page_start < this->stack_picker_ids_.size()
				? static_cast<int>(std::min<std::size_t>(picker_items_per_page, this->stack_picker_ids_.size() - page_start))
				: 0;
			if (visible > 0)
			{
				draw_focus_ring(list, offset_rect_y(picker_row_rect(std::clamp(this->picker_cursor_, 0, visible - 1)), picker_dy), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, offset_rect_y(picker_close_btn, picker_dy), pal, pulse);
			}
			return;
		}
		if (this->match_.phase == rules::Phase::mulligan)
		{
			const float mull_dy = this->clamped_modal_dy(mull_frame_rect);
			const auto& p0 = this->match_.players[human_player];
			if (this->mull_cursor_ == 0 && !p0.mulligan_kept)
			{
				draw_focus_ring(list, offset_rect_y(mull_keep_btn, mull_dy), pal, pulse);
			}
			else if (this->mull_cursor_ == 1 && !p0.mulligan_kept)
			{
				draw_focus_ring(list, offset_rect_y(mull_redraw_btn, mull_dy), pal, pulse);
			}
			else if (this->mull_cursor_ >= 2)
			{
				const int idx = this->mull_cursor_ - 2;
				if (idx < static_cast<int>(p0.hand.size()))
				{
					const int row = idx / 4;
					const int col = idx % 4;
					draw_focus_ring(
						list,
						labrador::RectangleF(
							28.0f + static_cast<float>(col) * 58.0f,
							146.0f + mull_dy + static_cast<float>(row) * 102.0f,
							52.0f, 94.0f),
						pal, pulse);
				}
			}
			return;
		}

		if (const std::optional<labrador::RectangleF> rect = this->focused_main_rect())
		{
			draw_focus_ring(list, *rect, pal, pulse);
		}
	}
}
