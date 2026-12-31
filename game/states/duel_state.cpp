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
		constexpr float opp_creature_y = 58.0f;
		constexpr float plr_creature_y = 174.0f;

		// Top opponent bar (y=0..48).
		const labrador::RectangleF opp_life_rect(4.0f, 4.0f, 56.0f, 20.0f);
		const labrador::RectangleF opp_gy_btn_rect(4.0f, 26.0f, 27.0f, 16.0f);
		const labrador::RectangleF opp_exile_rect(33.0f, 26.0f, 27.0f, 16.0f);
		const labrador::RectangleF opp_portrait_rect(63.0f, 4.0f, 36.0f, 36.0f);
		const labrador::RectangleF help_btn_rect(193.0f, 4.0f, 20.0f, 18.0f);
		const labrador::RectangleF log_btn_rect(215.0f, 4.0f, 28.0f, 18.0f);
		const labrador::RectangleF menu_btn_rect(245.0f, 4.0f, 39.0f, 18.0f);

		// Center & player strips.
		const labrador::RectangleF stack_badge_rect(222.0f, 132.0f, 60.0f, 26.0f);
		const labrador::RectangleF player_life_rect(4.0f, 286.0f, 32.0f, 20.0f);
		const labrador::RectangleF player_sup_btn_rect(152.0f, 286.0f, 44.0f, 20.0f);
		const labrador::RectangleF player_exile_rect(200.0f, 286.0f, 36.0f, 20.0f);
		const labrador::RectangleF player_gy_btn_rect(240.0f, 286.0f, 44.0f, 20.0f);
		const labrador::RectangleF tutorial_banner_rect(6.0f, 307.0f, 276.0f, 14.0f);

		// Puzzle HUD strip (reuses y=306..322 slot above hand fan).
		const labrador::RectangleF puzzle_turns_rect(4.0f, 306.0f, 78.0f, 16.0f);
		const labrador::RectangleF puzzle_hint_btn(85.0f, 306.0f, 58.0f, 16.0f);
		const labrador::RectangleF puzzle_reset_btn(146.0f, 306.0f, 58.0f, 16.0f);
		const labrador::RectangleF puzzle_diff_rect(207.0f, 306.0f, 77.0f, 16.0f);
		const labrador::RectangleF puzzle_hint_overlay(16.0f, 198.0f, 256.0f, 102.0f);

		// Land fetch color-pip picker modal.
		const labrador::RectangleF fetch_modal_frame(20.0f, 180.0f, 248.0f, 128.0f);

		// Undo manual land taps.
		const labrador::RectangleF undo_tap_rect(234.0f, 250.0f, 48.0f, 26.0f);

		// Bottom one-thumb action bar (y=452..512).
		const labrador::RectangleF left_action_btn(6.0f, 462.0f, 68.0f, 38.0f);
		const labrador::RectangleF mid_action_btn(78.0f, 462.0f, 54.0f, 38.0f);
		const labrador::RectangleF cycle_left_btn(6.0f, 462.0f, 54.0f, 38.0f);
		const labrador::RectangleF cycle_mid_btn(63.0f, 462.0f, 70.0f, 38.0f);
		const labrador::RectangleF ctrl_btn(138.0f, 462.0f, 48.0f, 38.0f);
		const labrador::RectangleF primary_btn(190.0f, 458.0f, 92.0f, 44.0f);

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

		// Compact Flashback pill on G:N button.
		const labrador::RectangleF player_fb_pill_rect(264.0f, 275.0f, 20.0f, 10.0f);
		// Compact active DuelModifier badge in opponent bar.
		const labrador::RectangleF modifier_badge_rect(102.0f, 17.0f, 50.0f, 10.0f);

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

		const char* phase_short_label(rules::Phase phase) noexcept
		{
			switch (phase)
			{
			case rules::Phase::mulligan: return "MULL";
			case rules::Phase::untap: return "UNTAP";
			case rules::Phase::upkeep: return "UPKP";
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
		MatchCompleteCallback on_complete)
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
		state->resumed_match_state_ = std::move(snapshot.match_state);
		state->resume_kind_ = ctx.kind;
		state->resume_round_index_ = ctx.round_index;
		state->resumed_limited_run_ = std::move(snapshot.limited_run);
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
			if (this->resumed_limited_run_.has_value())
			{
				ResumeSnapshot snap;
				snap.schema_version = current_resume_schema_version;
				snap.pack_id = this->session_->pack.id;
				snap.limited_run = this->resumed_limited_run_;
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
				: resources->wrap_text(this->session_->small_font, this->puzzle_.hint, 236.0f);
		}
		if (this->resumed_from_snapshot_ && this->resumed_match_state_.has_value())
		{
			this->match_ = std::move(*this->resumed_match_state_);
			this->resumed_match_state_.reset();
			this->ai_timer_ = this->current_ai_step_delay();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->sync_feedback_snapshots();
			this->show_toast("Duel resumed", 1.8f);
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

	void DuelState::handle_forced_sacrifice_tap(const labrador::Vector2F& pos)
	{
		if (!this->human_needs_forced_sacrifice())
		{
			return;
		}
		for (const BoardSlotItem& slot : this->compute_board_slots(human_player, plr_creature_y))
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			if (slot.is_token_stack &&
				slot.instance_ids.size() > 1 &&
				this->tokens_have_mixed_state(slot.instance_ids))
			{
				this->open_stack_picker(
					StackPickerMode::sacrifice_target, slot.card_id, slot.instance_ids);
				return;
			}
			const int chosen_id = slot.instance_ids.front();
			if (rules::resolve_forced_sacrifice(this->match_, this->catalog_, human_player, chosen_id))
			{
				this->session_->audio.play_sfx(SfxId::creature_die);
				this->show_toast("Creature sacrificed");
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->check_match_finished();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Can't sacrifice that");
			}
			return;
		}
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
		const float btn_y = fetch_modal_frame.y + 52.0f;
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
		if (this->show_puzzle_hint_ && contains(puzzle_hint_overlay, pos))
		{
			this->show_puzzle_hint_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return true;
		}
		if (contains(puzzle_hint_btn, pos))
		{
			this->show_puzzle_hint_ = !this->show_puzzle_hint_;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return true;
		}
		if (contains(puzzle_reset_btn, pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->start_match(this->seed_);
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
		const labrador::RectangleF keep_btn(28.0f, 344.0f, 110.0f, 44.0f);
		const labrador::RectangleF bot_btn(150.0f, 344.0f, 110.0f, 44.0f);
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
		const rules::Permanent* perm = rules::find_permanent(this->match_, perm_id);
		const rules::CardDef* def = (perm != nullptr) ? this->catalog_.find(perm->card_id) : nullptr;
		if (perm == nullptr || def == nullptr || perm->controller != human_player ||
			ab_idx >= def->activated_abilities.size())
		{
			return false;
		}
		if (!rules::can_activate_ability(this->match_, this->catalog_, human_player, perm_id, ab_idx))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't activate now");
			return false;
		}
		const rules::ActivatedAbilityDef& ab = def->activated_abilities[ab_idx];
		const std::vector<rules::SpellEffect> effs = rules::resolved_effects(ab.effect, ab.effects);
		bool requires_target = false;
		for (const rules::SpellEffect& eff : effs)
		{
			if (rules::effect_requires_target(eff))
			{
				requires_target = true;
				break;
			}
		}
		if (!requires_target)
		{
			if (rules::activate_ability(this->match_, this->catalog_, human_player, perm_id, ab_idx, {}))
			{
				this->activating_ability_.reset();
				this->session_->audio.play_sfx(SfxId::ability_activate);
				this->show_toast(ab.label.empty() ? "Activated!" : ab.label);
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->check_match_finished();
				return true;
			}
			return false;
		}
		const std::vector<rules::Target> targets =
			rules::legal_targets_for_ability(this->match_, this->catalog_, human_player, perm_id, ab_idx);
		if (targets.empty())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("No legal target");
			return false;
		}
		if (targets.size() == 1)
		{
			if (rules::activate_ability(this->match_, this->catalog_, human_player, perm_id, ab_idx, targets.front()))
			{
				this->activating_ability_.reset();
				this->session_->audio.play_sfx(SfxId::ability_activate);
				this->show_toast(ab.label.empty() ? "Activated!" : ab.label);
				this->ai_timer_ = this->current_ai_step_delay();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
				this->check_match_finished();
				return true;
			}
			return false;
		}
		this->activating_ability_ = std::make_pair(perm_id, ab_idx);
		this->targeting_hand_index_.reset();
		this->pending_primary_target_.reset();
		this->equipping_perm_id_.reset();
		this->counter_target_mode_ = false;
		this->selected_hand_index_.reset();
		this->show_support_modal_ = false;
		this->session_->audio.play_sfx(SfxId::ui_tap);
		this->show_toast("Tap target for ability", 3.0f);
		return true;
	}

	void DuelState::handle_ability_target_tap(const labrador::Vector2F& pos)
	{
		if (!this->activating_ability_.has_value())
		{
			return;
		}
		const int perm_id = this->activating_ability_->first;
		const std::size_t ab_idx = this->activating_ability_->second;
		const std::vector<rules::Target> legal =
			rules::legal_targets_for_ability(this->match_, this->catalog_, human_player, perm_id, ab_idx);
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
			const auto check_slots = [&](const std::vector<BoardSlotItem>& slots)
			{
				for (const BoardSlotItem& slot : slots)
				{
					if (!contains(slot.rect, pos)) continue;
					for (const int id : slot.instance_ids)
					{
						const rules::Target cand{ rules::TargetKind::permanent, id };
						if (contains_target(legal, cand))
						{
							chosen = cand;
							return;
						}
					}
				}
			};
			check_slots(this->compute_board_slots(ai_player, opp_creature_y));
			if (chosen.kind == rules::TargetKind::none)
			{
				check_slots(this->compute_board_slots(human_player, plr_creature_y));
			}
		}
		if (chosen.kind == rules::TargetKind::none)
		{
			this->activating_ability_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Ability cancelled");
			return;
		}
		if (!contains_target(legal, chosen))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Invalid target");
			return;
		}
		if (rules::activate_ability(this->match_, this->catalog_, human_player, perm_id, ab_idx, chosen))
		{
			this->activating_ability_.reset();
			this->session_->audio.play_sfx(SfxId::ability_activate);
			this->show_toast("Ability activated!");
			this->ai_timer_ = this->current_ai_step_delay();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->checkpoint_resume_state();
			this->check_match_finished();
		}
		else
		{
			const int ward_tax = this->active_ward_cost_for_target(chosen);
			const rules::Permanent* src = rules::find_permanent(this->match_, perm_id);
			const rules::CardDef* src_def = src != nullptr ? this->catalog_.find(src->card_id) : nullptr;
			if (ward_tax > 0 && src_def != nullptr && ab_idx < src_def->activated_abilities.size())
			{
				const rules::ManaCost total_cost = rules::effective_ability_cost(
					this->match_, this->catalog_, human_player,
					src_def->activated_abilities[ab_idx], chosen);
				if (!rules::plan_auto_tap(this->match_, this->catalog_, human_player, total_cost).has_value())
				{
					this->activating_ability_.reset();
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Need +" + std::to_string(ward_tax) + " mana for Ward");
					return;
				}
			}
			this->activating_ability_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't activate");
		}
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
		const float hand_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);

		const labrador::Vector2F plr_deck_pos(68.0f, 296.0f);
		const labrador::Vector2F opp_deck_pos(134.0f, 34.0f);
		const labrador::Vector2F plr_hand_pos(144.0f, 376.0f + hand_eh);
		const labrador::Vector2F opp_hand_pos(112.0f, 34.0f);
		const labrador::Vector2F plr_gy_pos(
			player_gy_btn_rect.x + player_gy_btn_rect.width * 0.5f,
			player_gy_btn_rect.y + player_gy_btn_rect.height * 0.5f);
		const labrador::Vector2F opp_gy_pos(
			opp_gy_btn_rect.x + opp_gy_btn_rect.width * 0.5f,
			opp_gy_btn_rect.y + opp_gy_btn_rect.height * 0.5f);
		const labrador::Vector2F plr_exile_pos(
			player_exile_rect.x + player_exile_rect.width * 0.5f,
			player_exile_rect.y + player_exile_rect.height * 0.5f);
		const labrador::Vector2F opp_exile_pos(
			opp_exile_rect.x + opp_exile_rect.width * 0.5f,
			opp_exile_rect.y + opp_exile_rect.height * 0.5f);
		const labrador::Vector2F stack_pos(
			stack_badge_rect.x + stack_badge_rect.width * 0.5f,
			stack_badge_rect.y + stack_badge_rect.height * 0.5f);

		const int cur_p_life = this->match_.players[human_player].life;
		const int cur_o_life = this->match_.players[ai_player].life;
		if (cur_p_life != this->last_player_life_)
		{
			const int delta = cur_p_life - this->last_player_life_;
			this->player_life_flash_ = 0.75f;
			this->vfx_.spawn_floating_text(
				labrador::Vector2F(62.0f, 322.0f),
				(delta > 0 ? "+" : "") + std::to_string(delta),
				delta > 0 ? pal.success : pal.danger);
			if (delta < 0)
			{
				play_hit = true;
				any_combat_hit = true;
				this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f), 0.22f, reduce_motion);
				this->vfx_.spawn_burst(labrador::Vector2F(62.0f, 330.0f), pal.danger, 8, 52.0f);
				this->vfx_.spawn_clash_ring(labrador::Vector2F(62.0f, 330.0f), pal.danger, 0.24f, 24.0f, reduce_motion);
			}
			else
			{
				this->vfx_.spawn_burst(labrador::Vector2F(62.0f, 330.0f), pal.success, 6, 40.0f);
			}
			this->last_player_life_ = cur_p_life;
		}
		if (cur_o_life != this->last_opp_life_)
		{
			const int delta = cur_o_life - this->last_opp_life_;
			this->opp_life_flash_ = 0.75f;
			this->vfx_.spawn_floating_text(
				labrador::Vector2F(186.0f, 22.0f),
				(delta > 0 ? "+" : "") + std::to_string(delta),
				delta > 0 ? pal.success : pal.danger);
			if (delta < 0)
			{
				play_hit = true;
				any_combat_hit = true;
				this->vfx_.trigger_shake(std::min(5.0f, 1.5f + static_cast<float>(-delta) * 0.5f), 0.22f, reduce_motion);
				this->vfx_.spawn_burst(labrador::Vector2F(186.0f, 24.0f), pal.danger, 8, 52.0f);
				this->vfx_.spawn_clash_ring(labrador::Vector2F(186.0f, 24.0f), pal.danger, 0.24f, 24.0f, reduce_motion);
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
						? (perm.controller == human_player ? labrador::Vector2F(90.0f, 263.0f) : labrador::Vector2F(176.0f, 34.0f))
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
		this->targeting_hand_index_.reset();
		this->pending_primary_target_.reset();
		this->equipping_perm_id_.reset();
		this->activating_ability_.reset();
		this->pending_cast_ = {};
		this->counter_target_mode_ = false;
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

			if (!this->last_progression_.achievements.newly_unlocked_ids.empty())
			{
				const std::string& first_id = this->last_progression_.achievements.newly_unlocked_ids.front();
				const world::AchievementDef* adef = world::find_achievement(first_id);
				const std::string name = adef != nullptr ? adef->name : first_id;
				this->show_toast("Achievement: " + name, 3.2f);
			}
			else if (this->last_progression_.bounties.completed_count > 0)
			{
				this->show_toast(
					"Bounty complete! +" +
						std::to_string(this->last_progression_.bounties.total_reward_currency),
					3.0f);
			}
		}

		// Match finished (win/loss/draw/forfeit) -> clear duel resume checkpoint.
		// For Limited duels with an on_complete_ handler, that handler already
		// persisted the updated post-round run or cleared the snapshot on finish.
		if (this->resume_kind_ == DuelResumeKind::limited && this->on_complete_)
		{
			this->resumed_limited_run_.reset();
		}
		else
		{
			this->resumed_limited_run_.reset();
			this->clear_duel_resume_checkpoint();
		}

		const labrador::RenderResources* resources = this->session_->app->render_resources();
		const std::string& line = (outcome > 0)
			? this->npc_.victory_line
			: ((outcome < 0) ? this->npc_.defeat_line : std::string{});
		this->result_wrapped_quote_ = line.empty()
			? std::string{}
			: resources->wrap_text(this->session_->small_font, line, 218.0f);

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

		this->targeting_hand_index_.reset();
		this->pending_primary_target_.reset();
		this->equipping_perm_id_.reset();
		this->pending_cast_ = {};
		this->counter_target_mode_ = false;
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
		this->inspected_wrapped_rules_ = resources->wrap_text(
			this->session_->mono_font, def->rules_text, 218.0f);
		this->inspected_wrapped_flavor_ = resources->wrap_text(
			this->session_->small_font, def->flavor_text, 218.0f);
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
		this->log_page_ = 0;
		this->show_log_modal_ = true;
		this->show_graveyard_modal_ = false;
		this->show_support_modal_ = false;
		this->show_rules_help_ = false;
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
			this->show_menu_overlay_ = false;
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
			if (this->counter_target_mode_)
			{
				this->counter_target_mode_ = false;
				this->targeting_hand_index_.reset();
				this->pending_primary_target_.reset();
				this->pending_cast_ = {};
			}
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
		else if (this->pending_cast_.active)
		{
			this->cancel_pending_cast("Cast cancelled");
		}
	}

	bool DuelState::human_needs_trigger_target() const noexcept
	{
		return rules::needs_trigger_target(this->match_) &&
			this->match_.pending_triggers.front().controller == human_player;
	}

	bool DuelState::ai_needs_trigger_target() const noexcept
	{
		return rules::needs_trigger_target(this->match_) &&
			this->match_.pending_triggers.front().controller == ai_player;
	}

	std::vector<rules::Target> DuelState::current_legal_targets() const
	{
		if (this->human_needs_trigger_target())
		{
			return rules::legal_targets_for_pending_trigger(
				this->match_, this->catalog_, this->match_.pending_triggers.front());
		}
		if (this->activating_ability_.has_value())
		{
			return rules::legal_targets_for_ability(
				this->match_, this->catalog_, human_player,
				this->activating_ability_->first,
				this->activating_ability_->second);
		}
		if (this->equipping_perm_id_.has_value())
		{
			std::vector<rules::Target> targets;
			for (const rules::Permanent& perm : this->match_.battlefield)
			{
				if (rules::can_activate_equip(
					this->match_, this->catalog_, human_player,
					*this->equipping_perm_id_, perm.instance_id))
				{
					targets.push_back(rules::Target{ rules::TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		if (this->pending_cast_.active && this->pending_cast_.awaiting_sac_perm)
		{
			std::vector<rules::Target> targets;
			for (const rules::Permanent& perm : this->match_.battlefield)
			{
				if (perm.controller != human_player) continue;
				const rules::CardDef* pdef = this->catalog_.find(perm.card_id);
				if (pdef != nullptr && pdef->type == rules::CardType::creature)
				{
					targets.push_back(rules::Target{ rules::TargetKind::permanent, perm.instance_id });
				}
			}
			return targets;
		}
		if (this->pending_cast_.active && this->pending_cast_.awaiting_target)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def != nullptr)
			{
				if (!def->modal_options.empty() &&
					this->pending_cast_.chosen_mode >= 0 &&
					static_cast<std::size_t>(this->pending_cast_.chosen_mode) < def->modal_options.size())
				{
					return rules::legal_targets_for_mode(
						this->match_, this->catalog_, human_player,
						*def, this->pending_cast_.chosen_mode);
				}
				if (this->pending_cast_.primary_target.kind != rules::TargetKind::none &&
					rules::spell_requires_secondary_target(*def))
				{
					return rules::legal_secondary_targets_for_card(
						this->match_, this->catalog_, human_player,
						*def, this->pending_cast_.primary_target);
				}
				return rules::legal_targets_for_card(
					this->match_, this->catalog_, human_player, *def);
			}
		}
		if (this->targeting_hand_index_.has_value())
		{
			const auto& hand = this->match_.players[human_player].hand;
			if (*this->targeting_hand_index_ < hand.size())
			{
				const rules::CardDef* def = this->catalog_.find(hand[*this->targeting_hand_index_]);
				if (def != nullptr)
				{
					if (this->pending_primary_target_.has_value() &&
						rules::spell_requires_secondary_target(*def))
					{
						return rules::legal_secondary_targets_for_card(
							this->match_, this->catalog_, human_player,
							*def, *this->pending_primary_target_);
					}
					return rules::legal_targets_for_card(
						this->match_, this->catalog_, human_player, *def);
				}
			}
		}
		if (this->drag_kind_ == DragKind::hand_card &&
			!this->targeting_hand_index_.has_value() &&
			!this->pending_cast_.active)
		{
			const auto& hand = this->match_.players[human_player].hand;
			if (this->drag_hand_index_ < hand.size())
			{
				const rules::CardDef* def = this->catalog_.find(hand[this->drag_hand_index_]);
				if (def != nullptr)
				{
					return rules::legal_targets_for_card(
						this->match_, this->catalog_, human_player, *def);
				}
			}
		}
		return {};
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
		const int n = static_cast<int>(hand.size());
		if (n <= 0)
		{
			return items;
		}
		constexpr float card_w = 48.0f;
		constexpr float card_h = 92.0f;
		constexpr float max_span = 276.0f;
		const float step = (n <= 5)
			? (card_w + 5.0f)
			: std::max(16.0f, std::floor((max_span - card_w) / static_cast<float>(n - 1)));
		const float total_w = card_w + static_cast<float>(n - 1) * step;
		const float base_x = std::floor((logical_width - total_w) * 0.5f);

		items.reserve(hand.size());
		for (int i = 0; i < n; ++i)
		{
			const std::size_t hand_idx = static_cast<std::size_t>(i);
			const bool is_selected = this->selected_hand_index_.has_value() &&
				*this->selected_hand_index_ == hand_idx;
			float arch_y = 0.0f;
			if (n >= 4)
			{
				const float t = (2.0f * static_cast<float>(i) / static_cast<float>(n - 1)) - 1.0f;
				arch_y = std::round(t * t * 5.0f);
			}
			const float hand_eh = std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
			const float y = (is_selected ? 322.0f : (342.0f + arch_y)) + hand_eh;
			items.push_back(CardLayoutItem{
				hand_idx,
				labrador::RectangleF(base_x + static_cast<float>(i) * step, y, card_w, card_h),
			});
		}
		return items;
	}

	std::vector<labrador::RectangleF> DuelState::compute_slot_frames(float y) const
	{
		const int max_slots = std::max(1, this->match_.max_creature_slots);
		float tile_w = 62.0f;
		float gap = 6.0f;
		if (max_slots <= 3)
		{
			tile_w = 76.0f;
			gap = 8.0f;
		}
		else if (max_slots == 4)
		{
			tile_w = 62.0f;
			gap = 6.0f;
		}
		else if (max_slots == 5)
		{
			tile_w = 52.0f;
			gap = 4.0f;
		}
		else
		{
			gap = 3.0f;
			tile_w = std::max(
				28.0f,
				std::floor((276.0f - static_cast<float>(max_slots - 1) * gap) /
					static_cast<float>(max_slots)));
		}
		constexpr float tile_h = 62.0f;
		const float total_w =
			static_cast<float>(max_slots) * tile_w +
			static_cast<float>(max_slots - 1) * gap;
		const float base_x = std::floor((logical_width - total_w) * 0.5f);

		std::vector<labrador::RectangleF> frames;
		frames.reserve(static_cast<std::size_t>(max_slots));
		for (int i = 0; i < max_slots; ++i)
		{
			frames.emplace_back(
				base_x + static_cast<float>(i) * (tile_w + gap),
				y,
				tile_w,
				tile_h);
		}
		return frames;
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

	bool DuelState::tokens_have_mixed_state(const std::vector<int>& ids) const
	{
		if (ids.size() <= 1)
		{
			return false;
		}
		const rules::Permanent* first = rules::find_permanent(this->match_, ids.front());
		if (first == nullptr)
		{
			return false;
		}
		auto is_blocking = [this](int perm_id) noexcept
		{
			for (const auto& b : this->match_.combat.blocks)
			{
				if (b.blocker_id == perm_id) return true;
			}
			for (const auto& b : this->pending_blocks_)
			{
				if (b.blocker_id == perm_id) return true;
			}
			return false;
		};
		const bool first_atk = contains_id(this->match_.combat.attackers, first->instance_id);
		const bool first_blk = is_blocking(first->instance_id);

		for (std::size_t i = 1; i < ids.size(); ++i)
		{
			const rules::Permanent* p = rules::find_permanent(this->match_, ids[i]);
			if (p == nullptr)
			{
				continue;
			}
			if (p->tapped != first->tapped ||
				p->summoning_sick != first->summoning_sick ||
				p->damage != first->damage ||
				p->plus_one_counters != first->plus_one_counters ||
				p->temp_power != first->temp_power ||
				p->temp_toughness != first->temp_toughness ||
				p->dealt_deathtouch_damage != first->dealt_deathtouch_damage ||
				contains_id(this->match_.combat.attackers, p->instance_id) != first_atk ||
				is_blocking(p->instance_id) != first_blk)
			{
				return true;
			}
		}
		return false;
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

	int DuelState::active_ward_cost_for_target(const rules::Target& target) const noexcept
	{
		if (target.kind != rules::TargetKind::permanent)
		{
			return 0;
		}
		const rules::Permanent* perm = rules::find_permanent(this->match_, target.id);
		if (perm == nullptr || perm->controller == human_player)
		{
			return 0;
		}
		return rules::effective_ward_cost(this->match_, *perm, this->catalog_);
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

	std::vector<int> DuelState::current_auto_tap_preview() const
	{
		if (this->pending_cast_.active && this->pending_cast_.awaiting_x)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def != nullptr)
			{
				rules::ManaCost preview_cost =
					(this->pending_cast_.from_graveyard && def->flashback_cost.has_value())
						? *def->flashback_cost
						: def->cost;
				preview_cost.generic += std::max(0, this->pending_cast_.chosen_x);
				const auto plan = rules::plan_auto_tap(
					this->match_, this->catalog_, human_player, preview_cost);
				return plan.has_value() ? *plan : std::vector<int>{};
			}
		}
		if (this->pending_cast_.active && this->pending_cast_.from_graveyard)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def != nullptr && def->flashback_cost.has_value())
			{
				rules::ManaCost preview_cost = *def->flashback_cost;
				preview_cost.generic += std::max(0, this->pending_cast_.chosen_x);
				const auto plan = rules::plan_auto_tap(
					this->match_, this->catalog_, human_player, preview_cost);
				return plan.has_value() ? *plan : std::vector<int>{};
			}
		}
		const std::optional<std::size_t> hand_idx = this->targeting_hand_index_.has_value()
			? this->targeting_hand_index_
			: this->selected_hand_index_;
		if (!hand_idx.has_value())
		{
			return {};
		}
		const auto& hand = this->match_.players[human_player].hand;
		if (*hand_idx >= hand.size())
		{
			return {};
		}
		const rules::CardDef* def = this->catalog_.find(hand[*hand_idx]);
		if (def == nullptr || def->type == rules::CardType::land)
		{
			return {};
		}
		if (!rules::can_cast_card(this->match_, this->catalog_, human_player, *hand_idx))
		{
			return {};
		}

		rules::ManaCost preview_cost = def->cost;
		if (rules::spell_requires_secondary_target(*def))
		{
			if (this->pending_primary_target_.has_value())
			{
				const auto sec_targets = rules::legal_secondary_targets_for_card(
					this->match_, this->catalog_, human_player, *def, *this->pending_primary_target_);
				int best_total = 1000000;
				for (const rules::Target& t2 : sec_targets)
				{
					const rules::ManaCost c = rules::effective_cast_cost(
						this->match_, this->catalog_, human_player, *def,
						*this->pending_primary_target_, t2);
					if (rules::plan_auto_tap(this->match_, this->catalog_, human_player, c).has_value() &&
						c.total() < best_total)
					{
						best_total = c.total();
						preview_cost = c;
					}
				}
			}
		}
		else
		{
			const auto legal = rules::legal_targets_for_card(
				this->match_, this->catalog_, human_player, *def);
			if (!legal.empty())
			{
				int best_total = 1000000;
				for (const rules::Target& t : legal)
				{
					const rules::ManaCost c = rules::effective_cast_cost(
						this->match_, this->catalog_, human_player, *def, t);
					if (rules::plan_auto_tap(this->match_, this->catalog_, human_player, c).has_value() &&
						c.total() < best_total)
					{
						best_total = c.total();
						preview_cost = c;
					}
				}
			}
		}

		const auto plan = rules::plan_auto_tap(this->match_, this->catalog_, human_player, preview_cost);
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
			if (def != nullptr && def->type == rules::CardType::land)
			{
				for (const rules::ManaColor mc : rules::card_mana_colors(*def))
				{
					const std::size_t idx = rules::color_index(mc);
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
		}

		std::vector<LandBadgeLayout> badges;
		const float badge_w = (controller == human_player) ? 34.0f : 24.0f;
		const float badge_h = (controller == human_player) ? 26.0f : 17.0f;
		const float gap = (controller == human_player) ? 3.0f : 1.0f;
		float x = (controller == human_player) ? 6.0f : 156.0f;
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
			x += badge_w + gap;
		}
		return badges;
	}

	std::string DuelState::primary_button_label() const
	{
		if (rules::match_over(this->match_)) return "DONE";
		if (this->human_needs_trigger_target()) return "TARGET";
		if (this->pending_cast_.active ||
			this->targeting_hand_index_.has_value() ||
			this->equipping_perm_id_.has_value())
		{
			return "CANCEL";
		}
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
		if (this->pending_cast_.active ||
			this->targeting_hand_index_.has_value() ||
			this->equipping_perm_id_.has_value())
		{
			return true;
		}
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

	const rules::CardDef* DuelState::pending_cast_card_def() const noexcept
	{
		if (!this->pending_cast_.active)
		{
			return nullptr;
		}
		const auto& zone = this->pending_cast_.from_graveyard
			? this->match_.players[human_player].graveyard
			: this->match_.players[human_player].hand;
		if (this->pending_cast_.zone_index >= zone.size())
		{
			return nullptr;
		}
		return this->catalog_.find(zone[this->pending_cast_.zone_index]);
	}

	std::vector<rules::SpellEffect> DuelState::pending_cast_effects(
		const rules::CardDef& def) const
	{
		if (!def.modal_options.empty() &&
			this->pending_cast_.chosen_mode >= 0 &&
			static_cast<std::size_t>(this->pending_cast_.chosen_mode) < def.modal_options.size())
		{
			const rules::ModalOption& opt =
				def.modal_options[static_cast<std::size_t>(this->pending_cast_.chosen_mode)];
			return rules::resolved_effects(opt.effect, opt.effects);
		}
		return rules::resolved_effects(def.effect, def.effects);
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

	void DuelState::cancel_pending_cast(std::string_view toast_msg)
	{
		this->pending_cast_ = {};
		this->targeting_hand_index_.reset();
		this->pending_primary_target_.reset();
		this->counter_target_mode_ = false;
		this->session_->audio.play_sfx(SfxId::ui_back);
		if (!toast_msg.empty())
		{
			this->show_toast(std::string(toast_msg));
		}
	}

	void DuelState::begin_cast_from_hand(std::size_t hand_index)
	{
		this->pending_cast_ = {};
		this->pending_cast_.active = true;
		this->pending_cast_.from_graveyard = false;
		this->pending_cast_.zone_index = hand_index;
		this->targeting_hand_index_.reset();
		this->pending_primary_target_.reset();
		this->counter_target_mode_ = false;
		this->advance_pending_cast();
	}

	void DuelState::begin_flashback_from_graveyard(std::size_t gy_index)
	{
		if (!rules::can_cast_flashback(this->match_, this->catalog_, human_player, gy_index))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't flashback now");
			return;
		}
		this->show_graveyard_modal_ = false;
		this->selected_hand_index_.reset();
		this->pending_cast_ = {};
		this->pending_cast_.active = true;
		this->pending_cast_.from_graveyard = true;
		this->pending_cast_.zone_index = gy_index;
		this->targeting_hand_index_.reset();
		this->pending_primary_target_.reset();
		this->counter_target_mode_ = false;
		this->advance_pending_cast();
	}

	void DuelState::advance_pending_cast()
	{
		const rules::CardDef* def = this->pending_cast_card_def();
		if (def == nullptr)
		{
			this->cancel_pending_cast();
			return;
		}

		// Reset step flags before choosing the next required step.
		this->pending_cast_.awaiting_mode = false;
		this->pending_cast_.awaiting_x = false;
		this->pending_cast_.awaiting_sac_perm = false;
		this->pending_cast_.awaiting_discard_hand = false;
		this->pending_cast_.awaiting_target = false;

		// Step 1: Modal ("Choose One") picker.
		if (!def->modal_options.empty() && this->pending_cast_.chosen_mode < 0)
		{
			this->pending_cast_.awaiting_mode = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		// Step 2: X-cost stepper modal.
		if (def->has_x_cost && !this->pending_cast_.x_confirmed)
		{
			this->pending_cast_.max_x = rules::max_affordable_x(
				this->match_, this->catalog_, human_player,
				this->pending_cast_.zone_index, rules::Target{},
				this->pending_cast_.from_graveyard);
			this->pending_cast_.chosen_x = std::clamp(
				this->pending_cast_.chosen_x, 0, this->pending_cast_.max_x);
			this->pending_cast_.awaiting_x = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		// Step 3: Additional Cost (creature sacrifice or hand discard) pre-stack picker.
		if (def->additional_cost.kind == rules::AdditionalCostKind::sacrifice_creature &&
			this->pending_cast_.additional_cost_perm_id == 0)
		{
			bool has_creature = false;
			for (const rules::Permanent& perm : this->match_.battlefield)
			{
				if (perm.controller != human_player) continue;
				const rules::CardDef* pdef = this->catalog_.find(perm.card_id);
				if (pdef != nullptr && pdef->type == rules::CardType::creature)
				{
					has_creature = true;
					break;
				}
			}
			if (!has_creature)
			{
				this->cancel_pending_cast("Need a creature to sacrifice");
				return;
			}
			this->pending_cast_.awaiting_sac_perm = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Sacrifice a creature (CANCEL refunds)", 3.0f);
			return;
		}
		if (def->additional_cost.kind == rules::AdditionalCostKind::discard_card &&
			!this->pending_cast_.additional_cost_hand_index.has_value())
		{
			const auto& hand = this->match_.players[human_player].hand;
			bool has_other = false;
			for (std::size_t i = 0; i < hand.size(); ++i)
			{
				if (this->pending_cast_.from_graveyard || i != this->pending_cast_.zone_index)
				{
					has_other = true;
					break;
				}
			}
			if (!has_other)
			{
				this->cancel_pending_cast("Need another card to discard");
				return;
			}
			this->pending_cast_.awaiting_discard_hand = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Tap card in hand to discard", 3.0f);
			return;
		}

		// Step 4: Targeting.
		if (!this->pending_cast_.from_graveyard &&
			def->type == rules::CardType::enchantment && def->is_aura &&
			this->pending_cast_.primary_target.kind == rules::TargetKind::none)
		{
			this->pending_cast_.awaiting_target = true;
			this->targeting_hand_index_ = this->pending_cast_.zone_index;
			this->counter_target_mode_ = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Tap creature to enchant", 3.0f);
			return;
		}

		const std::vector<rules::SpellEffect> effs = this->pending_cast_effects(*def);
		const rules::SpellEffect* primary_eff = nullptr;
		for (const rules::SpellEffect& e : effs)
		{
			if (rules::effect_requires_target(e))
			{
				primary_eff = &e;
				break;
			}
		}
		if (primary_eff == nullptr && !effs.empty())
		{
			primary_eff = &effs.front();
		}

		if (primary_eff != nullptr &&
			this->pending_cast_.primary_target.kind == rules::TargetKind::none)
		{
			if (primary_eff->kind == rules::EffectKind::counter_spell)
			{
				this->pending_cast_.awaiting_target = true;
				if (!this->pending_cast_.from_graveyard)
				{
					this->targeting_hand_index_ = this->pending_cast_.zone_index;
				}
				this->counter_target_mode_ = true;
				this->stack_page_ = 0;
				this->show_stack_popup_ = true;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Tap a spell to counter", 3.0f);
				return;
			}

			if (primary_eff->kind == rules::EffectKind::reanimate_creature ||
				primary_eff->kind == rules::EffectKind::return_from_graveyard)
			{
				const auto legal = (!def->modal_options.empty() && this->pending_cast_.chosen_mode >= 0)
					? rules::legal_targets_for_mode(
						this->match_, this->catalog_, human_player, *def, this->pending_cast_.chosen_mode)
					: rules::legal_targets_for_card(this->match_, this->catalog_, human_player, *def);
				if (legal.empty())
				{
					this->cancel_pending_cast("No legal card in graveyard");
					return;
				}
				const auto& gy = this->match_.players[human_player].graveyard;
				rules::Target best = legal.back();
				int best_mv = -1;
				for (const rules::Target& t : legal)
				{
					if (t.kind == rules::TargetKind::graveyard_card && t.id >= 0 &&
						static_cast<std::size_t>(t.id) < gy.size())
					{
						const rules::CardDef* gdef = this->catalog_.find(gy[static_cast<std::size_t>(t.id)]);
						const int mv = gdef != nullptr ? gdef->cost.total() : 0;
						if (mv >= best_mv)
						{
							best_mv = mv;
							best = t;
						}
					}
				}
				this->pending_cast_.primary_target = best;
			}
			else if (primary_eff->kind == rules::EffectKind::destroy_support)
			{
				const auto legal = (!def->modal_options.empty() && this->pending_cast_.chosen_mode >= 0)
					? rules::legal_targets_for_mode(
						this->match_, this->catalog_, human_player, *def, this->pending_cast_.chosen_mode)
					: rules::legal_targets_for_card(this->match_, this->catalog_, human_player, *def);
				if (legal.empty())
				{
					this->cancel_pending_cast("No target support");
					return;
				}
				rules::Target best = legal.front();
				for (const rules::Target& t : legal)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, t.id);
					if (p != nullptr && p->controller == ai_player)
					{
						best = t;
						break;
					}
				}
				this->pending_cast_.primary_target = best;
			}
			else if (def->modal_options.empty() && rules::spell_requires_secondary_target(*def))
			{
				this->pending_cast_.awaiting_target = true;
				if (!this->pending_cast_.from_graveyard)
				{
					this->targeting_hand_index_ = this->pending_cast_.zone_index;
				}
				this->pending_primary_target_.reset();
				this->counter_target_mode_ = false;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Fight 1/2: tap your creature", 3.0f);
				return;
			}
			else if (rules::effect_requires_target(*primary_eff))
			{
				this->pending_cast_.awaiting_target = true;
				if (!this->pending_cast_.from_graveyard)
				{
					this->targeting_hand_index_ = this->pending_cast_.zone_index;
				}
				this->pending_primary_target_.reset();
				this->counter_target_mode_ = false;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(
					primary_eff->kind == rules::EffectKind::deal_damage &&
						primary_eff->target != rules::EffectTarget::creature &&
						primary_eff->target != rules::EffectTarget::friendly_creature
						? "Tap creature or player"
						: "Tap target creature",
					3.0f);
				return;
			}
		}

		// Step 5: All choices gathered -> commit cast!
		this->commit_pending_cast();
	}

	void DuelState::commit_pending_cast()
	{
		const rules::CardDef* def = this->pending_cast_card_def();
		if (def == nullptr)
		{
			this->cancel_pending_cast();
			return;
		}
		const std::string card_name = def->name;
		const bool from_gy = this->pending_cast_.from_graveyard;
		rules::CastOptions opts;
		opts.target = this->pending_cast_.primary_target;
		opts.secondary_target = this->pending_cast_.secondary_target;
		opts.chosen_x = this->pending_cast_.chosen_x;
		opts.chosen_mode = this->pending_cast_.chosen_mode;
		opts.additional_cost_perm_id = this->pending_cast_.additional_cost_perm_id;
		opts.additional_cost_hand_index = this->pending_cast_.additional_cost_hand_index;

		const bool ok = from_gy
			? rules::cast_flashback(
				this->match_, this->catalog_, human_player, this->pending_cast_.zone_index, opts)
			: rules::cast_spell(
				this->match_, this->catalog_, human_player, this->pending_cast_.zone_index, opts);

		if (ok)
		{
			this->session_->audio.play_sfx(from_gy ? SfxId::flashback_echo : SfxId::spell_cast);
			if (opts.target.kind == rules::TargetKind::permanent)
			{
				upsert_anim(this->perm_flashes_, opts.target.id, hit_flash_duration);
			}
			this->show_toast((from_gy ? "Flashback " : "Cast ") + card_name);
			this->pending_cast_ = {};
			this->targeting_hand_index_.reset();
			this->pending_primary_target_.reset();
			this->counter_target_mode_ = false;
			this->selected_hand_index_.reset();
			this->show_stack_popup_ = false;
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->checkpoint_resume_state();
		}
		else
		{
			this->cancel_pending_cast("Can't pay cost");
		}
	}

	void DuelState::handle_modal_picker_tap(const labrador::Vector2F& pos)
	{
		const rules::CardDef* def = this->pending_cast_card_def();
		if (def == nullptr || def->modal_options.empty())
		{
			this->cancel_pending_cast();
			return;
		}
		if (contains(modal_cancel_btn, pos) || !contains(modal_frame_rect, pos))
		{
			this->cancel_pending_cast("Cast cancelled");
			return;
		}
		const int count = static_cast<int>(def->modal_options.size());
		for (int i = 0; i < count; ++i)
		{
			if (contains(modal_option_rect(i, count), pos))
			{
				if (rules::legal_targets_for_mode(
					this->match_, this->catalog_, human_player, *def, i).empty())
				{
					const auto effs = rules::resolved_effects(
						def->modal_options[static_cast<std::size_t>(i)].effect,
						def->modal_options[static_cast<std::size_t>(i)].effects);
					bool needs_tgt = false;
					for (const auto& e : effs)
					{
						if (rules::effect_requires_target(e)) needs_tgt = true;
					}
					if (needs_tgt)
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("No legal target for mode");
						return;
					}
				}
				this->pending_cast_.chosen_mode = i;
				this->pending_cast_.awaiting_mode = false;
				this->session_->audio.play_sfx(SfxId::modal_select);
				this->advance_pending_cast();
				return;
			}
		}
	}

	void DuelState::handle_x_stepper_tap(const labrador::Vector2F& pos)
	{
		if (contains(x_cancel_btn, pos) || !contains(x_frame_rect, pos))
		{
			this->cancel_pending_cast("Cast cancelled");
			return;
		}
		if (contains(x_minus_btn, pos))
		{
			this->pending_cast_.chosen_x = std::max(0, this->pending_cast_.chosen_x - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(x_plus_btn, pos))
		{
			this->pending_cast_.chosen_x =
				std::min(this->pending_cast_.max_x, this->pending_cast_.chosen_x + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(x_max_btn, pos))
		{
			this->pending_cast_.chosen_x = this->pending_cast_.max_x;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(x_cast_btn, pos))
		{
			this->pending_cast_.x_confirmed = true;
			this->pending_cast_.awaiting_x = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->advance_pending_cast();
		}
	}

	void DuelState::handle_additional_cost_sac_tap(const labrador::Vector2F& pos)
	{
		const auto plr_slots = this->compute_board_slots(human_player, plr_creature_y);
		for (const BoardSlotItem& slot : plr_slots)
		{
			if (!contains(slot.rect, pos) || slot.instance_ids.empty())
			{
				continue;
			}
			this->pending_cast_.additional_cost_perm_id = slot.instance_ids.front();
			this->pending_cast_.awaiting_sac_perm = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->advance_pending_cast();
			return;
		}
		this->cancel_pending_cast("Cast cancelled");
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
			if (!this->pending_cast_.from_graveyard &&
				it->hand_index == this->pending_cast_.zone_index)
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Pick a different card");
				return;
			}
			this->pending_cast_.additional_cost_hand_index = it->hand_index;
			this->pending_cast_.awaiting_discard_hand = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->advance_pending_cast();
			return;
		}
		this->cancel_pending_cast("Cast cancelled");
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

		// Route v3.0 cards cleanly through the unified pre-stack cast pipeline.
		const bool uses_v3_pipeline =
			!def->modal_options.empty() ||
			def->has_x_cost ||
			def->additional_cost.kind != rules::AdditionalCostKind::none;
		if (uses_v3_pipeline)
		{
			this->begin_cast_from_hand(hand_index);
			return;
		}

		if (def->type == rules::CardType::enchantment && def->is_aura)
		{
			this->targeting_hand_index_ = hand_index;
			this->counter_target_mode_ = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Tap creature to enchant", 3.0f);
			return;
		}

		const auto primary_eff_for = [](const rules::CardDef& d) noexcept -> const rules::SpellEffect&
		{
			for (const rules::SpellEffect& e : d.effects)
			{
				if (rules::effect_requires_target(e))
				{
					return e;
				}
			}
			return d.effects.empty() ? d.effect : d.effects.front();
		};
		const rules::SpellEffect& primary_eff = primary_eff_for(*def);

		if (primary_eff.kind == rules::EffectKind::counter_spell)
		{
			this->targeting_hand_index_ = hand_index;
			this->counter_target_mode_ = true;
			this->stack_page_ = 0;
			this->show_stack_popup_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Tap a spell to counter", 3.0f);
			return;
		}

		if (primary_eff.kind == rules::EffectKind::reanimate_creature ||
			primary_eff.kind == rules::EffectKind::return_from_graveyard)
		{
			const auto legal = rules::legal_targets_for_card(this->match_, this->catalog_, human_player, *def);
			if (!legal.empty())
			{
				// Choose highest-cost legal card cleanly if not opening a separate picker.
				const auto& gy = this->match_.players[human_player].graveyard;
				rules::Target best = legal.back();
				int best_mv = -1;
				for (const rules::Target& t : legal)
				{
					if (t.kind == rules::TargetKind::graveyard_card && t.id >= 0 &&
						static_cast<std::size_t>(t.id) < gy.size())
					{
						const rules::CardDef* gdef = this->catalog_.find(gy[static_cast<std::size_t>(t.id)]);
						const int mv = gdef != nullptr ? gdef->cost.total() : 0;
						if (mv >= best_mv)
						{
							best_mv = mv;
							best = t;
						}
					}
				}
				if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_index, best))
				{
					this->session_->audio.play_sfx(SfxId::spell_cast);
					this->show_toast("Cast " + def->name);
					this->selected_hand_index_.reset();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->checkpoint_resume_state();
				}
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("No legal card in graveyard");
			}
			return;
		}

		if (primary_eff.kind == rules::EffectKind::destroy_support)
		{
			const auto legal = rules::legal_targets_for_card(this->match_, this->catalog_, human_player, *def);
			if (!legal.empty())
			{
				rules::Target best = legal.front();
				for (const rules::Target& t : legal)
				{
					const rules::Permanent* p = rules::find_permanent(this->match_, t.id);
					if (p != nullptr && p->controller == ai_player)
					{
						best = t;
						break;
					}
				}
				if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_index, best))
				{
					this->session_->audio.play_sfx(SfxId::exile_whoosh);
					this->show_toast("Cast " + def->name);
					this->selected_hand_index_.reset();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->checkpoint_resume_state();
				}
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("No target support");
			}
			return;
		}

		if (rules::spell_requires_secondary_target(*def))
		{
			this->targeting_hand_index_ = hand_index;
			this->pending_primary_target_.reset();
			this->counter_target_mode_ = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Fight 1/2: tap your creature", 3.0f);
			return;
		}

		if (rules::effect_requires_target(primary_eff))
		{
			this->targeting_hand_index_ = hand_index;
			this->pending_primary_target_.reset();
			this->counter_target_mode_ = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(
				primary_eff.kind == rules::EffectKind::deal_damage &&
					primary_eff.target != rules::EffectTarget::creature &&
					primary_eff.target != rules::EffectTarget::friendly_creature
					? "Tap creature or player"
					: "Tap target creature",
				3.0f);
			return;
		}

		if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_index, rules::Target{}))
		{
			this->session_->audio.play_sfx(SfxId::spell_cast);
			this->show_toast("Cast " + def->name);
			this->selected_hand_index_.reset();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->checkpoint_resume_state();
		}
	}

	void DuelState::trigger_primary_action()
	{
		if (this->human_needs_trigger_target())
		{
			return;
		}
		if (this->activating_ability_.has_value())
		{
			this->activating_ability_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Ability cancelled");
			return;
		}
		if (this->equipping_perm_id_.has_value())
		{
			this->equipping_perm_id_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Equip cancelled");
			return;
		}
		if (this->pending_cast_.active && this->pending_cast_.awaiting_target &&
			!this->targeting_hand_index_.has_value())
		{
			this->cancel_pending_cast("Targeting cancelled");
			return;
		}
		if (this->pending_cast_.active &&
			(this->pending_cast_.awaiting_sac_perm ||
				this->pending_cast_.awaiting_discard_hand))
		{
			this->cancel_pending_cast("Cast cancelled");
			return;
		}
		if (this->targeting_hand_index_.has_value())
		{
			this->pending_cast_ = {};
			this->targeting_hand_index_.reset();
			this->pending_primary_target_.reset();
			this->counter_target_mode_ = false;
			this->show_stack_popup_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Targeting cancelled");
			return;
		}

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

	void DuelState::handle_trigger_target_tap(const labrador::Vector2F& pos)
	{
		if (!this->human_needs_trigger_target())
		{
			return;
		}
		const std::vector<rules::Target> legal = this->current_legal_targets();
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
			const BoardSlotItem* hit_slot = nullptr;
			const auto opp_slots = this->compute_board_slots(ai_player, opp_creature_y);
			for (const BoardSlotItem& slot : opp_slots)
			{
				if (contains(slot.rect, pos))
				{
					hit_slot = &slot;
					break;
				}
			}
			const auto plr_slots = this->compute_board_slots(human_player, plr_creature_y);
			if (hit_slot == nullptr)
			{
				for (const BoardSlotItem& slot : plr_slots)
				{
					if (contains(slot.rect, pos))
					{
						hit_slot = &slot;
						break;
					}
				}
			}
			if (hit_slot != nullptr)
			{
				std::vector<int> legal_ids;
				for (const int id : hit_slot->instance_ids)
				{
					if (contains_target(legal, rules::Target{ rules::TargetKind::permanent, id }))
					{
						legal_ids.push_back(id);
					}
				}
				if (legal_ids.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Invalid trigger target");
					return;
				}
				if (hit_slot->is_token_stack &&
					legal_ids.size() > 1 &&
					this->tokens_have_mixed_state(legal_ids))
				{
					this->open_stack_picker(
						StackPickerMode::trigger_target, hit_slot->card_id, std::move(legal_ids));
					return;
				}
				chosen = rules::Target{ rules::TargetKind::permanent, legal_ids.front() };
			}
		}

		if (chosen.kind == rules::TargetKind::none)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Tap a highlighted target");
			return;
		}

		if (!rules::choose_trigger_target(this->match_, this->catalog_, human_player, chosen))
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Invalid trigger target");
			return;
		}

		if (chosen.kind == rules::TargetKind::permanent)
		{
			upsert_anim(this->perm_flashes_, chosen.id, hit_flash_duration);
		}
		this->show_toast("Trigger queued");
		this->ai_timer_ = this->current_ai_step_delay();
		this->auto_pass_timer_ = this->current_auto_pass_delay();
		this->checkpoint_resume_state();
		this->check_match_finished();
	}

	void DuelState::handle_target_tap(const labrador::Vector2F& pos)
	{
		if (this->pending_cast_.active && this->pending_cast_.awaiting_target)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def == nullptr)
			{
				this->cancel_pending_cast();
				return;
			}
			const bool is_modal = !def->modal_options.empty() && this->pending_cast_.chosen_mode >= 0;
			const bool needs_second = !is_modal && rules::spell_requires_secondary_target(*def);
			const bool picking_second = needs_second &&
				this->pending_cast_.primary_target.kind != rules::TargetKind::none;

			const std::vector<rules::Target> legal = is_modal
				? rules::legal_targets_for_mode(
					this->match_, this->catalog_, human_player, *def, this->pending_cast_.chosen_mode)
				: (picking_second
					? rules::legal_secondary_targets_for_card(
						this->match_, this->catalog_, human_player, *def,
						this->pending_cast_.primary_target)
					: rules::legal_targets_for_card(
						this->match_, this->catalog_, human_player, *def));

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
				const BoardSlotItem* hit_slot = nullptr;
				for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, opp_creature_y))
				{
					if (contains(slot.rect, pos)) { hit_slot = &slot; break; }
				}
				if (hit_slot == nullptr)
				{
					for (const BoardSlotItem& slot : this->compute_board_slots(human_player, plr_creature_y))
					{
						if (contains(slot.rect, pos)) { hit_slot = &slot; break; }
					}
				}
				if (hit_slot != nullptr)
				{
					for (const int id : hit_slot->instance_ids)
					{
						const rules::Target cand{ rules::TargetKind::permanent, id };
						if (contains_target(legal, cand))
						{
							chosen = cand;
							break;
						}
					}
					if (chosen.kind == rules::TargetKind::none)
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast(picking_second ? "Pick an enemy creature" : "Invalid target");
						return;
					}
				}
			}
			if (chosen.kind == rules::TargetKind::none)
			{
				this->cancel_pending_cast("Targeting cancelled");
				return;
			}
			if (!contains_target(legal, chosen))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Invalid target");
				return;
			}
			if (needs_second && !picking_second)
			{
				this->pending_cast_.primary_target = chosen;
				this->pending_primary_target_ = chosen;
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast("Fight 2/2: tap enemy creature", 3.0f);
				return;
			}
			if (picking_second)
			{
				this->pending_cast_.secondary_target = chosen;
			}
			else
			{
				this->pending_cast_.primary_target = chosen;
			}
			this->pending_cast_.awaiting_target = false;
			this->commit_pending_cast();
			return;
		}
		if (!this->targeting_hand_index_.has_value())
		{
			return;
		}
		const std::size_t hand_idx = *this->targeting_hand_index_;
		const auto& hand = this->match_.players[human_player].hand;
		if (hand_idx >= hand.size())
		{
			this->targeting_hand_index_.reset();
			this->pending_primary_target_.reset();
			return;
		}
		const rules::CardDef* def = this->catalog_.find(hand[hand_idx]);
		if (def == nullptr)
		{
			this->targeting_hand_index_.reset();
			this->pending_primary_target_.reset();
			return;
		}

		const bool needs_second = rules::spell_requires_secondary_target(*def);
		const bool picking_second = needs_second && this->pending_primary_target_.has_value();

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
			const BoardSlotItem* hit_slot = nullptr;
			const auto opp_slots = this->compute_board_slots(ai_player, opp_creature_y);
			for (const BoardSlotItem& slot : opp_slots)
			{
				if (contains(slot.rect, pos))
				{
					hit_slot = &slot;
					break;
				}
			}
			const auto plr_slots = this->compute_board_slots(human_player, plr_creature_y);
			if (hit_slot == nullptr)
			{
				for (const BoardSlotItem& slot : plr_slots)
				{
					if (contains(slot.rect, pos))
					{
						hit_slot = &slot;
						break;
					}
				}
			}
			if (hit_slot != nullptr)
			{
				std::vector<int> legal_ids;
				for (const int id : hit_slot->instance_ids)
				{
					const rules::Target candidate{ rules::TargetKind::permanent, id };
					const bool ok = picking_second
						? rules::is_valid_secondary_target(
							this->match_, this->catalog_, human_player, *def,
							*this->pending_primary_target_, candidate)
						: rules::is_valid_target(
							this->match_, this->catalog_, human_player, *def, candidate);
					if (ok)
					{
						legal_ids.push_back(id);
					}
				}
				if (legal_ids.empty())
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast(picking_second ? "Pick an enemy creature" : "Invalid target");
					return;
				}
				if (hit_slot->is_token_stack &&
					legal_ids.size() > 1 &&
					this->tokens_have_mixed_state(legal_ids))
				{
					this->open_stack_picker(
						StackPickerMode::spell_target, hit_slot->card_id, std::move(legal_ids));
					return;
				}
				chosen = rules::Target{ rules::TargetKind::permanent, legal_ids.front() };
			}
		}

		if (chosen.kind == rules::TargetKind::none)
		{
			this->targeting_hand_index_.reset();
			this->pending_primary_target_.reset();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Targeting cancelled");
			return;
		}

		if (needs_second && !picking_second)
		{
			if (!rules::is_valid_target(this->match_, this->catalog_, human_player, *def, chosen))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Pick your creature first");
				return;
			}
			this->pending_primary_target_ = chosen;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast("Fight 2/2: tap enemy creature", 3.0f);
			return;
		}

		const rules::Target primary = picking_second ? *this->pending_primary_target_ : chosen;
		const rules::Target secondary = picking_second ? chosen : rules::Target{};
		const bool valid = picking_second
			? rules::is_valid_secondary_target(
				this->match_, this->catalog_, human_player, *def, primary, secondary)
			: rules::is_valid_target(
				this->match_, this->catalog_, human_player, *def, primary);
		if (!valid)
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Invalid target");
			return;
		}

		const rules::ManaCost total_cost = rules::effective_cast_cost(
			this->match_, this->catalog_, human_player, *def, primary, secondary);
		const int ward_tax = this->active_ward_cost_for_target(picking_second ? secondary : primary);
		if (ward_tax > 0 &&
			!rules::plan_auto_tap(this->match_, this->catalog_, human_player, total_cost).has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Need +" + std::to_string(ward_tax) + " mana for Ward");
			return;
		}

		if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_idx, primary, secondary))
		{
			this->session_->audio.play_sfx(SfxId::spell_cast);
			this->show_toast("Cast " + def->name);
			if (chosen.kind == rules::TargetKind::permanent)
			{
				upsert_anim(this->perm_flashes_, chosen.id, hit_flash_duration);
			}
			this->targeting_hand_index_.reset();
			this->pending_primary_target_.reset();
			this->selected_hand_index_.reset();
			this->auto_pass_timer_ = this->current_auto_pass_delay();
			this->checkpoint_resume_state();
		}
		else
		{
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_toast("Can't pay cost");
		}
	}

	void DuelState::handle_equip_target_tap(const labrador::Vector2F& pos)
	{
		if (!this->equipping_perm_id_.has_value())
		{
			return;
		}
		const int equip_id = *this->equipping_perm_id_;
		const auto plr_slots = this->compute_board_slots(human_player, plr_creature_y);
		for (const BoardSlotItem& slot : plr_slots)
		{
			if (!contains(slot.rect, pos))
			{
				continue;
			}
			std::vector<int> legal_ids;
			for (const int id : slot.instance_ids)
			{
				if (rules::can_activate_equip(this->match_, this->catalog_, human_player, equip_id, id))
				{
					legal_ids.push_back(id);
				}
			}
			if (legal_ids.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Cannot equip there");
				return;
			}
			if (slot.is_token_stack &&
				legal_ids.size() > 1 &&
				this->tokens_have_mixed_state(legal_ids))
			{
				this->open_stack_picker(
					StackPickerMode::equip_target, slot.card_id, std::move(legal_ids));
				return;
			}
			if (rules::activate_equip(this->match_, this->catalog_, human_player, equip_id, legal_ids.front()))
			{
				this->session_->audio.play_sfx(SfxId::spell_cast);
				upsert_anim(this->perm_flashes_, legal_ids.front(), hit_flash_duration);
				this->show_toast("Equipping...");
				this->equipping_perm_id_.reset();
				this->auto_pass_timer_ = this->current_auto_pass_delay();
				this->checkpoint_resume_state();
			}
			else
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Cannot equip now");
			}
			return;
		}

		this->equipping_perm_id_.reset();
		this->session_->audio.play_sfx(SfxId::ui_back);
		this->show_toast("Equip cancelled");
	}

	void DuelState::handle_board_tap(const labrador::Vector2F& pos)
	{
		// Undo manual land taps.
		if (!this->match_.players[human_player].manual_tapped_lands.empty() &&
			contains(undo_tap_rect, pos))
		{
			if (rules::undo_last_land_tap(this->match_, this->catalog_, human_player))
			{
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Untapped land");
			}
			return;
		}

		// Manual land badge tapping (prefer single-color lands before dual lands).
		for (const LandBadgeLayout& badge : this->compute_land_badges(human_player, 250.0f))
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
		for (const BoardSlotItem& slot : this->compute_board_slots(human_player, plr_creature_y))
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
		for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, opp_creature_y))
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
		if (this->selected_hand_index_.has_value())
		{
			for (const CardLayoutItem& item : layout)
			{
				if (item.hand_index == *this->selected_hand_index_ && contains(item.rect, pos))
				{
					hit_index = item.hand_index;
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
			this->selected_hand_index_ = *hit_index;
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
	}

	void DuelState::handle_long_press(const labrador::Vector2F& pos)
	{
		const std::vector<CardLayoutItem> hand_layout = this->compute_hand_layout();
		if (this->selected_hand_index_.has_value())
		{
			for (const CardLayoutItem& item : hand_layout)
			{
				if (item.hand_index == *this->selected_hand_index_ && contains(item.rect, pos))
				{
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->open_inspector(this->match_.players[human_player].hand[item.hand_index]);
					return;
				}
			}
		}
		for (auto it = hand_layout.rbegin(); it != hand_layout.rend(); ++it)
		{
			if (contains(it->rect, pos))
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(this->match_.players[human_player].hand[it->hand_index]);
				return;
			}
		}
		for (const BoardSlotItem& slot : this->compute_board_slots(human_player, plr_creature_y))
		{
			if (contains(slot.rect, pos) && !slot.instance_ids.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return;
			}
		}
		for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, opp_creature_y))
		{
			if (contains(slot.rect, pos) && !slot.instance_ids.empty())
			{
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->open_inspector(
					slot.card_id,
					this->representative_perm_id(slot),
					slot.is_token_stack ? this->format_token_stack_summary(slot) : std::string{});
				return;
			}
		}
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
		const float row_y = (controller == human_player) ? plr_creature_y : opp_creature_y;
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
		const auto& hand = this->match_.players[human_player].hand;
		if (hand_index >= hand.size())
		{
			return false;
		}
		const rules::CardDef* def = this->catalog_.find(hand[hand_index]);
		if (def == nullptr || def->type == rules::CardType::land)
		{
			return false;
		}
		if (!rules::can_cast_card(this->match_, this->catalog_, human_player, hand_index))
		{
			return false;
		}
		const bool uses_v3_pipeline =
			!def->modal_options.empty() ||
			def->has_x_cost ||
			def->additional_cost.kind != rules::AdditionalCostKind::none;
		if (uses_v3_pipeline)
		{
			return false;
		}
		if (def->type == rules::CardType::enchantment && def->is_aura)
		{
			return true;
		}
		const rules::SpellEffect* primary_eff = def->effects.empty() ? &def->effect : &def->effects.front();
		for (const rules::SpellEffect& e : def->effects)
		{
			if (rules::effect_requires_target(e))
			{
				primary_eff = &e;
				break;
			}
		}
		if (primary_eff->kind == rules::EffectKind::counter_spell ||
			primary_eff->kind == rules::EffectKind::reanimate_creature ||
			primary_eff->kind == rules::EffectKind::return_from_graveyard ||
			primary_eff->kind == rules::EffectKind::destroy_support)
		{
			return false;
		}
		return rules::spell_requires_secondary_target(*def) ||
			rules::effect_requires_target(*primary_eff);
	}

	std::optional<rules::Target> DuelState::hit_test_legal_target(
		const labrador::Vector2F& pos,
		const std::vector<rules::Target>& legal) const
	{
		if (contains(opp_life_rect, pos))
		{
			const rules::Target cand{ rules::TargetKind::player, ai_player };
			if (contains_target(legal, cand)) return cand;
		}
		if (contains(player_life_rect, pos))
		{
			const rules::Target cand{ rules::TargetKind::player, human_player };
			if (contains_target(legal, cand)) return cand;
		}
		for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, opp_creature_y))
		{
			if (!contains(slot.rect, pos)) continue;
			for (const int id : slot.instance_ids)
			{
				const rules::Target cand{ rules::TargetKind::permanent, id };
				if (contains_target(legal, cand)) return cand;
			}
		}
		for (const BoardSlotItem& slot : this->compute_board_slots(human_player, plr_creature_y))
		{
			if (!contains(slot.rect, pos)) continue;
			for (const int id : slot.instance_ids)
			{
				const rules::Target cand{ rules::TargetKind::permanent, id };
				if (contains_target(legal, cand)) return cand;
			}
		}
		return std::nullopt;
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
		for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, opp_creature_y))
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
		if (this->human_needs_trigger_target() ||
			this->activating_ability_.has_value() ||
			this->equipping_perm_id_.has_value() ||
			this->pending_cast_.active ||
			this->targeting_hand_index_.has_value())
		{
			return;
		}

		// 1. Hand card drag-to-play / drag-to-cast / drag-to-target.
		const float hand_bottom = 452.0f + std::max(0.0f, this->view_height_ - logical_height);
		if (ptr.press_pos.y >= 306.0f && ptr.press_pos.y < hand_bottom)
		{
			const std::vector<CardLayoutItem> layout = this->compute_hand_layout();
			std::optional<std::size_t> hit_index;
			if (this->selected_hand_index_.has_value())
			{
				for (const CardLayoutItem& item : layout)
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
				for (auto it = layout.rbegin(); it != layout.rend(); ++it)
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
			for (const BoardSlotItem& slot : this->compute_board_slots(human_player, plr_creature_y))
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
			for (const BoardSlotItem& slot : this->compute_board_slots(human_player, plr_creature_y))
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
				const std::vector<rules::Target> legal = this->current_legal_targets();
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

		const float hand_bottom = 452.0f + std::max(0.0f, this->view_height_ - logical_height);
		const bool over_hand = (ptr.pos.y >= 306.0f && ptr.pos.y < hand_bottom);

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
				const std::vector<rules::Target> legal = rules::legal_targets_for_card(
					this->match_, this->catalog_, human_player, *def);
				const std::optional<rules::Target> target =
					hover_tgt.has_value() ? hover_tgt : this->hit_test_legal_target(ptr.pos, legal);
				if (!target.has_value() || !contains_target(legal, *target))
				{
					this->session_->audio.play_sfx(SfxId::ui_back, 0.5f);
					return;
				}
				if (rules::spell_requires_secondary_target(*def))
				{
					this->targeting_hand_index_ = hand_idx;
					this->pending_primary_target_ = *target;
					this->counter_target_mode_ = false;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("Fight 2/2: tap enemy creature", 3.0f);
					return;
				}
				const rules::ManaCost total_cost = rules::effective_cast_cost(
					this->match_, this->catalog_, human_player, *def, *target);
				const int ward_tax = this->active_ward_cost_for_target(*target);
				if (ward_tax > 0 &&
					!rules::plan_auto_tap(this->match_, this->catalog_, human_player, total_cost).has_value())
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Need +" + std::to_string(ward_tax) + " mana for Ward");
					return;
				}
				if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_idx, *target))
				{
					this->session_->audio.play_sfx(SfxId::spell_cast);
					this->show_toast("Cast " + def->name);
					if (target->kind == rules::TargetKind::permanent)
					{
						upsert_anim(this->perm_flashes_, target->id, hit_flash_duration);
					}
					this->selected_hand_index_.reset();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->checkpoint_resume_state();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Can't pay cost");
				}
				return;
			}
			if (ptr.pos.y < 306.0f)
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
			if (ptr.pos.y >= 145.0f)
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
		if (contains(menu_btn_rect, pos))
		{
			this->show_menu_overlay_ = true;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		auto& p0 = this->match_.players[human_player];
		if (!p0.mulligan_kept)
		{
			if (contains(mull_keep_btn, pos))
			{
				rules::keep_hand(this->match_, human_player);
				this->session_->audio.play_sfx(SfxId::ui_tap);
				this->show_toast(p0.bottom_cards_needed > 0
					? "Bottom " + std::to_string(p0.bottom_cards_needed) + " card(s)"
					: "Waiting for opponent...");
				this->checkpoint_resume_state();
				return;
			}
			if (contains(mull_redraw_btn, pos))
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
				146.0f + static_cast<float>(row) * 102.0f,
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
		const int pages = total_pages(this->match_.stack.size(), stack_items_per_page);
		if (contains(stack_close_btn, pos) || !contains(stack_frame_rect, pos))
		{
			this->show_stack_popup_ = false;
			if (this->counter_target_mode_)
			{
				this->counter_target_mode_ = false;
				this->targeting_hand_index_.reset();
				this->show_toast("Counter cancelled");
			}
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (pages > 1 && contains(stack_prev_btn, pos))
		{
			this->stack_page_ = std::max(0, this->stack_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(stack_next_btn, pos))
		{
			this->stack_page_ = std::min(pages - 1, this->stack_page_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		if (this->counter_target_mode_ &&
			(this->targeting_hand_index_.has_value() || this->pending_cast_.active))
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
				if (!contains(stack_row_rect(row), pos))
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
				const rules::Target chosen{ rules::TargetKind::stack_item, item.stack_id };
				if (this->pending_cast_.active)
				{
					this->pending_cast_.primary_target = chosen;
					this->pending_cast_.awaiting_target = false;
					this->show_stack_popup_ = false;
					this->commit_pending_cast();
					return;
				}
				const std::size_t hand_idx = *this->targeting_hand_index_;
				const auto& hand = this->match_.players[human_player].hand;
				const rules::CardDef* def =
					hand_idx < hand.size() ? this->catalog_.find(hand[hand_idx]) : nullptr;
				if (def != nullptr &&
					rules::cast_spell(this->match_, this->catalog_, human_player, hand_idx, chosen))
				{
					this->session_->audio.play_sfx(SfxId::spell_cast);
					this->show_toast("Cast " + def->name);
					this->counter_target_mode_ = false;
					this->targeting_hand_index_.reset();
					this->selected_hand_index_.reset();
					this->show_stack_popup_ = false;
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->checkpoint_resume_state();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Invalid target");
				}
				return;
			}
		}
	}

	void DuelState::handle_stack_picker_tap(const labrador::Vector2F& pos)
	{
		if (contains(picker_close_btn, pos) || !contains(picker_frame_rect, pos))
		{
			this->close_stack_picker();
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		const int pages = total_pages(this->stack_picker_ids_.size(), picker_items_per_page);
		if (pages > 1 && contains(picker_prev_btn, pos))
		{
			this->stack_picker_page_ = std::max(0, this->stack_picker_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(picker_next_btn, pos))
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
			if (!contains(picker_row_rect(row), pos))
			{
				continue;
			}
			const int chosen_id = this->stack_picker_ids_[idx];
			const rules::Target chosen{ rules::TargetKind::permanent, chosen_id };
			const StackPickerMode mode = this->stack_picker_mode_;
			this->close_stack_picker();

			if (mode == StackPickerMode::sacrifice_target)
			{
				if (rules::resolve_forced_sacrifice(this->match_, this->catalog_, human_player, chosen_id))
				{
					this->session_->audio.play_sfx(SfxId::creature_die);
					this->show_toast("Creature sacrificed");
					this->ai_timer_ = this->current_ai_step_delay();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->checkpoint_resume_state();
					this->check_match_finished();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Can't sacrifice that");
				}
			}
			else if (mode == StackPickerMode::trigger_target)
			{
				if (rules::choose_trigger_target(this->match_, this->catalog_, human_player, chosen))
				{
					upsert_anim(this->perm_flashes_, chosen_id, hit_flash_duration);
					this->show_toast("Trigger queued");
					this->ai_timer_ = this->current_ai_step_delay();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->checkpoint_resume_state();
					this->check_match_finished();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Invalid trigger target");
				}
			}
			else if (mode == StackPickerMode::equip_target && this->equipping_perm_id_.has_value())
			{
				const int equip_id = *this->equipping_perm_id_;
				if (rules::activate_equip(this->match_, this->catalog_, human_player, equip_id, chosen_id))
				{
					this->session_->audio.play_sfx(SfxId::spell_cast);
					upsert_anim(this->perm_flashes_, chosen_id, hit_flash_duration);
					this->show_toast("Equipping...");
					this->equipping_perm_id_.reset();
					this->auto_pass_timer_ = this->current_auto_pass_delay();
					this->checkpoint_resume_state();
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Cannot equip now");
				}
			}
			else if (mode == StackPickerMode::spell_target && this->targeting_hand_index_.has_value())
			{
				const std::size_t hand_idx = *this->targeting_hand_index_;
				const auto& hand = this->match_.players[human_player].hand;
				const rules::CardDef* def = hand_idx < hand.size() ? this->catalog_.find(hand[hand_idx]) : nullptr;
				if (def != nullptr &&
					rules::spell_requires_secondary_target(*def) &&
					!this->pending_primary_target_.has_value())
				{
					this->pending_primary_target_ = chosen;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("Fight 2/2: tap enemy creature", 3.0f);
				}
				else if (def != nullptr)
				{
					const bool picking_second = rules::spell_requires_secondary_target(*def) &&
						this->pending_primary_target_.has_value();
					const rules::Target primary = picking_second ? *this->pending_primary_target_ : chosen;
					const rules::Target secondary = picking_second ? chosen : rules::Target{};
					const rules::ManaCost total_cost = rules::effective_cast_cost(
						this->match_, this->catalog_, human_player, *def, primary, secondary);
					const int ward_tax = this->active_ward_cost_for_target(picking_second ? secondary : primary);
					if (ward_tax > 0 &&
						!rules::plan_auto_tap(this->match_, this->catalog_, human_player, total_cost).has_value())
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("Need +" + std::to_string(ward_tax) + " mana for Ward");
						return;
					}
					if (rules::cast_spell(this->match_, this->catalog_, human_player, hand_idx, primary, secondary))
					{
						this->session_->audio.play_sfx(SfxId::spell_cast);
						this->show_toast("Cast " + def->name);
						upsert_anim(this->perm_flashes_, chosen_id, hit_flash_duration);
						this->targeting_hand_index_.reset();
						this->pending_primary_target_.reset();
						this->selected_hand_index_.reset();
						this->auto_pass_timer_ = this->current_auto_pass_delay();
						this->checkpoint_resume_state();
					}
					else
					{
						this->session_->audio.play_sfx(SfxId::ui_back);
						this->show_toast("Invalid target");
					}
				}
				else
				{
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Invalid target");
				}
			}
			return;
		}
	}

	void DuelState::handle_graveyard_tap(const labrador::Vector2F& pos)
	{
		if (contains(gy_close_btn, pos) || !contains(gy_frame_rect, pos))
		{
			this->show_graveyard_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (contains(gy_tab_you_btn, pos))
		{
			this->graveyard_owner_ = human_player;
			this->graveyard_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(gy_tab_opp_btn, pos))
		{
			this->graveyard_owner_ = ai_player;
			this->graveyard_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
		const int pages = total_pages(gy.size(), gy_items_per_page);
		if (pages > 1 && contains(gy_prev_btn, pos))
		{
			this->graveyard_page_ = std::max(0, this->graveyard_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(gy_next_btn, pos))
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
			if (contains(gy_row_rect(row), pos))
			{
				// Display newest graveyard entries first.
				const std::size_t card_idx = gy.size() - 1 - offset;
				if (this->graveyard_owner_ == human_player &&
					rules::can_cast_flashback(this->match_, this->catalog_, human_player, card_idx))
				{
					this->begin_flashback_from_graveyard(card_idx);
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
		if (contains(sup_close_btn, pos) || !contains(sup_frame_rect, pos))
		{
			this->show_support_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		if (contains(sup_tab_you_btn, pos))
		{
			this->support_owner_ = human_player;
			this->support_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(sup_tab_opp_btn, pos))
		{
			this->support_owner_ = ai_player;
			this->support_page_ = 0;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}

		const std::vector<int> ids = this->support_perm_ids_for(this->support_owner_);
		const int pages = total_pages(ids.size(), sup_items_per_page);
		if (pages > 1 && contains(sup_prev_btn, pos))
		{
			this->support_page_ = std::max(0, this->support_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(sup_next_btn, pos))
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
			if (!contains(gy_row_rect(row), pos))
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
			if (this->support_owner_ == human_player &&
				!def->activated_abilities.empty() &&
				rules::can_activate_ability(this->match_, this->catalog_, human_player, perm_id, 0))
			{
				this->show_support_modal_ = false;
				this->try_activate_human_ability(perm_id, 0);
				return;
			}
			if (this->support_owner_ == human_player &&
				def->type == rules::CardType::artifact &&
				def->is_equipment)
			{
				bool has_target = false;
				for (const rules::Permanent& cand : this->match_.battlefield)
				{
					if (rules::can_activate_equip(
						this->match_, this->catalog_, human_player, perm_id, cand.instance_id))
					{
						has_target = true;
						break;
					}
				}
				if (has_target)
				{
					this->equipping_perm_id_ = perm_id;
					this->targeting_hand_index_.reset();
					this->counter_target_mode_ = false;
					this->selected_hand_index_.reset();
					this->show_support_modal_ = false;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast("Tap a creature to equip", 3.0f);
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
		if (contains(log_close_btn, pos) || !contains(log_frame_rect, pos))
		{
			this->show_log_modal_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
			return;
		}
		const int pages = total_pages(this->match_.action_log.size(), log_items_per_page);
		if (pages > 1 && contains(log_prev_btn, pos))
		{
			this->log_page_ = std::max(0, this->log_page_ - 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (pages > 1 && contains(log_next_btn, pos))
		{
			this->log_page_ = std::min(pages - 1, this->log_page_ + 1);
			this->session_->audio.play_sfx(SfxId::ui_tap);
		}
	}

	void DuelState::handle_help_tap(const labrador::Vector2F& pos)
	{
		if (contains(help_close_btn, pos) || !contains(help_frame_rect, pos))
		{
			this->show_rules_help_ = false;
			this->session_->audio.play_sfx(SfxId::ui_back);
		}
	}

	void DuelState::handle_menu_tap(const labrador::Vector2F& pos)
	{
		if (contains(menu_resume_btn, pos))
		{
			this->show_menu_overlay_ = false;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			return;
		}
		if (contains(menu_settings_btn, pos))
		{
			this->clear_drag();
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->context()->push(std::make_unique<SettingsState>(
				this->session_, false, std::function<void()>{}, false));
			return;
		}
		if (contains(menu_restart_btn, pos))
		{
			this->clear_drag();
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_tap);
			++this->seed_;
			this->start_match(this->seed_);
			return;
		}
		if (contains(menu_concede_btn, pos))
		{
			this->clear_drag();
			this->session_->stop_rumble();
			this->session_->audio.play_sfx(SfxId::ui_back);
			this->show_menu_overlay_ = false;
			this->match_.winner = ai_player;
			this->check_match_finished();
		}
	}

	void DuelState::handle_result_tap(const labrador::Vector2F& pos)
	{
		if (contains(res_rematch_btn, pos))
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			++this->seed_;
			this->start_match(this->seed_);
			return;
		}
		if (contains(res_hall_btn, pos))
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
		if (keyboard.pressed(labrador::Key::c))
		{
			this->full_control_ = !this->full_control_;
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->show_toast(this->full_control_ ? "Full Control ON" : "Auto-Pass ON");
		}
		if (keyboard.pressed(labrador::Key::i) && this->selected_hand_index_.has_value())
		{
			this->session_->audio.play_sfx(SfxId::ui_tap);
			this->open_inspector(this->match_.players[human_player].hand[*this->selected_hand_index_]);
		}

		// Unified keyboard/gamepad navigation & cursoring across main zones and all overlays.
		this->handle_ui_nav(ui);

		// Handle pointer input (highest overlay wins).
		if (this->inspected_card_id_.has_value())
		{
			if (ptr.tap_released)
			{
				const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				const labrador::RectangleF act_btn(24.0f, frame_y + 332.0f, 240.0f, 34.0f);
				const int insp_pid = this->inspected_perm_id_;
				const bool can_act = insp_pid >= 0 &&
					rules::can_activate_ability(this->match_, this->catalog_, human_player, insp_pid, 0);
				if (can_act && contains(act_btn, ptr.pos))
				{
					this->close_inspector();
					this->try_activate_human_ability(insp_pid, 0);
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
				if (contains(menu_btn_rect, ptr.pos))
				{
					this->show_menu_overlay_ = true;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else
				{
					this->handle_forced_sacrifice_tap(ptr.pos);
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
		else if (this->pending_cast_.active && this->pending_cast_.awaiting_mode)
		{
			if (ptr.tap_released)
			{
				this->handle_modal_picker_tap(ptr.pos);
			}
		}
		else if (this->pending_cast_.active && this->pending_cast_.awaiting_x)
		{
			if (ptr.tap_released)
			{
				this->handle_x_stepper_tap(ptr.pos);
			}
		}
		else if (this->pending_cast_.active && this->pending_cast_.awaiting_sac_perm)
		{
			if (ptr.tap_released)
			{
				if (contains(offset_rect_y(primary_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos))
				{
					this->cancel_pending_cast("Cast cancelled");
				}
				else
				{
					this->handle_additional_cost_sac_tap(ptr.pos);
				}
			}
		}
		else if (this->pending_cast_.active && this->pending_cast_.awaiting_discard_hand)
		{
			if (ptr.tap_released)
			{
				if (contains(offset_rect_y(primary_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos))
				{
					this->cancel_pending_cast("Cast cancelled");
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
				if (this->handle_puzzle_hud_tap(ptr.pos))
				{
				}
				else if (contains(menu_btn_rect, ptr.pos))
				{
					this->clear_drag();
					this->session_->stop_rumble();
					this->show_menu_overlay_ = true;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (contains(help_btn_rect, ptr.pos))
				{
					this->show_rules_help_ = true;
					this->show_log_modal_ = false;
					this->show_support_modal_ = false;
					this->show_graveyard_modal_ = false;
					this->show_stack_popup_ = false;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (contains(log_btn_rect, ptr.pos))
				{
					this->open_log_modal();
				}
				else if (contains(opp_gy_btn_rect, ptr.pos))
				{
					this->open_graveyard_modal(ai_player);
				}
				else if (contains(player_gy_btn_rect, ptr.pos))
				{
					this->open_graveyard_modal(human_player);
				}
				else if (contains(player_sup_btn_rect, ptr.pos))
				{
					this->open_support_modal(human_player);
				}
				else if (!this->match_.stack.empty() && contains(stack_badge_rect, ptr.pos))
				{
					this->stack_page_ = 0;
					this->show_stack_popup_ = true;
					this->session_->audio.play_sfx(SfxId::ui_tap);
				}
				else if (contains(offset_rect_y(ctrl_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos))
				{
					this->full_control_ = !this->full_control_;
					this->session_->audio.play_sfx(SfxId::ui_tap);
					this->show_toast(this->full_control_ ? "Full Control ON" : "Auto-Pass ON");
				}
				else if (this->human_needs_trigger_target())
				{
					this->handle_trigger_target_tap(ptr.pos);
				}
				else if (contains(offset_rect_y(primary_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos) && this->primary_button_enabled())
				{
					this->trigger_primary_action();
				}
				else if (this->selected_hand_index_.has_value() &&
					!rules::needs_attacker_declaration(this->match_) &&
					this->match_.players[human_player].hand.size() > *this->selected_hand_index_ &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_]) != nullptr &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_])->cycling_cost.has_value() &&
					contains(offset_rect_y(cycle_mid_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos))
				{
					this->try_cycle_selected_card();
				}
				else if (this->selected_hand_index_.has_value() &&
					!rules::needs_attacker_declaration(this->match_) &&
					this->match_.players[human_player].hand.size() > *this->selected_hand_index_ &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_]) != nullptr &&
					this->catalog_.find(this->match_.players[human_player].hand[*this->selected_hand_index_])->cycling_cost.has_value() &&
					contains(offset_rect_y(cycle_left_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos))
				{
					this->try_play_or_begin_targeting(*this->selected_hand_index_);
				}
				else if (contains(offset_rect_y(mid_action_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos))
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
				else if (contains(offset_rect_y(left_action_btn, std::max(0.0f, this->view_height_ - logical_height)), ptr.pos))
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
				else if (this->activating_ability_.has_value())
				{
					this->handle_ability_target_tap(ptr.pos);
				}
				else if (this->equipping_perm_id_.has_value())
				{
					this->handle_equip_target_tap(ptr.pos);
				}
				else if (this->pending_cast_.active && this->pending_cast_.awaiting_target)
				{
					this->handle_target_tap(ptr.pos);
				}
				else if (this->targeting_hand_index_.has_value())
				{
					this->handle_target_tap(ptr.pos);
				}
				else if (ptr.pos.y >= 306.0f && ptr.pos.y < 452.0f + std::max(0.0f, this->view_height_ - logical_height))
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
			(this->pending_cast_.active &&
				(this->pending_cast_.awaiting_mode || this->pending_cast_.awaiting_x)) ||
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
			else if (!this->targeting_hand_index_.has_value() &&
				!this->equipping_perm_id_.has_value() &&
				!rules::needs_trigger_target(this->match_) &&
				!rules::needs_forced_sacrifice(this->match_) &&
				!rules::needs_land_fetch(this->match_) &&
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
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		list.draw_rect(
			labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
			pal.bg);

		const bool human_trig = this->human_needs_trigger_target();
		const bool human_sac = this->human_needs_forced_sacrifice();
		const bool human_fetch = this->human_needs_land_fetch();
		const bool is_drag_targeting =
			this->drag_kind_ == DragKind::hand_card &&
			this->hand_card_needs_drag_target(this->drag_hand_index_);
		const bool is_targeting =
			this->targeting_hand_index_.has_value() ||
			this->equipping_perm_id_.has_value() ||
			this->activating_ability_.has_value() ||
			human_trig ||
			is_drag_targeting;
		const std::vector<rules::Target> legal_targets = is_targeting
			? this->current_legal_targets()
			: std::vector<rules::Target>{};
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

		// === Opponent Top Bar (y=0..48) ===
		draw_panel(list, labrador::RectangleF(0.0f, 0.0f, logical_width, 48.0f),
			pal.border, pal.panel, 1.5f);

		const bool opp_is_legal_target =
			contains_target(legal_targets, rules::Target{ rules::TargetKind::player, ai_player });
		const labrador::Colour opp_life_col = opp_is_legal_target
			? pal.accent
			: (this->opp_life_flash_ > 0.05f ? pal.danger : pal.border);
		draw_panel(list, opp_life_rect, opp_life_col, pal.bg, opp_is_legal_target ? 2.0f : 1.5f);
		draw_centered_text(list, resources, mono_font, opp_life_rect,
			std::to_string(this->match_.players[ai_player].life), pal.accent);

		const auto& p1 = this->match_.players[ai_player];
		draw_button(list, resources, small_font, opp_gy_btn_rect,
			"G:" + std::to_string(p1.graveyard.size()), pal, true,
			this->show_graveyard_modal_ && this->graveyard_owner_ == ai_player);
		draw_panel(list, opp_exile_rect,
			p1.exile.empty() ? pal.border : pal.accent, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, small_font, opp_exile_rect,
			"E:" + std::to_string(p1.exile.size()),
			p1.exile.empty() ? pal.text_muted : pal.accent);

		draw_portrait_box(list, resources, small_font, assets,
			this->npc_.portrait, this->npc_.name,
			opp_portrait_rect, pal, pal.border);

		draw_ui_text(list, mono_font,
			truncate_text(resources, mono_font, this->npc_.name, 88.0f),
			labrador::Vector2F(102.0f, 5.0f), pal.text);

		if (this->match_.modifier != rules::DuelModifier::none)
		{
			const auto& minfo = world::modifier_info(this->match_.modifier);
			draw_panel(list, modifier_badge_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, modifier_badge_rect,
				truncate_text(resources, small_font, minfo.short_tag, modifier_badge_rect.width - 4.0f),
				pal.accent);
		}

		draw_button(list, resources, small_font, help_btn_rect, "?", pal, true, this->show_rules_help_);
		draw_button(list, resources, small_font, log_btn_rect, "LOG", pal, true, this->show_log_modal_);
		draw_button(list, resources, small_font, menu_btn_rect, "MENU", pal, true, this->show_menu_overlay_);

		const std::string opp_counts =
			"H:" + std::to_string(p1.hand.size()) +
			" L:" + std::to_string(p1.library.size());
		draw_ui_text(list, small_font, opp_counts,
			labrador::Vector2F(102.0f, 29.0f), pal.text_muted);

		// Opponent grouped land badges.
		for (const LandBadgeLayout& badge : this->compute_land_badges(ai_player, 25.0f))
		{
			const labrador::Colour col = pal.mana_colors[rules::color_index(badge.color)];
			draw_panel(list, badge.rect, col, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, badge.rect,
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total), col);
		}

		// === Opponent & Player Creature Slots (fixed portrait cap, no scroll) ===
		const auto opp_slot_frames = this->compute_slot_frames(opp_creature_y);
		const auto plr_slot_frames = this->compute_slot_frames(plr_creature_y);
		for (const labrador::RectangleF& frame : opp_slot_frames)
		{
			draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f), 1.0f);
		}
		for (const labrador::RectangleF& frame : plr_slot_frames)
		{
			draw_panel(list, frame, pal.border.premultiplied(0.32f), pal.panel_alt.premultiplied(0.38f), 1.0f);
		}

		const auto opp_slots = this->compute_board_slots(ai_player, opp_creature_y);
		const auto plr_slots = this->compute_board_slots(human_player, plr_creature_y);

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
					this->pending_primary_target_.has_value() &&
					this->pending_primary_target_->kind == rules::TargetKind::permanent &&
					contains_id(slot.instance_ids, this->pending_primary_target_->id);
				const bool is_sac_candidate = human_sac && controller == human_player;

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
					draw_compact_creature_tile(list, resources, small_font, draw_rect,
						*perm, *def, pal, hl, flash_alpha, assets, nullptr,
						&this->match_, &this->catalog_, this->attached_count_for(perm->instance_id));
					if (controller == human_player &&
						!def->activated_abilities.empty() &&
						rules::can_activate_ability(this->match_, this->catalog_, human_player, perm->instance_id, 0))
					{
						const labrador::RectangleF act_pill(draw_rect.x + draw_rect.width - 23.0f, draw_rect.y + 2.0f, 21.0f, 10.0f);
						list.draw_rect(act_pill, pal.accent);
						draw_centered_text(list, resources, small_font, act_pill, "ACT", contrasting_ink(pal.accent));
					}
				}

				// Ward surcharge badge while human is targeting an opponent's warded permanent.
				if (is_targeting && any_target && controller == ai_player)
				{
					const int ward = rules::effective_ward_cost(this->match_, *perm, this->catalog_);
					if (ward > 0)
					{
						const std::string wt = "+W" + std::to_string(ward);
						const float ww = std::max(20.0f, resources.measure_text(small_font, wt).x + 4.0f);
						const labrador::RectangleF wbox(
							draw_rect.x + draw_rect.width - ww - 1.0f, draw_rect.y - 9.0f, ww, 9.5f);
						list.draw_rect(wbox, pal.mana_colors[1]);
						draw_centered_text(list, resources, small_font, wbox,
							wt, contrasting_ink(pal.mana_colors[1]));
					}
				}

				// Combat lethality / trade preview badge during combat_blockers.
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
						std::max(28.0f, resources.measure_text(small_font, tb.label).x + 6.0f));
					const labrador::RectangleF bbox(
						std::floor(draw_rect.x + (draw_rect.width - bw) * 0.5f),
						controller == ai_player ? (draw_rect.y - 9.5f) : (draw_rect.y + draw_rect.height - 1.0f),
						bw, 9.5f);
					list.draw_rect(bbox, badge_bg);
					draw_centered_text(list, resources, small_font, bbox,
						tb.label, contrasting_ink(badge_bg));
					break;
				}
			}
		};

		draw_slot_row(ai_player, opp_slots);

		// === Center Phase Bar (y=128..162) ===
		draw_panel(list, labrador::RectangleF(0.0f, 128.0f, logical_width, 34.0f),
			human_trig ? pal.accent : pal.border, pal.panel_alt, 1.5f);
		const std::string turn_hdr =
			"T" + std::to_string(this->match_.turn_number) + " " +
			(this->match_.active_player == human_player ? "YOU" : "OPP") + " " +
			phase_short_label(this->match_.phase);
		draw_ui_text(list, mono_font, turn_hdr,
			labrador::Vector2F(8.0f, 132.0f), pal.accent);

		std::string status_line;
		labrador::Colour status_col = pal.text;
		if (human_trig)
		{
			const auto& front = this->match_.pending_triggers.front();
			const rules::CardDef* sdef = this->catalog_.find(front.source_card_id);
			const std::string src_name = sdef != nullptr ? sdef->name : front.source_card_id;
			status_line = "TRIGGER: " + src_name + " - tap target";
			status_col = pal.accent;
		}
		else if (human_sac)
		{
			status_line = "SACRIFICE " +
				std::to_string(this->match_.pending_sacrifice->remaining) +
				" - tap your creature";
			status_col = pal.danger;
		}
		else if (human_fetch)
		{
			status_line = "FETCH LAND: pick a color";
			status_col = pal.accent;
		}
		else if (this->targeting_hand_index_.has_value() &&
			*this->targeting_hand_index_ < this->match_.players[human_player].hand.size())
		{
			const rules::CardDef* tdef = this->catalog_.find(
				this->match_.players[human_player].hand[*this->targeting_hand_index_]);
			if (tdef != nullptr && rules::spell_requires_secondary_target(*tdef))
			{
				status_line = this->pending_primary_target_.has_value()
					? "FIGHT 2/2: tap enemy creature"
					: "FIGHT 1/2: tap your creature";
				status_col = pal.accent;
			}
			else if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
			{
				status_line = this->toast_text_;
				status_col = pal.accent;
			}
			else
			{
				status_line = "Tap a highlighted target";
				status_col = pal.accent;
			}
		}
		else if (this->toast_timer_ > 0.0f && !this->toast_text_.empty())
		{
			status_line = this->toast_text_;
		}
		else
		{
			status_line = (this->match_.priority_player == human_player)
				? "Your priority"
				: "Opponent thinking...";
		}
		draw_ui_text(list, small_font,
			truncate_text(resources, small_font, status_line, 208.0f),
			labrador::Vector2F(8.0f, 148.0f), status_col);

		if (!this->match_.stack.empty())
		{
			draw_button(list, resources, small_font, stack_badge_rect,
				"STACK:" + std::to_string(this->match_.stack.size()),
				pal, true, true, true);
		}

		// === Player Creature Row (y=164..242) ===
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
				const float mw = std::max(16.0f, resources.measure_text(small_font, mult).x + 6.0f);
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

		// === Player Grouped Lands & Floating Mana (y=244..282) ===
		draw_panel(list, labrador::RectangleF(0.0f, 244.0f, logical_width, 38.0f),
			pal.border, pal.panel_alt, 1.0f);
		for (const LandBadgeLayout& badge : this->compute_land_badges(human_player, 250.0f))
		{
			const labrador::Colour col = pal.mana_colors[rules::color_index(badge.color)];
			const labrador::Colour border = (badge.preview_tap > 0) ? pal.accent : col;
			const float border_w = (badge.preview_tap > 0 || colorblind_mode()) ? 2.0f : 1.0f;
			if (colorblind_mode())
			{
				list.draw_rect(
					labrador::RectangleF(
						badge.rect.x - 1.0f, badge.rect.y - 1.0f,
						badge.rect.width + 2.0f, badge.rect.height + 2.0f),
					labrador::Colour(248, 246, 240));
			}
			draw_panel(list, badge.rect, border,
				badge.preview_tap > 0 ? col.premultiplied(0.28f) : pal.bg,
				border_w);
			if (colorblind_mode())
			{
				draw_mana_pip(
					list, resources, small_font,
					labrador::Vector2F(badge.rect.x + badge.rect.width * 0.5f, badge.rect.y + 7.5f),
					col, std::string(1, rules::to_char(badge.color)), 4.0f, badge.color);
			}
			else
			{
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(badge.rect.x, badge.rect.y + 1.0f, badge.rect.width, 11.0f),
					std::string(1, rules::to_char(badge.color)), col);
			}
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(badge.rect.x, badge.rect.y + 12.0f, badge.rect.width, 12.0f),
				std::to_string(badge.untapped) + "/" + std::to_string(badge.total),
				pal.text);
		}
		const auto& pool = this->match_.players[human_player].mana_pool;
		const bool has_undo = !this->match_.players[human_player].manual_tapped_lands.empty();
		const int total_mana = pool.total();
		if (total_mana > 0)
		{
			if (total_mana <= 3)
			{
				float px = 196.0f;
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					for (int n = 0; n < pool.colored[c]; ++n)
					{
						draw_mana_pip(list, resources, small_font,
							labrador::Vector2F(px, 263.0f),
							pal.mana_colors[c],
							std::string(1, rules::to_char(static_cast<rules::ManaColor>(c))),
							5.0f);
						px += 11.0f;
					}
				}
			}
			else
			{
				struct ManaPill
				{
					labrador::Colour color;
					int count = 0;
					std::string label;
				};
				std::vector<ManaPill> pills;
				pills.reserve(rules::mana_color_count);
				for (std::size_t c = 0; c < rules::mana_color_count; ++c)
				{
					const int count = pool.colored[c];
					if (count <= 0) continue;
					pills.push_back(ManaPill{
						pal.mana_colors[c],
						count,
						std::to_string(count) + rules::to_char(static_cast<rules::ManaColor>(c)),
					});
				}

				const float area_left = 190.0f;
				const float area_right = has_undo ? (undo_tap_rect.x - 3.0f) : (logical_width - 6.0f);
				const float pill_w = 19.0f;
				const float pill_h = 12.0f;
				const float gap_x = 2.0f;
				const float gap_y = 2.0f;
				const int max_cols = std::max(
					1, static_cast<int>((area_right - area_left + gap_x) / (pill_w + gap_x)));
				const std::size_t max_slots = static_cast<std::size_t>(max_cols * 2);

				if (pills.size() > max_slots)
				{
					int overflow_mana = 0;
					for (std::size_t i = max_slots - 1; i < pills.size(); ++i)
					{
						overflow_mana += pills[i].count;
					}
					pills.resize(max_slots - 1);
					pills.push_back(ManaPill{
						pal.accent,
						overflow_mana,
						"+" + std::to_string(overflow_mana),
					});
				}

				const int rows = static_cast<int>((pills.size() + static_cast<std::size_t>(max_cols) - 1) /
					static_cast<std::size_t>(max_cols));
				const float total_h = static_cast<float>(rows) * pill_h +
					static_cast<float>(rows - 1) * gap_y;
				const float start_y = std::floor(263.0f - total_h * 0.5f);

				for (std::size_t i = 0; i < pills.size(); ++i)
				{
					const int row = static_cast<int>(i) / max_cols;
					const int col = static_cast<int>(i) % max_cols;
					const labrador::RectangleF pill_rect(
						area_left + static_cast<float>(col) * (pill_w + gap_x),
						start_y + static_cast<float>(row) * (pill_h + gap_y),
						pill_w, pill_h);
					list.draw_rect(pill_rect, pills[i].color);
					draw_centered_text(list, resources, small_font, pill_rect,
						pills[i].label, contrasting_ink(pills[i].color));
				}
			}
		}
		if (has_undo)
		{
			draw_button(list, resources, small_font, undo_tap_rect, "UNDO", pal);
		}

		// === Player Status Strip (y=282..308) ===
		const bool plr_is_legal_target =
			contains_target(legal_targets, rules::Target{ rules::TargetKind::player, human_player });
		const labrador::Colour plr_life_col = plr_is_legal_target
			? pal.accent
			: (this->player_life_flash_ > 0.05f ? pal.danger : pal.border);
		draw_panel(list, player_life_rect, plr_life_col, pal.panel, plr_is_legal_target ? 2.0f : 1.5f);
		draw_centered_text(list, resources, mono_font, player_life_rect,
			std::to_string(this->match_.players[human_player].life), pal.success);
		const auto& p0 = this->match_.players[human_player];
		draw_ui_text(list, small_font,
			"H:" + std::to_string(p0.hand.size()) +
			" L:" + std::to_string(p0.library.size()),
			labrador::Vector2F(40.0f, 291.0f), pal.text_muted);
		const int total_supports =
			static_cast<int>(this->support_perm_ids_for(human_player).size());
		draw_button(list, resources, small_font, player_sup_btn_rect,
			"SUP:" + std::to_string(total_supports), pal, true,
			this->show_support_modal_ || this->equipping_perm_id_.has_value());
		draw_panel(list, player_exile_rect,
			p0.exile.empty() ? pal.border : pal.accent, pal.panel_alt, 1.0f);
		draw_centered_text(list, resources, small_font, player_exile_rect,
			"E:" + std::to_string(p0.exile.size()),
			p0.exile.empty() ? pal.text_muted : pal.accent);
		draw_button(list, resources, small_font, player_gy_btn_rect,
			"G:" + std::to_string(p0.graveyard.size()), pal, true,
			this->show_graveyard_modal_ && this->graveyard_owner_ == human_player);
		if (this->has_flashback_in_graveyard())
		{
			draw_panel(list, player_fb_pill_rect, pal.accent, pal.accent, 1.0f);
			draw_centered_text(list, resources, small_font, player_fb_pill_rect,
				"FB", contrasting_ink(pal.accent));
		}

		if (this->puzzle_mode_)
		{
			const int turns_left = std::max(0, this->puzzle_.turn_limit - this->match_.turn_number + 1);
			draw_panel(list, puzzle_turns_rect, turns_left <= 1 ? pal.danger : pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, puzzle_turns_rect,
				"WIN IN " + std::to_string(turns_left),
				turns_left <= 1 ? pal.danger : pal.accent);
			draw_button(list, resources, small_font, puzzle_hint_btn, "HINT", pal,
				!this->puzzle_.hint.empty(), this->show_puzzle_hint_);
			draw_button(list, resources, small_font, puzzle_reset_btn, "RESET", pal, true, false);
			draw_panel(list, puzzle_diff_rect, pal.border, pal.panel_alt, 1.0f);
			std::string diff_txt(world::to_string(this->puzzle_.difficulty));
			for (char& ch : diff_txt)
			{
				if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
			}
			draw_centered_text(list, resources, small_font, puzzle_diff_rect,
				diff_txt, pal.text_muted);
		}
		else if (this->tutorial_mode_ && this->match_.phase != rules::Phase::mulligan)
		{
			const std::string hint = tutorial_hint_for_state(
				this->match_, this->catalog_, is_targeting, this->selected_hand_index_.has_value());
			draw_panel(list, tutorial_banner_rect, pal.accent, pal.bg, 1.0f);
			draw_centered_text(list, resources, small_font, tutorial_banner_rect,
				truncate_text(resources, small_font, hint, tutorial_banner_rect.width - 8.0f),
				pal.accent);
		}

		// === Overlapping Hand Fan (y=310..450, zero scroll arrows) ===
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

		// === Bottom Action Bar (y=452+eh..512+eh) ===
		draw_panel(list, labrador::RectangleF(0.0f, 452.0f + eh, logical_width, 60.0f),
			pal.border, pal.panel, 1.5f);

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
				draw_button(list, resources, small_font, offset_rect_y(left_action_btn, eh),
					"-1 TKN", pal, cur_atk > 0, false);
				draw_button(list, resources, small_font, offset_rect_y(mid_action_btn, eh),
					"ALL " + std::to_string(elig.size()), pal, true, cur_atk == static_cast<int>(elig.size()));
			}
			else
			{
				draw_button(list, resources, small_font, offset_rect_y(left_action_btn, eh), "ALL ATK", pal);
				if (!this->pending_attackers_.empty())
				{
					draw_button(list, resources, small_font, offset_rect_y(mid_action_btn, eh), "CLEAR", pal);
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
			if (sel != nullptr && sel->cycling_cost.has_value())
			{
				const bool can_cyc = !human_trig &&
					rules::can_cycle_card(this->match_, this->catalog_, human_player, *this->selected_hand_index_);
				draw_button(list, resources, small_font, offset_rect_y(cycle_left_btn, eh),
					is_land ? "PLAY" : "CAST", pal, can_act, can_act);
				draw_button(list, resources, small_font, offset_rect_y(cycle_mid_btn, eh),
					"CYC " + rules::format_mana_cost(*sel->cycling_cost),
					pal, can_cyc, false, can_cyc);
			}
			else
			{
				draw_button(list, resources, small_font, offset_rect_y(left_action_btn, eh),
					is_land ? "PLAY" : "CAST", pal, can_act, can_act);
				draw_button(list, resources, small_font, offset_rect_y(mid_action_btn, eh), "INFO", pal);
			}
		}

		draw_button(list, resources, small_font, offset_rect_y(ctrl_btn, eh), "CTRL",
			pal, true, this->full_control_);
		draw_button(list, resources, mono_font, offset_rect_y(primary_btn, eh),
			this->primary_button_label(), pal,
			this->primary_button_enabled(), false,
			this->primary_button_enabled() && !this->targeting_hand_index_.has_value());

		// === Overlays ===
		if (this->match_.phase == rules::Phase::mulligan)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.75f));
			draw_panel(list, labrador::RectangleF(16.0f, 76.0f, 256.0f, 366.0f),
				pal.accent, pal.panel, 2.0f);
			const std::string hdr = !p0.mulligan_kept
				? "OPENING HAND"
				: (p0.bottom_cards_needed > 0
					? "BOTTOM " + std::to_string(p0.bottom_cards_needed) + " CARD(S)"
					: "WAITING...");
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(16.0f, 88.0f, 256.0f, 26.0f), hdr, pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(16.0f, 118.0f, 256.0f, 18.0f),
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
					146.0f + static_cast<float>(row) * 102.0f,
					52.0f, 94.0f);
				draw_hand_card_tile(list, resources, small_font, rect, *def,
					pal, p0.mulligan_kept && p0.bottom_cards_needed > 0, false, assets);
			}

			if (!p0.mulligan_kept)
			{
				draw_button(list, resources, mono_font, mull_keep_btn, "KEEP",
					pal, true, false, true);
				draw_button(list, resources, mono_font, mull_redraw_btn,
					"MULL (" + std::to_string(p0.mulligans_taken) + ")", pal);
			}

			if (this->tutorial_mode_)
			{
				const std::string hint = tutorial_hint_for_state(
					this->match_, this->catalog_, false, false);
				const labrador::RectangleF mull_hint_rect(22.0f, 448.0f, 244.0f, 18.0f);
				draw_panel(list, mull_hint_rect, pal.accent, pal.bg, 1.0f);
				draw_centered_text(list, resources, small_font, mull_hint_rect,
					truncate_text(resources, small_font, hint, mull_hint_rect.width - 10.0f),
					pal.accent);
			}

			draw_button(list, resources, small_font, menu_btn_rect, "MENU",
				pal, true, this->show_menu_overlay_);
		}

		if (this->show_stack_popup_ && !this->match_.stack.empty())
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.74f));
			draw_panel(list, stack_frame_rect, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(stack_frame_rect.x, stack_frame_rect.y + 8.0f, stack_frame_rect.width, 22.0f),
				this->counter_target_mode_ ? "PICK SPELL TO COUNTER" : "STACK (TOP RESOLVES 1ST)",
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
					this->counter_target_mode_ && item.kind == rules::StackItemKind::spell;
				const std::string kind_tag = is_trigger
					? trigger_tag_text(item.trigger_event)
					: (is_activated ? "[EQUIP]" : "[SPELL]");
				const std::string line1 =
					std::to_string(offset + 1) + ". " + kind_tag + " " +
					(def != nullptr ? def->name : item.card_id) +
					(item.controller == human_player ? " [YOU]" : " [OPP]");
				const std::string line2 = this->format_stack_target_line(item);

				const labrador::RectangleF row_rect = stack_row_rect(row);
				draw_panel(list, row_rect,
					(can_counter_row || is_trigger) ? pal.accent : pal.border,
					pal.panel_alt,
					can_counter_row ? 2.0f : 1.0f);
				draw_ui_text(list, small_font,
					truncate_text(resources, small_font, line1, can_counter_row ? 182.0f : 220.0f),
					labrador::Vector2F(row_rect.x + 6.0f, row_rect.y + 6.0f),
					(can_counter_row || is_trigger) ? pal.accent : pal.text);
				if (!line2.empty())
				{
					draw_ui_text(list, small_font,
						truncate_text(resources, small_font, line2, can_counter_row ? 182.0f : 220.0f),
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
				draw_button(list, resources, mono_font, stack_prev_btn, "<", pal, page > 0);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(84.0f, 374.0f, 60.0f, 36.0f),
					std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
				draw_button(list, resources, mono_font, stack_next_btn, ">", pal, page + 1 < pages);
			}
			draw_button(list, resources, small_font, stack_close_btn,
				this->counter_target_mode_ ? "CANCEL" : "CLOSE", pal, true, false, true);
		}

		if (this->stack_picker_mode_ != StackPickerMode::none &&
			!this->stack_picker_ids_.empty())
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, picker_frame_rect, pal.accent, pal.panel, 2.0f);
			const rules::CardDef* tdef = this->catalog_.find(this->stack_picker_card_id_);
			const std::string title = "PICK " + (tdef != nullptr ? tdef->name : this->stack_picker_card_id_);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(picker_frame_rect.x + 8.0f, picker_frame_rect.y + 8.0f,
					picker_frame_rect.width - 16.0f, 22.0f),
				truncate_text(resources, mono_font, title, picker_frame_rect.width - 20.0f),
				pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(picker_frame_rect.x, picker_frame_rect.y + 30.0f,
					picker_frame_rect.width, 14.0f),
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
				const labrador::RectangleF r = picker_row_rect(row);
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
					truncate_text(resources, small_font, flags, 160.0f),
					labrador::Vector2F(r.x + 8.0f, r.y + 20.0f), pal.text_muted);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(r.x + r.width - 52.0f, r.y, 46.0f, r.height),
					"PICK", pal.accent);
			}

			if (pages > 1)
			{
				draw_button(list, resources, mono_font, picker_prev_btn, "<", pal, page > 0);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(84.0f, 378.0f, 60.0f, 36.0f),
					std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
				draw_button(list, resources, mono_font, picker_next_btn, ">", pal, page + 1 < pages);
			}
			draw_button(list, resources, small_font, picker_close_btn, "CANCEL", pal, true, false, true);
		}

		if (this->show_support_modal_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, sup_frame_rect, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(sup_frame_rect.x, sup_frame_rect.y + 8.0f, sup_frame_rect.width, 22.0f),
				"SUPPORTS & EQUIPMENT", pal.accent);

			const auto p0_sups = this->support_perm_ids_for(human_player);
			const auto p1_sups = this->support_perm_ids_for(ai_player);
			draw_button(list, resources, small_font, sup_tab_you_btn,
				"YOUR (" + std::to_string(p0_sups.size()) + ")",
				pal, true, this->support_owner_ == human_player);
			draw_button(list, resources, small_font, sup_tab_opp_btn,
				"OPP (" + std::to_string(p1_sups.size()) + ")",
				pal, true, this->support_owner_ == ai_player);

			const auto& ids = (this->support_owner_ == human_player) ? p0_sups : p1_sups;
			const int pages = total_pages(ids.size(), sup_items_per_page);
			const int page = std::clamp(this->support_page_, 0, pages - 1);

			if (ids.empty())
			{
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(28.0f, 180.0f, 232.0f, 120.0f),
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
					const labrador::RectangleF r = gy_row_rect(row);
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

					bool can_act = false;
					if (this->support_owner_ == human_player &&
						!def->activated_abilities.empty() &&
						rules::can_activate_ability(this->match_, this->catalog_, human_player, pid, 0))
					{
						can_act = true;
					}
					draw_panel(list, r, (can_act || can_equip_any) ? pal.accent : pal.border, pal.panel_alt, 1.0f);
					list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f), accent);

					const char* tag = is_eq
						? "EQP"
						: (def->type == rules::CardType::enchantment
							? (rules::is_saga(*def) ? "SAGA" : (def->is_aura ? "AURA" : "ENCH"))
							: "ART");
					draw_ui_text(list, small_font,
						truncate_text(resources, small_font, std::string("[") + tag + "] " + def->name, 168.0f),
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
					if (can_act && !def->activated_abilities.front().label.empty())
					{
						status = def->activated_abilities.front().label;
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
						truncate_text(resources, small_font, status, 168.0f),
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

			draw_button(list, resources, mono_font, sup_prev_btn, "<", pal, page > 0);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(84.0f, 378.0f, 60.0f, 36.0f),
				std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
			draw_button(list, resources, mono_font, sup_next_btn, ">", pal, page + 1 < pages);
			draw_button(list, resources, small_font, sup_close_btn, "CLOSE", pal, true, false, true);
		}

		if (this->show_graveyard_modal_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, gy_frame_rect, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(gy_frame_rect.x, gy_frame_rect.y + 8.0f, gy_frame_rect.width, 22.0f),
				"GRAVEYARD", pal.accent);

			draw_button(list, resources, small_font, gy_tab_you_btn,
				"YOUR GY (" + std::to_string(p0.graveyard.size()) + ")",
				pal, true, this->graveyard_owner_ == human_player);
			draw_button(list, resources, small_font, gy_tab_opp_btn,
				"OPP GY (" + std::to_string(p1.graveyard.size()) + ")",
				pal, true, this->graveyard_owner_ == ai_player);

			const auto& gy = this->match_.players[static_cast<std::size_t>(this->graveyard_owner_)].graveyard;
			const int pages = total_pages(gy.size(), gy_items_per_page);
			const int page = std::clamp(this->graveyard_page_, 0, pages - 1);

			if (gy.empty())
			{
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(28.0f, 180.0f, 232.0f, 120.0f),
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
					const labrador::RectangleF r = gy_row_rect(row);
					const labrador::Colour accent = def != nullptr ? card_accent_colour(*def, pal) : pal.border;
					draw_panel(list, r, can_fb ? pal.accent : pal.border, pal.panel_alt, can_fb ? 1.5f : 1.0f);
					list.draw_rect(labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, 5.0f, r.height - 4.0f), accent);

					const std::string name = def != nullptr ? def->name : cid;
					draw_ui_text(list, small_font,
						truncate_text(resources, small_font, name, 152.0f),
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

			draw_button(list, resources, mono_font, gy_prev_btn, "<", pal, page > 0);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(84.0f, 378.0f, 60.0f, 36.0f),
				std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
			draw_button(list, resources, mono_font, gy_next_btn, ">", pal, page + 1 < pages);
			draw_button(list, resources, small_font, gy_close_btn, "CLOSE", pal, true, false, true);
		}

		if (this->pending_cast_.active && this->pending_cast_.awaiting_mode)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def != nullptr && !def->modal_options.empty())
			{
				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.76f));
				draw_panel(list, modal_frame_rect, pal.accent, pal.panel, 2.0f);
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(modal_frame_rect.x, modal_frame_rect.y + 10.0f, modal_frame_rect.width, 20.0f),
					"CHOOSE ONE", pal.accent);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(modal_frame_rect.x + 8.0f, modal_frame_rect.y + 30.0f, modal_frame_rect.width - 16.0f, 16.0f),
					truncate_text(resources, small_font, def->name, 224.0f), pal.text_muted);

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
					const labrador::RectangleF btn = modal_option_rect(i, count);
					draw_button(list, resources, small_font, btn,
						truncate_text(resources, small_font, opt.label, btn.width - 14.0f),
						pal, has_legal, false, has_legal);
				}
				draw_button(list, resources, small_font, modal_cancel_btn, "CANCEL", pal);
			}
		}

		if (this->pending_cast_.active && this->pending_cast_.awaiting_x)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def != nullptr)
			{
				list.draw_rect(
					labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
					labrador::Colour::black.premultiplied(0.72f));
				draw_panel(list, x_frame_rect, pal.accent, pal.panel, 2.0f);
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(x_frame_rect.x, x_frame_rect.y + 10.0f, x_frame_rect.width, 20.0f),
					"CHOOSE X", pal.accent);
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(x_frame_rect.x + 8.0f, x_frame_rect.y + 32.0f, x_frame_rect.width - 16.0f, 16.0f),
					truncate_text(resources, small_font, def->name, 220.0f), pal.text_muted);

				draw_button(list, resources, mono_font, x_minus_btn, "-", pal,
					this->pending_cast_.chosen_x > 0);
				draw_panel(list, labrador::RectangleF(90.0f, 224.0f, 46.0f, 38.0f),
					pal.accent, pal.bg, 1.5f);
				draw_centered_text(list, resources, title_font,
					labrador::RectangleF(90.0f, 224.0f, 46.0f, 38.0f),
					std::to_string(this->pending_cast_.chosen_x), pal.accent);
				draw_button(list, resources, mono_font, x_plus_btn, "+", pal,
					this->pending_cast_.chosen_x < this->pending_cast_.max_x);
				draw_button(list, resources, small_font, x_max_btn, "MAX", pal,
					this->pending_cast_.chosen_x < this->pending_cast_.max_x);

				const std::size_t preview_lands = this->current_auto_tap_preview().size();
				rules::ManaCost base =
					(this->pending_cast_.from_graveyard && def->flashback_cost.has_value())
						? *def->flashback_cost
						: def->cost;
				base.generic += this->pending_cast_.chosen_x;
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(x_frame_rect.x + 8.0f, 272.0f, x_frame_rect.width - 16.0f, 18.0f),
					"Cost: " + rules::format_mana_cost(base) +
						" | Auto-tap: " + std::to_string(preview_lands) + " land(s)",
					pal.text_muted);

				draw_button(list, resources, small_font, x_cast_btn,
					"CAST X=" + std::to_string(this->pending_cast_.chosen_x),
					pal, true, false, true);
				draw_button(list, resources, small_font, x_cancel_btn, "CANCEL", pal);
			}
		}

		if (this->show_log_modal_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, log_frame_rect, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(log_frame_rect.x, log_frame_rect.y + 8.0f, log_frame_rect.width, 22.0f),
				"ACTION LOG", pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(log_frame_rect.x, log_frame_rect.y + 30.0f, log_frame_rect.width, 14.0f),
				"Newest first (" + std::to_string(this->match_.action_log.size()) + " entries)",
				pal.text_muted);

			const auto& entries = this->match_.action_log;
			const int pages = total_pages(entries.size(), log_items_per_page);
			const int page = std::clamp(this->log_page_, 0, pages - 1);

			if (entries.empty())
			{
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(24.0f, 180.0f, 240.0f, 120.0f),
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
					const labrador::RectangleF r = log_row_rect(row);
					const bool is_trig = raw.find("Trigger") != std::string::npos ||
						raw.find("trigger") != std::string::npos;
					draw_panel(list, r, is_trig ? pal.accent : pal.border, pal.panel_alt, 1.0f);
					const std::string wrapped = resources.wrap_text(small_font, raw, r.width - 10.0f);
					draw_clipped_text(
						list, small_font, wrapped,
						labrador::RectangleF(r.x + 2.0f, r.y + 2.0f, r.width - 4.0f, r.height - 4.0f),
						labrador::Vector2F(std::floor(r.x + 5.0f), std::floor(r.y + 4.0f)),
						is_trig ? pal.accent : pal.text);
				}
			}

			draw_button(list, resources, mono_font, log_prev_btn, "<", pal, page > 0);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(82.0f, 402.0f, 62.0f, 36.0f),
				std::to_string(page + 1) + "/" + std::to_string(pages), pal.text_muted);
			draw_button(list, resources, mono_font, log_next_btn, ">", pal, page + 1 < pages);
			draw_button(list, resources, small_font, log_close_btn, "CLOSE", pal, true, false, true);
		}

		if (this->show_rules_help_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.76f));
			draw_panel(list, help_frame_rect, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(help_frame_rect.x, help_frame_rect.y + 8.0f, help_frame_rect.width, 26.0f),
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

			float y = 60.0f;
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
					truncate_text(resources, small_font, rows[i].text, 198.0f),
					labrador::RectangleF(row_box.x + 42.0f, row_box.y + 2.0f, 202.0f, row_box.height - 4.0f),
					labrador::Vector2F(std::floor(row_box.x + 44.0f), std::floor(row_box.y + 7.0f)),
					pal.text);
				y += 29.0f;
			}

			draw_button(list, resources, mono_font, help_close_btn, "CLOSE", pal, true, false, true);
		}

		if (this->show_menu_overlay_)
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.72f));
			draw_panel(list, menu_frame_rect, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(menu_frame_rect.x, menu_frame_rect.y + 12.0f, menu_frame_rect.width, 28.0f),
				"DUEL MENU", pal.accent);
			draw_button(list, resources, mono_font, menu_resume_btn, "RESUME", pal, true, false, true);
			draw_button(list, resources, small_font, menu_settings_btn, "AUDIO / SETTINGS", pal);
			draw_button(list, resources, mono_font, menu_restart_btn, "RESTART", pal);
			draw_button(list, resources, mono_font, menu_concede_btn, "CONCEDE", pal);
		}

		if (rules::match_over(this->match_))
		{
			list.draw_rect(
				labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.78f));
			draw_panel(list, res_frame_rect, pal.accent, pal.panel, 2.5f);
			const bool won = this->match_.winner.has_value() && *this->match_.winner == human_player;
			const std::string heading = this->match_.is_draw
				? "DRAW"
				: (won ? "VICTORY!" : "DEFEAT");
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(res_frame_rect.x, res_frame_rect.y + 12.0f, res_frame_rect.width, 32.0f),
				heading, won ? pal.success : (this->match_.is_draw ? pal.accent : pal.danger));
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(res_frame_rect.x, res_frame_rect.y + 44.0f, res_frame_rect.width, 16.0f),
				(this->rematch_mode_ ? "REMATCH * vs " : "vs ") + this->npc_.name, pal.text_muted);

			if (!this->result_wrapped_quote_.empty())
			{
				const labrador::RectangleF quote_box(28.0f, 186.0f, 232.0f, 48.0f);
				draw_panel(list, quote_box, pal.border, pal.panel_alt, 1.0f);
				draw_clipped_text(
					list, small_font, this->result_wrapped_quote_,
					labrador::RectangleF(quote_box.x + 2.0f, quote_box.y + 2.0f, quote_box.width - 4.0f, quote_box.height - 4.0f),
					labrador::Vector2F(std::floor(quote_box.x + 6.0f), std::floor(quote_box.y + 6.0f)),
					pal.text);
			}

			if (won)
			{
				if (this->puzzle_mode_)
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, 246.0f, 248.0f, 24.0f),
						this->last_reward_.currency_earned > 0
							? ("+" + std::to_string(this->last_reward_.currency_earned) + " " +
								this->session_->pack.currency_name)
							: std::string("Already solved!"),
						pal.success);
				}
				else if (this->tutorial_mode_)
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, 250.0f, 248.0f, 24.0f),
						"Practice Complete!", pal.success);
				}
				else
				{
					draw_centered_text(list, resources, mono_font,
						labrador::RectangleF(20.0f, 244.0f, 248.0f, 22.0f),
						"+" + std::to_string(this->last_reward_.currency_earned) + " " +
						this->session_->pack.currency_name, pal.accent);
					if (this->last_reward_.new_badge_name.has_value())
					{
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, 270.0f, 248.0f, 20.0f),
							"Badge: " + *this->last_reward_.new_badge_name,
							pal.success);
					}
					if (!this->result_bonus_pack_name_.empty())
					{
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, 294.0f, 248.0f, 20.0f),
							truncate_text(resources, small_font,
								"Bonus Pack: " + this->result_bonus_pack_name_, 236.0f),
							pal.accent);
					}
					else if (!this->last_progression_.achievements.newly_unlocked_ids.empty() ||
						this->last_progression_.bounties.completed_count > 0)
					{
						std::string prog_line;
						if (!this->last_progression_.achievements.newly_unlocked_ids.empty())
						{
							const world::AchievementDef* adef = world::find_achievement(
								this->last_progression_.achievements.newly_unlocked_ids.front());
							prog_line = "Ach: " + (adef != nullptr ? adef->name :
								this->last_progression_.achievements.newly_unlocked_ids.front());
						}
						else
						{
							prog_line = "Bounty +" +
								std::to_string(this->last_progression_.bounties.total_reward_currency);
						}
						draw_centered_text(list, resources, small_font,
							labrador::RectangleF(20.0f, 294.0f, 248.0f, 20.0f),
							truncate_text(resources, small_font, prog_line, 236.0f),
							pal.success);
					}
				}
			}
			else
			{
				draw_centered_text(list, resources, small_font,
					labrador::RectangleF(20.0f, 260.0f, 248.0f, 24.0f),
					this->puzzle_mode_
						? "Turn limit reached. Retry!"
						: (this->match_.is_draw ? "Even match! Rematch?" : "Adjust your deck and try again!"),
					pal.text_muted);
			}

			draw_button(list, resources, mono_font, res_rematch_btn,
				this->puzzle_mode_ ? "RETRY" : "REMATCH", pal, true, false, true);
			draw_button(list, resources, mono_font, res_hall_btn,
				this->puzzle_mode_ ? "PUZZLES" : (this->tutorial_mode_ ? "TITLE" : "CLUB HALL"), pal);
		}

		this->vfx_.draw(list, resources, small_font, mono_font, pal, this->session_->save.reduce_motion);

		// Live drag previews (mini-card ghost, target hover ring, attack/block arrows).
		if (this->drag_kind_ == DragKind::hand_card)
		{
			const float hand_bottom = 452.0f + eh;
			const bool over_hand = (this->drag_pos_.y >= 306.0f && this->drag_pos_.y < hand_bottom);
			const rules::CardDef* def = this->catalog_.find(this->drag_card_id_);
			if (is_drag_targeting && this->drag_hover_target_.has_value())
			{
				const rules::Target& ht = *this->drag_hover_target_;
				labrador::RectangleF ring_rect{};
				bool has_ring = false;
				if (ht.kind == rules::TargetKind::player)
				{
					ring_rect = (ht.id == ai_player) ? opp_life_rect : player_life_rect;
					has_ring = true;
				}
				else if (ht.kind == rules::TargetKind::permanent)
				{
					const rules::Permanent* tp = rules::find_permanent(this->match_, ht.id);
					if (tp != nullptr)
					{
						const float row_y = (tp->controller == human_player) ? plr_creature_y : opp_creature_y;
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
					truncate_text(resources, small_font, def->name, gw - 6.0f),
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
			const bool armed = (this->drag_pos_.y < 145.0f);
			const labrador::Colour arrow_col = armed ? pal.danger : pal.text_muted;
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
				for (const BoardSlotItem& slot : this->compute_board_slots(ai_player, opp_creature_y))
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
			const auto& scry = *this->match_.pending_scry;
			const std::string& cid = scry.cards.front();
			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.70f));
			const labrador::RectangleF panel(18.0f, 112.0f, 252.0f, 290.0f);
			draw_panel(list, panel, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(24.0f, 120.0f, 240.0f, 22.0f),
				"SCRY (" + std::to_string(scry.cards.size()) + " LEFT)", pal.accent);
			if (const rules::CardDef* def = this->catalog_.find(cid))
			{
				const labrador::RectangleF art_box(84.0f, 152.0f, 120.0f, 80.0f);
				draw_panel(list, art_box, card_accent_colour(*def, pal), pal.bg, 1.5f);
				assets->draw_card_art(list, resources, !def->art.empty() ? def->art : def->id,
					labrador::RectangleF(art_box.x + 2.0f, art_box.y + 2.0f, art_box.width - 4.0f, art_box.height - 4.0f));
				draw_centered_text(list, resources, mono_font,
					labrador::RectangleF(26.0f, 240.0f, 236.0f, 22.0f), def->name, pal.text);
				const std::string wrapped = resources.wrap_text(small_font, def->rules_text, 224.0f);
				draw_ui_text(list, small_font, wrapped,
					labrador::Vector2F(32.0f, 268.0f), pal.text_muted);
			}
			draw_button(list, resources, mono_font,
				labrador::RectangleF(28.0f, 344.0f, 110.0f, 44.0f), "KEEP TOP", pal, true, false, true);
			draw_button(list, resources, mono_font,
				labrador::RectangleF(150.0f, 344.0f, 110.0f, 44.0f), "BOTTOM", pal, true, false, false);
		}

		if (this->human_needs_forced_discard())
		{
			const int rem = this->match_.pending_discard->remaining;
			const labrador::RectangleF banner(24.0f, 356.0f + eh, 240.0f, 26.0f);
			draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
			draw_centered_text(list, resources, mono_font, banner,
				"DISCARD " + std::to_string(rem) + " CARD(S) - TAP HAND", pal.danger);
		}

		if (human_sac)
		{
			const int rem = this->match_.pending_sacrifice->remaining;
			const labrador::RectangleF banner(18.0f, 356.0f + eh, 252.0f, 26.0f);
			draw_panel(list, banner, pal.danger, pal.bg, 1.5f);
			draw_centered_text(list, resources, mono_font, banner,
				"SACRIFICE " + std::to_string(rem) + " - TAP BOARD", pal.danger);
		}

		if (human_fetch)
		{
			list.draw_rect(labrador::RectangleF(0.0f, 0.0f, logical_width, this->view_height_),
				labrador::Colour::black.premultiplied(0.70f));
			draw_panel(list, fetch_modal_frame, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, title_font,
				labrador::RectangleF(fetch_modal_frame.x, fetch_modal_frame.y + 10.0f,
					fetch_modal_frame.width, 22.0f),
				"FETCH BASIC LAND", pal.accent);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(fetch_modal_frame.x, fetch_modal_frame.y + 32.0f,
					fetch_modal_frame.width, 16.0f),
				"Enters tapped onto battlefield", pal.text_muted);

			const auto& colors = this->match_.pending_land_fetch->available_colors;
			const int n = static_cast<int>(colors.size());
			constexpr float btn_w = 38.0f;
			constexpr float btn_h = 44.0f;
			constexpr float gap = 8.0f;
			const float total_w = static_cast<float>(n) * btn_w + static_cast<float>(n - 1) * gap;
			const float start_x = std::floor((logical_width - total_w) * 0.5f);
			const float btn_y = fetch_modal_frame.y + 52.0f;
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
			draw_panel(list, puzzle_hint_overlay, pal.accent, pal.panel, 2.0f);
			draw_centered_text(list, resources, mono_font,
				labrador::RectangleF(puzzle_hint_overlay.x, puzzle_hint_overlay.y + 6.0f,
					puzzle_hint_overlay.width, 18.0f),
				"PUZZLE HINT", pal.accent);
			draw_clipped_text(
				list, small_font, this->puzzle_wrapped_hint_,
				labrador::RectangleF(puzzle_hint_overlay.x + 8.0f, puzzle_hint_overlay.y + 26.0f,
					puzzle_hint_overlay.width - 16.0f, puzzle_hint_overlay.height - 46.0f),
				labrador::Vector2F(std::floor(puzzle_hint_overlay.x + 10.0f),
					std::floor(puzzle_hint_overlay.y + 28.0f)),
				pal.text);
			draw_centered_text(list, resources, small_font,
				labrador::RectangleF(puzzle_hint_overlay.x, puzzle_hint_overlay.y + puzzle_hint_overlay.height - 18.0f,
					puzzle_hint_overlay.width, 14.0f),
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
				if (perm != nullptr &&
					perm->controller == human_player &&
					!def->activated_abilities.empty() &&
					rules::can_activate_ability(this->match_, this->catalog_, human_player, perm->instance_id, 0))
				{
					const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
					const labrador::RectangleF act_btn(24.0f, frame_y + 332.0f, 240.0f, 34.0f);
					const std::string& lbl = def->activated_abilities.front().label;
					draw_button(list, resources, mono_font, act_btn,
						truncate_text(resources, mono_font,
							"ACTIVATE: " + (lbl.empty() ? std::string("USE") : lbl), 228.0f),
						pal, true, false, true);
				}
			}
		}

		this->draw_nav_focus_ring(list);

		this->transition_.draw(
			list, logical_width, this->view_height_, this->session_->save.reduce_motion);
	}

	std::size_t DuelState::cursor_zone_count(CursorZone zone) const
	{
		const bool targeting_player =
			(this->targeting_hand_index_.has_value() ||
				(this->pending_cast_.active && this->pending_cast_.awaiting_target) ||
				this->activating_ability_.has_value() ||
				this->human_needs_trigger_target());
		const std::vector<rules::Target> legal = targeting_player
			? this->current_legal_targets()
			: std::vector<rules::Target>{};

		switch (zone)
		{
		case CursorZone::hand:
			return this->match_.players[human_player].hand.size();
		case CursorZone::player_board:
		{
			std::size_t n = this->compute_board_slots(human_player, plr_creature_y).size();
			if (targeting_player &&
				contains_target(legal, rules::Target{ rules::TargetKind::player, human_player }))
			{
				++n;
			}
			return n;
		}
		case CursorZone::opp_board:
		{
			std::size_t n = this->compute_board_slots(ai_player, opp_creature_y).size();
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
		const float eh = std::max(0.0f, this->view_height_ - logical_height);
		const bool targeting_player =
			(this->targeting_hand_index_.has_value() ||
				(this->pending_cast_.active && this->pending_cast_.awaiting_target) ||
				this->activating_ability_.has_value() ||
				this->human_needs_trigger_target());
		const std::vector<rules::Target> legal = targeting_player
			? this->current_legal_targets()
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
			const auto slots = this->compute_board_slots(human_player, plr_creature_y);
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
			return player_life_rect;
		}
		case CursorZone::opp_board:
		{
			const auto slots = this->compute_board_slots(ai_player, opp_creature_y);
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
			return opp_life_rect;
		}
		case CursorZone::controls:
		{
			switch (this->cursor_index_)
			{
			case 0u: return offset_rect_y(primary_btn, eh);
			case 1u: return offset_rect_y(ctrl_btn, eh);
			case 2u: return player_sup_btn_rect;
			case 3u: return player_gy_btn_rect;
			default: return menu_btn_rect;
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
		const bool start = ui.is_pressed(UiNavAction::start);

		if (!left && !right && !up && !down && !confirm && !cancel &&
			!alt_x && !alt_y && !tab_prev && !tab_next && !start)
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
				const bool can_act = insp_pid >= 0 &&
					rules::can_activate_ability(this->match_, this->catalog_, human_player, insp_pid, 0);
				this->close_inspector();
				if (can_act)
				{
					this->try_activate_human_ability(insp_pid, 0);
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
			if (cancel || alt_y)
			{
				this->show_menu_overlay_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (up)
			{
				this->menu_cursor_ = wrap_i(this->menu_cursor_, -1, 4);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (down)
			{
				this->menu_cursor_ = wrap_i(this->menu_cursor_, 1, 4);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				const std::array<labrador::RectangleF, 4> btns = {{
					menu_resume_btn, menu_settings_btn, menu_restart_btn, menu_concede_btn
				}};
				this->handle_menu_tap(rect_center(btns[static_cast<std::size_t>(std::clamp(this->menu_cursor_, 0, 3))]));
			}
			return;
		}

		// 3. Result screen
		if (rules::match_over(this->match_))
		{
			if (cancel)
			{
				this->leave_to_club_hall();
			}
			else if (left || right || up || down)
			{
				this->result_cursor_ = 1 - std::clamp(this->result_cursor_, 0, 1);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (confirm || start)
			{
				this->handle_result_tap(rect_center(
					this->result_cursor_ == 0 ? res_rematch_btn : res_hall_btn));
			}
			return;
		}

		// 4. Scry overlay
		if (this->human_needs_scry())
		{
			if (left || right)
			{
				this->scry_cursor_ = 1 - std::clamp(this->scry_cursor_, 0, 1);
				this->session_->audio.play_sfx(SfxId::ui_tap);
			}
			else if (start)
			{
				this->handle_scry_tap(rect_center(labrador::RectangleF(28.0f, 344.0f, 110.0f, 44.0f)));
			}
			else if (confirm)
			{
				const labrador::RectangleF target = (this->scry_cursor_ == 0)
					? labrador::RectangleF(28.0f, 344.0f, 110.0f, 44.0f)
					: labrador::RectangleF(150.0f, 344.0f, 110.0f, 44.0f);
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
				const float btn_y = fetch_modal_frame.y + 52.0f;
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
			this->cursor_zone_ = CursorZone::player_board;
			const auto slots = this->compute_board_slots(human_player, plr_creature_y);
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
				this->handle_forced_sacrifice_tap(rect_center(slots[this->cursor_index_].rect));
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
		if (this->pending_cast_.active && this->pending_cast_.awaiting_mode)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def == nullptr || def->modal_options.empty())
			{
				this->cancel_pending_cast();
				return;
			}
			const int count = static_cast<int>(def->modal_options.size());
			const int total = count + 1; // last entry = Cancel
			this->modal_cursor_ = std::clamp(this->modal_cursor_, 0, total - 1);
			if (cancel || alt_y)
			{
				this->cancel_pending_cast("Cast cancelled");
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
				const labrador::RectangleF r = (this->modal_cursor_ < count)
					? modal_option_rect(this->modal_cursor_, count)
					: modal_cancel_btn;
				this->handle_modal_picker_tap(rect_center(r));
			}
			return;
		}

		// 9. X-Stepper modal
		if (this->pending_cast_.active && this->pending_cast_.awaiting_x)
		{
			if (cancel)
			{
				this->cancel_pending_cast("Cast cancelled");
			}
			else if (left || down)
			{
				this->handle_x_stepper_tap(rect_center(x_minus_btn));
			}
			else if (right || up)
			{
				this->handle_x_stepper_tap(rect_center(x_plus_btn));
			}
			else if (alt_y)
			{
				this->handle_x_stepper_tap(rect_center(x_max_btn));
			}
			else if (confirm || start)
			{
				this->handle_x_stepper_tap(rect_center(x_cast_btn));
			}
			return;
		}

		// 10. Additional-cost sacrifice
		if (this->pending_cast_.active && this->pending_cast_.awaiting_sac_perm)
		{
			if (cancel || alt_y)
			{
				this->cancel_pending_cast("Cast cancelled");
				return;
			}
			this->cursor_zone_ = CursorZone::player_board;
			const auto slots = this->compute_board_slots(human_player, plr_creature_y);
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
		if (this->pending_cast_.active && this->pending_cast_.awaiting_discard_hand)
		{
			if (cancel || alt_y)
			{
				this->cancel_pending_cast("Cast cancelled");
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
			if (cancel || alt_y)
			{
				this->show_log_modal_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
			}
			else if (left || up)
			{
				this->handle_log_tap(rect_center(log_prev_btn));
			}
			else if (right || down)
			{
				this->handle_log_tap(rect_center(log_next_btn));
			}
			return;
		}

		// 14. Support modal (incl. Equip / Activate!)
		if (this->show_support_modal_)
		{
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
			else if (tab_prev)
			{
				this->handle_support_tap(rect_center(sup_tab_you_btn));
				this->sup_cursor_ = 0;
			}
			else if (tab_next)
			{
				this->handle_support_tap(rect_center(sup_tab_opp_btn));
				this->sup_cursor_ = 0;
			}
			else if (left && pages > 1)
			{
				this->handle_support_tap(rect_center(sup_prev_btn));
				this->sup_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_support_tap(rect_center(sup_next_btn));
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
				this->handle_support_tap(rect_center(gy_row_rect(this->sup_cursor_)));
			}
			return;
		}

		// 15. Graveyard modal (incl. Flashback!)
		if (this->show_graveyard_modal_)
		{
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
			else if (tab_prev)
			{
				this->handle_graveyard_tap(rect_center(gy_tab_you_btn));
				this->gy_cursor_ = 0;
			}
			else if (tab_next)
			{
				this->handle_graveyard_tap(rect_center(gy_tab_opp_btn));
				this->gy_cursor_ = 0;
			}
			else if (left && pages > 1)
			{
				this->handle_graveyard_tap(rect_center(gy_prev_btn));
				this->gy_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_graveyard_tap(rect_center(gy_next_btn));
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
				this->handle_graveyard_tap(rect_center(gy_row_rect(this->gy_cursor_)));
			}
			return;
		}

		// 16. Stack popup
		if (this->show_stack_popup_)
		{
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
				this->handle_stack_popup_tap(rect_center(stack_close_btn));
			}
			else if (left && pages > 1)
			{
				this->handle_stack_popup_tap(rect_center(stack_prev_btn));
				this->stack_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_stack_popup_tap(rect_center(stack_next_btn));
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
				if (this->counter_target_mode_ && visible > 0)
				{
					this->handle_stack_popup_tap(rect_center(stack_row_rect(this->stack_cursor_)));
				}
				else
				{
					this->handle_stack_popup_tap(rect_center(stack_close_btn));
				}
			}
			return;
		}

		// 17. Mixed token stack picker
		if (this->stack_picker_mode_ != StackPickerMode::none)
		{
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
				this->handle_stack_picker_tap(rect_center(picker_prev_btn));
				this->picker_cursor_ = 0;
			}
			else if (right && pages > 1)
			{
				this->handle_stack_picker_tap(rect_center(picker_next_btn));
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
				this->handle_stack_picker_tap(rect_center(picker_row_rect(this->picker_cursor_)));
			}
			return;
		}

		// 18. Mulligan overlay
		if (this->match_.phase == rules::Phase::mulligan)
		{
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
				this->handle_mulligan_tap(rect_center(mull_keep_btn));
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
					this->handle_mulligan_tap(rect_center(mull_keep_btn));
				}
				else if (!p0.mulligan_kept && this->mull_cursor_ == 1)
				{
					this->handle_mulligan_tap(rect_center(mull_redraw_btn));
				}
				else if (this->mull_cursor_ >= 2)
				{
					const int idx = this->mull_cursor_ - 2;
					const int row = idx / 4;
					const int col = idx % 4;
					const labrador::RectangleF card_rect(
						28.0f + static_cast<float>(col) * 58.0f,
						146.0f + static_cast<float>(row) * 102.0f,
						52.0f, 94.0f);
					this->handle_mulligan_tap(rect_center(card_rect));
				}
			}
			return;
		}

		// 19. Active Duel: zones (Hand <-> Player Board <-> Opponent Board <-> Controls)
		const bool is_targeting =
			this->human_needs_trigger_target() ||
			this->activating_ability_.has_value() ||
			this->equipping_perm_id_.has_value() ||
			(this->pending_cast_.active && this->pending_cast_.awaiting_target) ||
			this->targeting_hand_index_.has_value();

		if (cancel)
		{
			if (this->pending_cast_.active)
			{
				this->close_top_modal();
			}
			else if (this->activating_ability_.has_value())
			{
				this->activating_ability_.reset();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Ability cancelled");
			}
			else if (this->equipping_perm_id_.has_value())
			{
				this->equipping_perm_id_.reset();
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Equip cancelled");
			}
			else if (this->targeting_hand_index_.has_value())
			{
				this->targeting_hand_index_.reset();
				this->pending_primary_target_.reset();
				this->counter_target_mode_ = false;
				this->session_->audio.play_sfx(SfxId::ui_back);
				this->show_toast("Targeting cancelled");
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
				if (this->pending_cast_.active)
				{
					this->cancel_pending_cast("Cast cancelled");
				}
				else
				{
					this->activating_ability_.reset();
					this->equipping_perm_id_.reset();
					this->targeting_hand_index_.reset();
					this->pending_primary_target_.reset();
					this->counter_target_mode_ = false;
					this->session_->audio.play_sfx(SfxId::ui_back);
					this->show_toast("Targeting cancelled");
				}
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

		if (tab_next)
		{
			cycle_zone(1);
			return;
		}
		if (tab_prev)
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
				const int ctrl = (this->cursor_zone_ == CursorZone::player_board) ? human_player : ai_player;
				const float row_y = (ctrl == human_player) ? plr_creature_y : opp_creature_y;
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
			if (this->human_needs_trigger_target())
			{
				if (rect.has_value()) this->handle_trigger_target_tap(rect_center(*rect));
			}
			else if (this->activating_ability_.has_value())
			{
				if (rect.has_value()) this->handle_ability_target_tap(rect_center(*rect));
			}
			else if (this->equipping_perm_id_.has_value())
			{
				if (rect.has_value()) this->handle_equip_target_tap(rect_center(*rect));
			}
			else if ((this->pending_cast_.active && this->pending_cast_.awaiting_target) ||
				this->targeting_hand_index_.has_value())
			{
				if (rect.has_value()) this->handle_target_tap(rect_center(*rect));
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
			if (insp_pid >= 0 &&
				rules::can_activate_ability(this->match_, this->catalog_, human_player, insp_pid, 0))
			{
				const float frame_y = 76.0f + std::floor(std::max(0.0f, this->view_height_ - logical_height) * 0.5f);
				draw_focus_ring(list, labrador::RectangleF(24.0f, frame_y + 332.0f, 240.0f, 34.0f), pal, pulse);
			}
			return;
		}
		if (this->show_menu_overlay_)
		{
			const std::array<labrador::RectangleF, 4> btns = {{
				menu_resume_btn, menu_settings_btn, menu_restart_btn, menu_concede_btn
			}};
			draw_focus_ring(list, btns[static_cast<std::size_t>(std::clamp(this->menu_cursor_, 0, 3))], pal, pulse);
			return;
		}
		if (rules::match_over(this->match_))
		{
			draw_focus_ring(list, this->result_cursor_ == 0 ? res_rematch_btn : res_hall_btn, pal, pulse);
			return;
		}
		if (this->human_needs_scry())
		{
			draw_focus_ring(
				list,
				this->scry_cursor_ == 0
					? labrador::RectangleF(28.0f, 344.0f, 110.0f, 44.0f)
					: labrador::RectangleF(150.0f, 344.0f, 110.0f, 44.0f),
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
						fetch_modal_frame.y + 52.0f, btn_w, btn_h),
					pal, pulse);
			}
			return;
		}
		if (this->pending_cast_.active && this->pending_cast_.awaiting_mode)
		{
			const rules::CardDef* def = this->pending_cast_card_def();
			if (def != nullptr && !def->modal_options.empty())
			{
				const int count = static_cast<int>(def->modal_options.size());
				const int idx = std::clamp(this->modal_cursor_, 0, count);
				draw_focus_ring(
					list,
					idx < count ? modal_option_rect(idx, count) : modal_cancel_btn,
					pal, pulse);
			}
			return;
		}
		if (this->pending_cast_.active && this->pending_cast_.awaiting_x)
		{
			draw_focus_ring(list, x_cast_btn, pal, pulse);
			return;
		}
		if (this->show_rules_help_)
		{
			draw_focus_ring(list, help_close_btn, pal, pulse);
			return;
		}
		if (this->show_log_modal_)
		{
			draw_focus_ring(list, log_close_btn, pal, pulse);
			return;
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
				draw_focus_ring(list, gy_row_rect(std::clamp(this->sup_cursor_, 0, visible - 1)), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, sup_close_btn, pal, pulse);
			}
			return;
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
				draw_focus_ring(list, gy_row_rect(std::clamp(this->gy_cursor_, 0, visible - 1)), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, gy_close_btn, pal, pulse);
			}
			return;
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
				draw_focus_ring(list, stack_row_rect(std::clamp(this->stack_cursor_, 0, visible - 1)), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, stack_close_btn, pal, pulse);
			}
			return;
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
				draw_focus_ring(list, picker_row_rect(std::clamp(this->picker_cursor_, 0, visible - 1)), pal, pulse);
			}
			else
			{
				draw_focus_ring(list, picker_close_btn, pal, pulse);
			}
			return;
		}
		if (this->match_.phase == rules::Phase::mulligan)
		{
			const auto& p0 = this->match_.players[human_player];
			if (this->mull_cursor_ == 0 && !p0.mulligan_kept)
			{
				draw_focus_ring(list, mull_keep_btn, pal, pulse);
			}
			else if (this->mull_cursor_ == 1 && !p0.mulligan_kept)
			{
				draw_focus_ring(list, mull_redraw_btn, pal, pulse);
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
							146.0f + static_cast<float>(row) * 102.0f,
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
