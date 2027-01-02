#pragma once

#include "engine/audio/audio_device.h"
#include "engine/audio/audio_resources.h"
#include "engine/audio/sound_bank.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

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
	spire,
};

struct AdaptiveStemPair
{
	labrador::AudioResources::MusicHandle tension;
	labrador::AudioResources::MusicHandle low_life;

	bool operator==(const AdaptiveStemPair& other) const noexcept = default;
};

// Manages procedural retro chiptune SFX (synthesized into an in-memory
// SoundBank on init) and streamed BGM crossfading, gated behind Web Audio
// first-gesture unlock semantics.
class AudioManager
{
public:
	void init(labrador::AudioDevice* device, labrador::AudioResources* resources);
	void bind_music(labrador::AudioResources::MusicHandle club_bgm,
					labrador::AudioResources::MusicHandle duel_bgm,
					labrador::AudioResources::MusicHandle boss_bgm = {},
					labrador::AudioResources::MusicHandle cup_bgm = {},
					labrador::AudioResources::MusicHandle puzzle_bgm = {},
					labrador::AudioResources::MusicHandle victory_bgm = {},
					labrador::AudioResources::MusicHandle spire_bgm = {});
	void bind_adaptive_stems(BgmTrack track, labrador::AudioResources::MusicHandle tension,
							 labrador::AudioResources::MusicHandle low_life);
	void clear_adaptive_stems() noexcept;
	void set_adaptive_enabled(bool enabled) noexcept;
	bool adaptive_enabled() const noexcept;
	void set_adaptive_intensity(float tension, float low_life) noexcept;
	float tension_gain() const noexcept;
	float low_life_gain() const noexcept;
	labrador::AudioResources::MusicHandle resolve_music_handle(BgmTrack track) const noexcept;
	void apply_settings(float sfx_volume, float music_volume, bool muted);
	void apply_settings(float sfx_volume, float music_volume, bool sfx_muted, bool music_muted);
	void set_focus_muted(bool muted) noexcept;
	bool sfx_muted() const noexcept;
	bool music_muted() const noexcept;
	bool focus_muted() const noexcept;
	float duck_gain() const noexcept;
	void notify_user_gesture();
	bool unlocked() const noexcept;
	void play_sfx(SfxId id, float volume = 1.0f, float pitch = 0.0f);
	void reset_sfx_combo() noexcept;
	void request_bgm(BgmTrack track);
	BgmTrack desired_track() const noexcept
	{
		return this->desired_.track;
	}
	labrador::AudioResources::MusicHandle desired_override_handle() const noexcept
	{
		return this->desired_.override_handle;
	}
	std::string_view desired_override_stem() const noexcept
	{
		return this->desired_override_stem_;
	}
	void request_music(labrador::AudioResources::MusicHandle handle,
					   BgmTrack fallback_track = BgmTrack::club,
					   std::string_view override_stem = {});
	void reset_bgm_state();
	void update(float dt);

private:
	struct TrackSelection
	{
		BgmTrack track = BgmTrack::none;
		labrador::AudioResources::MusicHandle override_handle;

		bool is_empty() const noexcept
		{
			return this->track == BgmTrack::none && !this->override_handle.valid();
		}

		bool operator==(const TrackSelection& other) const noexcept = default;
	};

	static constexpr std::size_t sfx_count = 30;
	static_assert(static_cast<std::size_t>(SfxId::achievement_fanfare) + 1 == sfx_count);
	static constexpr std::size_t bgm_track_count = 8;
	static_assert(static_cast<std::size_t>(BgmTrack::spire) + 1 == bgm_track_count);
	static constexpr float crossfade_duration_sec = 0.35f;
	static constexpr float sfx_combo_decay_sec = 1.2f;
	static constexpr float adaptive_rise_rate = 0.65f;
	static constexpr float adaptive_fall_rate = 0.35f;

	labrador::AudioResources::SoundGroupHandle ensure_group(const char* name);
	labrador::AudioResources::MusicHandle
	resolve_selection_handle(const TrackSelection& selection) const noexcept;
	labrador::MusicStream* music_stream(BgmTrack track) const noexcept;
	labrador::MusicStream*
	stream_from_handle(labrador::AudioResources::MusicHandle handle) const noexcept;
	labrador::MusicStream* selection_stream(const TrackSelection& selection) const noexcept;
	const AdaptiveStemPair* stems_for_selection(const TrackSelection& selection) const noexcept;
	void start_selection_stems(const TrackSelection& selection) noexcept;
	void stop_selection_stems(const TrackSelection& selection,
							  const TrackSelection* keep_selection = nullptr) noexcept;
	void set_selection_stem_volumes(const TrackSelection& selection, float tension_vol,
									float low_life_vol,
									const TrackSelection* skip_selection = nullptr,
									bool force = false) noexcept;
	void assign_music_group(labrador::AudioResources::MusicHandle handle) noexcept;
	void trigger_duck(float target_gain, float hold_sec, float release_sec) noexcept;
	void reset_duck_state() noexcept;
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
	labrador::AudioResources::MusicHandle spire_bgm_;
	std::array<AdaptiveStemPair, bgm_track_count> adaptive_stems_{};

	float sfx_volume_ = 1.0f;
	float music_volume_ = 1.0f;
	bool sfx_muted_ = false;
	bool music_muted_ = false;
	bool focus_muted_ = false;
	bool unlocked_ = false;
	bool adaptive_enabled_ = true;

	float target_tension_ = 0.0f;
	float target_low_life_ = 0.0f;
	float smooth_tension_ = 0.0f;
	float smooth_low_life_ = 0.0f;
	float fade_out_tension_ = 0.0f;
	float fade_out_low_life_ = 0.0f;
	float last_tension_vol_ = -1.0f;
	float last_low_life_vol_ = -1.0f;

	float duck_gain_ = 1.0f;
	float duck_target_ = 1.0f;
	float duck_timer_ = 0.0f;
	float duck_hold_ = 0.0f;
	float duck_release_ = 0.0f;
	float sfx_combo_timer_ = 0.0f;
	int sfx_combo_step_ = 0;

	TrackSelection desired_;
	std::string desired_override_stem_;
	TrackSelection active_;
	TrackSelection fading_out_;
	float active_progress_ = 0.0f;
	float fade_out_progress_ = 0.0f;
	float active_gain_ = 0.0f;
	float fade_out_gain_ = 0.0f;
};
} // namespace manaclub::game
