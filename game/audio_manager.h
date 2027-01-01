#pragma once

#include "engine/audio/audio_device.h"
#include "engine/audio/audio_resources.h"
#include "engine/audio/sound_bank.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace manaclub::game
{
	enum class SfxId : std::uint8_t
	{
		ui_tap,
		ui_back,
		card_draw,
		land_tap,
		spell_cast,
		trigger_chime,
		hit_damage,
		creature_die,
		victory_fanfare,
		defeat_sting,
		booster_tear,
		card_flip,
		rare_reveal,
		combat_clash,
		shield_block,
		equip_clang,
		exile_whoosh,
		counter_shatter,
		scry_chime,
		ability_activate,
		door_step,
		trophy_fanfare,
		badge_jingle,
		puzzle_clear_jingle,
		saga_chime,
		cycling_swoosh,
		flashback_echo,
		modal_select,
		bounty_complete,
		achievement_fanfare,
	};

	enum class BgmTrack : std::uint8_t
	{
		none,
		club,
		duel,
		boss,
		cup,
		puzzle,
		victory,
	};

	// Manages procedural retro chiptune SFX (synthesized into an in-memory
	// SoundBank on init) and streamed BGM crossfading, gated behind Web Audio
	// first-gesture unlock semantics.
	class AudioManager
	{
	public:
		void init(labrador::AudioDevice* device, labrador::AudioResources* resources);
		void bind_music(
			labrador::AudioResources::MusicHandle club_bgm,
			labrador::AudioResources::MusicHandle duel_bgm,
			labrador::AudioResources::MusicHandle boss_bgm = {},
			labrador::AudioResources::MusicHandle cup_bgm = {},
			labrador::AudioResources::MusicHandle puzzle_bgm = {},
			labrador::AudioResources::MusicHandle victory_bgm = {});
		labrador::AudioResources::MusicHandle resolve_music_handle(BgmTrack track) const noexcept;
		void apply_settings(float sfx_volume, float music_volume, bool muted);
		void notify_user_gesture();
		bool unlocked() const noexcept;
		void play_sfx(SfxId id, float volume = 1.0f, float pitch = 0.0f);
		void request_bgm(BgmTrack track);
		void reset_bgm_state();
		void update(float dt);

	private:
		static constexpr std::size_t sfx_count = 30;
		static_assert(static_cast<std::size_t>(SfxId::achievement_fanfare) + 1 == sfx_count);
		static constexpr float crossfade_duration_sec = 0.35f;

		labrador::AudioResources::SoundGroupHandle ensure_group(const char* name);
		labrador::MusicStream* music_stream(BgmTrack track) const noexcept;
		void assign_music_group(labrador::AudioResources::MusicHandle handle) noexcept;
		void push_group_volumes() noexcept;
		void stop_bgm_tracks() noexcept;
		void apply_desired_bgm() noexcept;

		labrador::AudioDevice* device_ = nullptr;
		labrador::AudioResources* resources_ = nullptr;

		labrador::AudioResources::SoundBankHandle bank_handle_;
		labrador::AudioResources::SoundGroupHandle sfx_group_;
		labrador::AudioResources::SoundGroupHandle music_group_;
		std::array<labrador::SoundBank::WaveHandle, sfx_count> sfx_handles_{};

		labrador::AudioResources::MusicHandle club_bgm_;
		labrador::AudioResources::MusicHandle duel_bgm_;
		labrador::AudioResources::MusicHandle boss_bgm_;
		labrador::AudioResources::MusicHandle cup_bgm_;
		labrador::AudioResources::MusicHandle puzzle_bgm_;
		labrador::AudioResources::MusicHandle victory_bgm_;

		float sfx_volume_ = 1.0f;
		float music_volume_ = 1.0f;
		bool muted_ = false;
		bool unlocked_ = false;

		BgmTrack desired_track_ = BgmTrack::none;
		BgmTrack active_track_ = BgmTrack::none;
		BgmTrack fading_out_track_ = BgmTrack::none;
		float active_gain_ = 0.0f;
		float fade_out_gain_ = 0.0f;
	};
}
