#include "game/audio_manager.h"

#include "engine/audio/music_stream.h"
#include "engine/audio/wave_data.h"
#include "engine/core/registry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace manaclub::game
{
namespace
{
	constexpr int sample_rate = 22050;
	constexpr const char* sfx_bank_name = "manaclub_sfx";
	constexpr const char* sfx_group_name = "sfx";
	constexpr const char* music_group_name = "music";

	constexpr std::array<const char*, 30> sfx_names = {
		"ui_tap",		  "ui_back",		  "card_draw",
		"land_tap",		  "spell_cast",		  "trigger_chime",
		"hit_damage",	  "creature_die",	  "victory_fanfare",
		"defeat_sting",	  "booster_tear",	  "card_flip",
		"rare_reveal",	  "combat_clash",	  "shield_block",
		"equip_clang",	  "exile_whoosh",	  "counter_shatter",
		"scry_chime",	  "ability_activate", "door_step",
		"trophy_fanfare", "badge_jingle",	  "puzzle_clear_jingle",
		"saga_chime",	  "cycling_swoosh",	  "flashback_echo",
		"modal_select",	  "bounty_complete",  "achievement_fanfare",
	};
	static_assert(sfx_names.size() == static_cast<std::size_t>(SfxId::achievement_fanfare) + 1);

	constexpr float half_pi = 1.57079632679489661923f;
	constexpr std::array<int, 6> sfx_combo_semitones = {0, 2, 4, 7, 9, 12};

	constexpr bool is_combo_sfx(SfxId id) noexcept
	{
		return id == SfxId::card_draw || id == SfxId::trigger_chime || id == SfxId::hit_damage ||
			   id == SfxId::land_tap || id == SfxId::creature_die;
	}

	struct DuckSpec
	{
		float gain = 1.0f;
		float hold_sec = 0.0f;
		float release_sec = 0.0f;
	};

	constexpr DuckSpec duck_spec_for_sfx(SfxId id) noexcept
	{
		switch (id)
		{
		case SfxId::trophy_fanfare:
			return {0.18f, 1.40f, 0.45f};
		case SfxId::victory_fanfare:
			return {0.18f, 1.10f, 0.45f};
		case SfxId::defeat_sting:
			return {0.18f, 0.95f, 0.40f};
		case SfxId::achievement_fanfare:
			return {0.18f, 0.90f, 0.40f};
		case SfxId::badge_jingle:
			return {0.20f, 0.85f, 0.38f};
		case SfxId::puzzle_clear_jingle:
			return {0.22f, 0.75f, 0.35f};
		case SfxId::bounty_complete:
			return {0.30f, 0.50f, 0.30f};
		case SfxId::rare_reveal:
			return {0.45f, 0.40f, 0.30f};
		default:
			return {};
		}
	}

	float equal_power_gain(float progress) noexcept
	{
		const float clamped = std::clamp(progress, 0.0f, 1.0f);
		return std::sin(clamped * half_pi);
	}

	float sanitize_level(float value, float min_val, float max_val, float fallback) noexcept
	{
		if (std::isnan(value))
		{
			return fallback;
		}
		return std::clamp(value, min_val, max_val);
	}

	std::size_t seconds_to_frames(float seconds) noexcept
	{
		const float clamped = std::max(0.01f, seconds);
		return static_cast<std::size_t>(std::lround(static_cast<double>(clamped) * sample_rate));
	}

	float note_hz(int midi_note) noexcept
	{
		return static_cast<float>(440.0 *
								  std::pow(2.0, (static_cast<double>(midi_note) - 69.0) / 12.0));
	}

	float poly_blep(float t, float dt) noexcept
	{
		if (dt <= 0.0f || dt >= 0.5f)
		{
			return 0.0f;
		}
		if (t < dt)
		{
			t /= dt;
			return t + t - t * t - 1.0f;
		}
		if (t > 1.0f - dt)
		{
			t = (t - 1.0f) / dt;
			return t * t + t + t + 1.0f;
		}
		return 0.0f;
	}

	float square_wave(float phase, float duty = 0.5f, float dt = 0.0f) noexcept
	{
		const float wrapped = phase - std::floor(phase);
		float out = wrapped < duty ? 1.0f : -1.0f;
		if (dt > 0.0f)
		{
			out += poly_blep(wrapped, dt);
			float fell = wrapped - duty;
			if (fell < 0.0f)
			{
				fell += 1.0f;
			}
			out -= poly_blep(fell, dt);
		}
		return out;
	}

	float triangle_wave(float phase, float dt = 0.0f) noexcept
	{
		const float wrapped = phase - std::floor(phase);
		float out = 4.0f * std::fabs(wrapped - 0.5f) - 1.0f;
		if (dt > 0.0f && dt < 0.25f)
		{
			// Quadratic corner fillet (PolyBLAMP) removing slope-jump aliasing without spikes.
			const auto corner = [dt](float u) noexcept -> float
			{
				if (u < dt)
				{
					const float x = u / dt - 1.0f;
					return x * x * dt;
				}
				if (u > 1.0f - dt)
				{
					const float x = (u - 1.0f) / dt + 1.0f;
					return x * x * dt;
				}
				return 0.0f;
			};
			float half = wrapped + 0.5f;
			if (half >= 1.0f)
			{
				half -= 1.0f;
			}
			out += 2.0f * (corner(half) - corner(wrapped));
		}
		return out;
	}

	class NoiseGen
	{
	public:
		explicit NoiseGen(std::uint32_t seed) noexcept : state_(seed != 0 ? seed : 1u) {}

		float next() noexcept
		{
			// Deterministic xorshift32 noise in [-1, 1].
			std::uint32_t x = this->state_;
			x ^= x << 13u;
			x ^= x >> 17u;
			x ^= x << 5u;
			this->state_ = x;
			const float unit =
				static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x00800000u);
			return unit - 1.0f;
		}

		// 1-pole low-pass tilt filter softening Nyquist harshness on retro noise bursts.
		float next_tilted(float coeff = 0.45f) noexcept
		{
			const float raw = this->next();
			this->lp_ += coeff * (raw - this->lp_);
			return this->lp_;
		}

	private:
		std::uint32_t state_;
		float lp_ = 0.0f;
	};

	int16_t to_pcm16(float sample) noexcept
	{
		const float clamped = std::clamp(sample, -1.0f, 1.0f);
		return static_cast<int16_t>(std::lround(clamped * 32767.0f));
	}

	float envelope_ar(float t, float attack, float duration) noexcept
	{
		if (t < 0.0f || t >= duration)
		{
			return 0.0f;
		}
		if (attack > 0.0f && t < attack)
		{
			return t / attack;
		}
		const float tail = std::max(0.0001f, duration - attack);
		return 1.0f - (t - attack) / tail;
	}

	labrador::WaveData make_wave(const char* name, std::vector<int16_t> samples)
	{
		labrador::WaveData wave;
		wave.name = name;
		wave.encoding = labrador::WaveEncoding::pcm16;
		wave.channels = 1;
		wave.sample_rate = sample_rate;
		wave.loop_start = 0;
		wave.loop_length = 0;
		wave.samples = std::move(samples);
		return wave;
	}

	struct ArpeggioNote
	{
		int midi = 60;
		float start = 0.0f;
		float duration = 0.1f;
		float gain = 0.4f;
		float duty = 0.5f;
		bool use_triangle = false;
	};

	std::vector<int16_t> synth_arpeggio(float total_duration, const ArpeggioNote* notes,
										std::size_t note_count, float shimmer_gain = 0.0f,
										std::uint32_t noise_seed = 0x13579BDFu)
	{
		const std::size_t frames = seconds_to_frames(total_duration);
		std::vector<int16_t> pcm(frames, 0);
		std::vector<float> phases(note_count, 0.0f);
		NoiseGen noise(noise_seed);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);

		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			float mix = 0.0f;
			for (std::size_t n = 0; n < note_count; ++n)
			{
				const ArpeggioNote& note = notes[n];
				const float local_t = t - note.start;
				if (local_t < 0.0f || local_t >= note.duration)
				{
					continue;
				}
				const float freq = note_hz(note.midi);
				const float dt = freq * inv_sr;
				phases[n] += dt;
				const float env = std::pow(envelope_ar(local_t, 0.006f, note.duration), 1.15f);
				const float osc = note.use_triangle ? triangle_wave(phases[n], dt)
													: square_wave(phases[n], note.duty, dt);
				mix += osc * env * note.gain;
			}
			if (shimmer_gain > 0.0f)
			{
				const float s_env = envelope_ar(t, 0.02f, total_duration);
				mix += noise.next_tilted(0.45f) * shimmer_gain * s_env * s_env;
			}
			pcm[i] = to_pcm16(mix * 0.85f);
		}
		return pcm;
	}

	std::vector<int16_t> synth_ui_tap()
	{
		constexpr float duration = 0.05f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float freq = 980.0f - 280.0f * progress;
			const float dt = freq * inv_sr;
			phase += dt;
			const float env = envelope_ar(t, 0.003f, duration);
			const float sig =
				(0.7f * square_wave(phase, 0.25f, dt) + 0.3f * triangle_wave(phase, dt)) * env *
				env * 0.45f;
			pcm[i] = to_pcm16(sig);
		}
		return pcm;
	}

	std::vector<int16_t> synth_ui_back()
	{
		constexpr float duration = 0.07f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float freq = 520.0f - 220.0f * progress;
			const float dt = freq * inv_sr;
			phase += dt;
			const float env = envelope_ar(t, 0.004f, duration);
			const float sig =
				(0.6f * square_wave(phase, 0.5f, dt) + 0.4f * triangle_wave(phase, dt)) * env *
				0.42f;
			pcm[i] = to_pcm16(sig);
		}
		return pcm;
	}

	std::vector<int16_t> synth_card_draw()
	{
		constexpr float duration = 0.095f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(0x2468ACE1u);
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			// Mild low-pass noise sweep + gentle flick tone.
			const float filtered = noise.next_tilted(0.45f);
			const float whoosh_env = std::sin(progress * 3.14159265f);
			const float freq = 320.0f + 460.0f * progress;
			const float dt = freq * inv_sr;
			phase += dt;
			const float flick_env = envelope_ar(t, 0.005f, 0.045f);
			const float sig =
				filtered * whoosh_env * 0.42f + triangle_wave(phase, dt) * flick_env * 0.22f;
			pcm[i] = to_pcm16(sig);
		}
		return pcm;
	}

	std::vector<int16_t> synth_land_tap()
	{
		constexpr float duration = 0.09f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float freq = 260.0f - 110.0f * progress;
			const float dt = freq * inv_sr;
			phase += dt;
			const float env = std::pow(envelope_ar(t, 0.004f, duration), 1.4f);
			const float sig = (0.75f * triangle_wave(phase, dt) +
							   0.25f * square_wave(phase * 2.0f, 0.25f, dt * 2.0f)) *
							  env * 0.55f;
			pcm[i] = to_pcm16(sig);
		}
		return pcm;
	}

	std::vector<int16_t> synth_spell_cast()
	{
		constexpr float duration = 0.24f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(0x9E3779B9u);
		float phase1 = 0.0f;
		float phase2 = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float f1 = 290.0f * std::pow(3.2f, progress);
			const float f2 = f1 * 1.498f; // fifth shimmer
			const float dt1 = f1 * inv_sr;
			const float dt2 = f2 * inv_sr;
			phase1 += dt1;
			phase2 += dt2;
			const float env = envelope_ar(t, 0.015f, duration);
			const float osc = 0.55f * square_wave(phase1, 0.25f, dt1) +
							  0.30f * triangle_wave(phase2, dt2) +
							  0.15f * noise.next_tilted(0.50f) * (1.0f - 0.5f * progress);
			pcm[i] = to_pcm16(osc * env * 0.48f);
		}
		return pcm;
	}

	std::vector<int16_t> synth_trigger_chime()
	{
		constexpr std::array<ArpeggioNote, 2> notes = {{
			{76, 0.00f, 0.14f, 0.34f, 0.25f, false}, // E5
			{83, 0.06f, 0.18f, 0.38f, 0.50f, true},	 // B5
		}};
		return synth_arpeggio(0.24f, notes.data(), notes.size());
	}

	std::vector<int16_t> synth_hit_damage()
	{
		constexpr float duration = 0.16f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(0xCAFEBABEu);
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float freq = 185.0f * std::pow(0.32f, progress);
			const float dt = freq * inv_sr;
			phase += dt;
			const float env = std::pow(envelope_ar(t, 0.002f, duration), 1.5f);
			const float punch = square_wave(phase, 0.5f, dt) * 0.55f;
			const float crunch =
				noise.next_tilted(0.50f) * std::max(0.0f, 1.0f - progress * 2.2f) * 0.65f;
			pcm[i] = to_pcm16((punch + crunch) * env * 0.62f);
		}
		return pcm;
	}

	std::vector<int16_t> synth_creature_die()
	{
		constexpr float duration = 0.28f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(0xDEADBEEFu);
		float phase = 0.0f;
		float held_noise = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float freq = 340.0f * std::pow(0.22f, progress);
			const float dt = freq * inv_sr;
			phase += dt;
			// Sample-and-hold stepped noise for retro crunch.
			if ((i % 4u) == 0u)
			{
				held_noise = noise.next_tilted(0.50f);
			}
			const float env = std::pow(envelope_ar(t, 0.004f, duration), 1.25f);
			const float sig =
				(0.5f * square_wave(phase, 0.5f, dt) + 0.5f * held_noise) * env * 0.52f;
			pcm[i] = to_pcm16(sig);
		}
		return pcm;
	}

	struct JingleNote
	{
		int midi = 60;
		float start = 0.0f;
		float duration = 0.1f;
		float gain = 0.3f;
		float duty = 0.25f;
		bool use_triangle = false;
		float attack = 0.005f;
		float decay_power = 1.15f;
		float vibrato_hz = 0.0f;
		float vibrato_semitones = 0.0f;
	};

	std::vector<int16_t> synth_jingle(float total_duration, const JingleNote* notes,
									  std::size_t note_count, float shimmer_gain = 0.0f,
									  float shimmer_start = 0.0f,
									  std::uint32_t noise_seed = 0x24681357u)
	{
		constexpr float two_pi = 6.28318530717958647692f;
		const std::size_t frames = seconds_to_frames(total_duration);
		std::vector<int16_t> pcm(frames, 0);
		std::vector<float> phases(note_count, 0.0f);
		std::vector<float> base_freqs(note_count, 0.0f);
		for (std::size_t n = 0; n < note_count; ++n)
		{
			base_freqs[n] = note_hz(notes[n].midi);
		}

		NoiseGen noise(noise_seed);
		float prev_noise = 0.0f;
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		const float fade_out_len = std::min(0.012f, total_duration * 0.2f);

		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			float mix = 0.0f;
			for (std::size_t n = 0; n < note_count; ++n)
			{
				const JingleNote& note = notes[n];
				const float local_t = t - note.start;
				if (local_t < 0.0f || local_t >= note.duration)
				{
					continue;
				}
				float freq = base_freqs[n];
				if (note.vibrato_semitones > 0.0f && note.vibrato_hz > 0.0f)
				{
					const float vib_ramp = std::min(1.0f, local_t / 0.06f);
					const float semitones = note.vibrato_semitones * vib_ramp *
											std::sin(two_pi * note.vibrato_hz * local_t);
					freq *= std::pow(2.0f, semitones / 12.0f);
				}
				const float dt = freq * inv_sr;
				phases[n] += dt;
				const float env =
					std::pow(envelope_ar(local_t, note.attack, note.duration), note.decay_power);
				const float osc = note.use_triangle ? triangle_wave(phases[n], dt)
													: square_wave(phases[n], note.duty, dt);
				mix += osc * env * note.gain;
			}
			if (shimmer_gain > 0.0f && t >= shimmer_start)
			{
				const float shimmer_dur = std::max(0.01f, total_duration - shimmer_start);
				const float s_env = envelope_ar(t - shimmer_start, 0.018f, shimmer_dur);
				const float raw = noise.next_tilted(0.60f);
				const float hp = raw - 0.65f * prev_noise;
				prev_noise = raw;
				mix += hp * shimmer_gain * s_env * s_env;
			}
			const float tail_remaining = total_duration - t;
			const float master_fade = tail_remaining < fade_out_len
										  ? std::max(0.0f, tail_remaining / fade_out_len)
										  : 1.0f;
			pcm[i] = to_pcm16(mix * 0.78f * master_fade);
		}
		return pcm;
	}

	std::vector<int16_t> synth_victory_fanfare()
	{
		// Original bright C-major club victory melody with triangle bass walk.
		constexpr std::array<JingleNote, 16> notes = {{
			// Opening triad climb
			{72, 0.00f, 0.09f, 0.28f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // C5
			{48, 0.00f, 0.16f, 0.26f, 0.50f, true, 0.006f, 1.10f, 0.0f, 0.0f},	// C3 bass
			{76, 0.09f, 0.09f, 0.28f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // E5
			{79, 0.18f, 0.09f, 0.30f, 0.25f, false, 0.004f, 1.10f, 0.0f, 0.0f}, // G5
			{55, 0.18f, 0.09f, 0.24f, 0.50f, true, 0.005f, 1.15f, 0.0f, 0.0f},	// G3 bass
			// IV lift -> cadential walk
			{81, 0.27f, 0.14f, 0.32f, 0.25f, false, 0.005f, 1.05f, 0.0f, 0.0f}, // A5
			{53, 0.27f, 0.14f, 0.25f, 0.50f, true, 0.006f, 1.10f, 0.0f, 0.0f},	// F3 bass
			{79, 0.41f, 0.11f, 0.28f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // G5
			{52, 0.41f, 0.11f, 0.23f, 0.50f, true, 0.005f, 1.15f, 0.0f, 0.0f},	// E3 bass
			{77, 0.52f, 0.10f, 0.28f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // F5
			{50, 0.52f, 0.10f, 0.23f, 0.50f, true, 0.005f, 1.15f, 0.0f, 0.0f},	// D3 bass
			{79, 0.62f, 0.10f, 0.30f, 0.25f, false, 0.004f, 1.10f, 0.0f, 0.0f}, // G5
			{55, 0.62f, 0.10f, 0.25f, 0.50f, true, 0.005f, 1.10f, 0.0f, 0.0f},	// G3 bass
			// Tonic chord ring with sparkle arpeggio
			{84, 0.72f, 0.62f, 0.30f, 0.50f, false, 0.006f, 1.00f, 5.8f, 0.14f}, // C6 lead
			{79, 0.76f, 0.54f, 0.18f, 0.25f, false, 0.008f, 1.10f, 0.0f, 0.0f},	 // G5 harm
			{48, 0.72f, 0.62f, 0.28f, 0.50f, true, 0.008f, 1.05f, 0.0f, 0.0f},	 // C3 bass
		}};
		return synth_jingle(1.36f, notes.data(), notes.size());
	}

	std::vector<int16_t> synth_defeat_sting()
	{
		// Original descending A-minor cadence with gentle triangle bass.
		constexpr std::array<JingleNote, 11> notes = {{
			{76, 0.00f, 0.19f, 0.29f, 0.50f, false, 0.006f, 1.15f, 0.0f, 0.0f},	 // E5
			{57, 0.00f, 0.19f, 0.26f, 0.50f, true, 0.008f, 1.10f, 0.0f, 0.0f},	 // A3 bass
			{74, 0.19f, 0.19f, 0.28f, 0.50f, false, 0.006f, 1.15f, 0.0f, 0.0f},	 // D5
			{55, 0.19f, 0.19f, 0.25f, 0.50f, true, 0.008f, 1.10f, 0.0f, 0.0f},	 // G3 bass
			{72, 0.38f, 0.19f, 0.27f, 0.50f, false, 0.006f, 1.20f, 0.0f, 0.0f},	 // C5
			{53, 0.38f, 0.19f, 0.25f, 0.50f, true, 0.008f, 1.10f, 0.0f, 0.0f},	 // F3 bass
			{71, 0.57f, 0.17f, 0.27f, 0.50f, false, 0.006f, 1.20f, 0.0f, 0.0f},	 // B4
			{52, 0.57f, 0.17f, 0.25f, 0.50f, true, 0.008f, 1.10f, 0.0f, 0.0f},	 // E3 bass
			{69, 0.74f, 0.44f, 0.28f, 0.50f, false, 0.010f, 1.10f, 4.4f, 0.16f}, // A4 final
			{60, 0.74f, 0.40f, 0.16f, 0.25f, false, 0.012f, 1.20f, 0.0f, 0.0f},	 // C4 minor 3rd
			{45, 0.74f, 0.44f, 0.30f, 0.50f, true, 0.010f, 1.05f, 0.0f, 0.0f},	 // A2 bass
		}};
		return synth_jingle(1.20f, notes.data(), notes.size());
	}

	std::vector<int16_t> synth_booster_tear()
	{
		constexpr float duration = 0.26f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(0x55AA33CCu);
		float prev = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float raw = noise.next_tilted(0.65f);
			// High-pass rip texture with subtle periodic stutter.
			const float hp = raw - 0.7f * prev;
			prev = raw;
			const float flutter = 0.65f + 0.35f * std::sin(t * 210.0f);
			const float env = envelope_ar(t, 0.012f, duration) * (0.75f + 0.25f * progress);
			pcm[i] = to_pcm16(hp * flutter * env * 0.45f);
		}
		return pcm;
	}

	std::vector<int16_t> synth_card_flip()
	{
		constexpr float duration = 0.08f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(0x11223344u);
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float progress = t / duration;
			const float freq = 620.0f + 520.0f * progress;
			const float dt = freq * inv_sr;
			phase += dt;
			const float snap_env = envelope_ar(t, 0.002f, 0.032f);
			const float tone_env = envelope_ar(t, 0.005f, duration);
			const float sig = noise.next_tilted(0.50f) * snap_env * 0.45f +
							  triangle_wave(phase, dt) * tone_env * 0.30f;
			pcm[i] = to_pcm16(sig);
		}
		return pcm;
	}

	std::vector<int16_t> synth_rare_reveal()
	{
		constexpr std::array<ArpeggioNote, 6> notes = {{
			{72, 0.00f, 0.14f, 0.24f, 0.125f, false}, // C5
			{76, 0.06f, 0.14f, 0.24f, 0.125f, false}, // E5
			{79, 0.12f, 0.16f, 0.26f, 0.125f, false}, // G5
			{84, 0.18f, 0.32f, 0.30f, 0.25f, false},  // C6
			{88, 0.24f, 0.30f, 0.24f, 0.25f, true},	  // E6
			{91, 0.30f, 0.26f, 0.22f, 0.125f, true},  // G6
		}};
		return synth_arpeggio(0.56f, notes.data(), notes.size(), 0.08f, 0x7F4A7C15u);
	}

	std::vector<int16_t> synth_sweep(float f0, float f1, float duration, float gain, float duty,
									 float noise_mix, std::uint32_t seed)
	{
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(seed);
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float p = t / duration;
			const float freq = f0 + (f1 - f0) * p;
			const float dt = freq * inv_sr;
			phase += dt;
			const float env = envelope_ar(t, 0.005f, duration);
			const float tone = square_wave(phase, duty, dt) * (1.0f - noise_mix) +
							   noise.next_tilted(0.45f) * noise_mix;
			pcm[i] = to_pcm16(tone * env * gain);
		}
		return pcm;
	}

	std::vector<int16_t> synth_trophy_fanfare()
	{
		// Grand original D-major championship fanfare with pulse arpeggio and bass harmony.
		constexpr std::array<JingleNote, 18> notes = {{
			// Phrase 1: brisk brassy D-major call
			{62, 0.00f, 0.08f, 0.26f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // D4
			{50, 0.00f, 0.24f, 0.24f, 0.50f, true, 0.006f, 1.10f, 0.0f, 0.0f},	// D3 bass
			{66, 0.08f, 0.08f, 0.27f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // F#4
			{69, 0.16f, 0.08f, 0.28f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // A4
			{74, 0.24f, 0.20f, 0.31f, 0.25f, false, 0.005f, 1.05f, 0.0f, 0.0f}, // D5
			{50, 0.24f, 0.20f, 0.24f, 0.50f, true, 0.006f, 1.10f, 0.0f, 0.0f},	// D3 bass
			{57, 0.24f, 0.20f, 0.16f, 0.25f, false, 0.006f, 1.15f, 0.0f, 0.0f}, // A3 fifth
			// Phrase 2: rising B-minor -> G -> A turn
			{76, 0.44f, 0.12f, 0.28f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // E5
			{47, 0.44f, 0.24f, 0.24f, 0.50f, true, 0.006f, 1.10f, 0.0f, 0.0f},	// B2 bass
			{78, 0.56f, 0.12f, 0.29f, 0.25f, false, 0.004f, 1.12f, 0.0f, 0.0f}, // F#5
			{79, 0.68f, 0.12f, 0.30f, 0.25f, false, 0.004f, 1.10f, 0.0f, 0.0f}, // G5
			{55, 0.68f, 0.12f, 0.24f, 0.50f, true, 0.005f, 1.10f, 0.0f, 0.0f},	// G3 bass
			{81, 0.80f, 0.12f, 0.32f, 0.25f, false, 0.004f, 1.08f, 0.0f, 0.0f}, // A5
			{57, 0.80f, 0.12f, 0.25f, 0.50f, true, 0.005f, 1.10f, 0.0f, 0.0f},	// A3 bass
			// Phrase 3: soaring tonic chord + shimmering arpeggio tail
			{86, 0.92f, 0.72f, 0.28f, 0.50f, false, 0.006f, 1.00f, 6.0f, 0.15f}, // D6 lead
			{50, 0.92f, 0.72f, 0.28f, 0.50f, true, 0.008f, 1.05f, 0.0f, 0.0f},	 // D3 bass
			{69, 0.92f, 0.68f, 0.15f, 0.25f, false, 0.008f, 1.12f, 0.0f, 0.0f},	 // A4 harm
			{90, 1.16f, 0.48f, 0.18f, 0.125f, true, 0.010f, 1.10f, 0.0f, 0.0f},	 // F#6 sparkle
		}};
		return synth_jingle(1.68f, notes.data(), notes.size(), 0.045f, 0.92f, 0x3A5C7E91u);
	}

	std::vector<int16_t> synth_badge_jingle()
	{
		// Bright original F-major emblem chime with 12.5% pulse lead & sparkle tail.
		constexpr std::array<JingleNote, 11> notes = {{
			{77, 0.00f, 0.09f, 0.27f, 0.125f, false, 0.004f, 1.18f, 0.0f, 0.0f}, // F5
			{53, 0.00f, 0.24f, 0.25f, 0.50f, true, 0.006f, 1.10f, 0.0f, 0.0f},	 // F3 bass
			{79, 0.09f, 0.09f, 0.27f, 0.125f, false, 0.004f, 1.18f, 0.0f, 0.0f}, // G5
			{81, 0.18f, 0.09f, 0.28f, 0.125f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // A5
			{84, 0.27f, 0.14f, 0.30f, 0.25f, false, 0.005f, 1.10f, 0.0f, 0.0f},	 // C6
			{60, 0.27f, 0.14f, 0.23f, 0.50f, true, 0.006f, 1.12f, 0.0f, 0.0f},	 // C4 bass
			{81, 0.41f, 0.11f, 0.26f, 0.125f, false, 0.004f, 1.15f, 0.0f, 0.0f}, // A5
			{89, 0.52f, 0.52f, 0.27f, 0.25f, false, 0.006f, 1.00f, 6.2f, 0.12f}, // F6 lead
			{72, 0.52f, 0.48f, 0.15f, 0.25f, false, 0.008f, 1.12f, 0.0f, 0.0f},	 // C5 harm
			{53, 0.52f, 0.52f, 0.26f, 0.50f, true, 0.008f, 1.05f, 0.0f, 0.0f},	 // F3 bass
			{84, 0.64f, 0.38f, 0.16f, 0.125f, true, 0.008f, 1.15f, 0.0f, 0.0f},	 // C6 bell
		}};
		return synth_jingle(1.06f, notes.data(), notes.size(), 0.035f, 0.52f, 0x51A7C3D9u);
	}

	std::vector<int16_t> synth_puzzle_clear_jingle()
	{
		// Brisk original G-major "eureka" staccato run resolving to a bright triad.
		constexpr std::array<JingleNote, 13> notes = {{
			{67, 0.000f, 0.075f, 0.26f, 0.25f, false, 0.004f, 1.25f, 0.0f, 0.0f},  // G4
			{55, 0.000f, 0.150f, 0.23f, 0.50f, true, 0.005f, 1.15f, 0.0f, 0.0f},   // G3 bass
			{71, 0.075f, 0.075f, 0.26f, 0.25f, false, 0.004f, 1.25f, 0.0f, 0.0f},  // B4
			{74, 0.150f, 0.075f, 0.27f, 0.25f, false, 0.004f, 1.22f, 0.0f, 0.0f},  // D5
			{76, 0.225f, 0.075f, 0.28f, 0.25f, false, 0.004f, 1.20f, 0.0f, 0.0f},  // E5
			{48, 0.225f, 0.075f, 0.22f, 0.50f, true, 0.005f, 1.15f, 0.0f, 0.0f},   // C3 bass
			{78, 0.300f, 0.075f, 0.29f, 0.25f, false, 0.004f, 1.20f, 0.0f, 0.0f},  // F#5
			{50, 0.300f, 0.150f, 0.23f, 0.50f, true, 0.005f, 1.15f, 0.0f, 0.0f},   // D3 bass
			{74, 0.375f, 0.075f, 0.25f, 0.125f, false, 0.004f, 1.25f, 0.0f, 0.0f}, // D5 bounce
			{79, 0.450f, 0.470f, 0.28f, 0.25f, false, 0.005f, 1.00f, 5.6f, 0.12f}, // G5 ring
			{83, 0.450f, 0.430f, 0.18f, 0.50f, true, 0.008f, 1.08f, 0.0f, 0.0f},   // B5 3rd
			{55, 0.450f, 0.470f, 0.26f, 0.50f, true, 0.006f, 1.05f, 0.0f, 0.0f},   // G3 bass
			{86, 0.540f, 0.360f, 0.15f, 0.125f, false, 0.006f, 1.18f, 0.0f, 0.0f}, // D6 ping
		}};
		return synth_jingle(0.94f, notes.data(), notes.size());
	}

	std::vector<int16_t> synth_saga_chime()
	{
		// Ascending D-major harp/bell shimmer for Saga chapter triggers.
		constexpr std::array<ArpeggioNote, 4> notes = {{
			{74, 0.00f, 0.24f, 0.25f, 0.50f, true},	  // D5
			{78, 0.07f, 0.24f, 0.24f, 0.25f, false},  // F#5
			{81, 0.14f, 0.24f, 0.26f, 0.50f, true},	  // A5
			{86, 0.21f, 0.25f, 0.28f, 0.125f, false}, // D6
		}};
		return synth_arpeggio(0.46f, notes.data(), notes.size(), 0.03f, 0x5A6AC41Eu);
	}

	std::vector<int16_t> synth_cycling_swoosh()
	{
		// Crisp filtered card-swap swoosh with brisk upward flick.
		constexpr float duration = 0.14f;
		const std::size_t frames = seconds_to_frames(duration);
		std::vector<int16_t> pcm(frames);
		const float inv_sr = 1.0f / static_cast<float>(sample_rate);
		NoiseGen noise(0xC7C11955u);
		float prev = 0.0f;
		float phase = 0.0f;
		for (std::size_t i = 0; i < frames; ++i)
		{
			const float t = static_cast<float>(i) * inv_sr;
			const float p = t / duration;
			const float raw = noise.next_tilted(0.50f);
			const float band = (0.45f * prev + 0.55f * raw) * (1.0f - 0.35f * p);
			prev = raw;
			const float swoosh_env = std::sin(p * 3.14159265f);
			const float freq = 420.0f + 780.0f * p * p;
			const float dt = freq * inv_sr;
			phase += dt;
			const float flick_env = envelope_ar(t, 0.01f, duration);
			const float sig =
				band * swoosh_env * 0.42f + triangle_wave(phase, dt) * flick_env * 0.24f;
			pcm[i] = to_pcm16(sig);
		}
		return pcm;
	}

	std::vector<int16_t> synth_flashback_echo()
	{
		// Ghostly decaying two-tap memory echo for graveyard Flashback casts.
		constexpr std::array<JingleNote, 5> notes = {{
			{79, 0.00f, 0.14f, 0.26f, 0.25f, false, 0.008f, 1.25f, 0.0f, 0.0f}, // G5
			{74, 0.05f, 0.18f, 0.24f, 0.50f, true, 0.008f, 1.20f, 0.0f, 0.0f},	// D5
			{79, 0.13f, 0.13f, 0.16f, 0.25f, false, 0.006f, 1.35f, 0.0f, 0.0f}, // echo 1 G5
			{74, 0.18f, 0.16f, 0.14f, 0.50f, true, 0.006f, 1.35f, 0.0f, 0.0f},	// echo 1 D5
			{74, 0.27f, 0.11f, 0.09f, 0.50f, true, 0.005f, 1.45f, 0.0f, 0.0f},	// echo 2 D5
		}};
		return synth_jingle(0.38f, notes.data(), notes.size(), 0.04f, 0.0f, 0xF1A54BECu);
	}

	std::vector<int16_t> synth_modal_select()
	{
		// Warm crisp double-pip selection chime for modal choices.
		constexpr std::array<ArpeggioNote, 2> notes = {{
			{84, 0.00f, 0.055f, 0.28f, 0.50f, true},   // C6
			{91, 0.045f, 0.065f, 0.26f, 0.25f, false}, // G6
		}};
		return synth_arpeggio(0.11f, notes.data(), notes.size());
	}

	std::vector<int16_t> synth_bounty_complete()
	{
		// Upbeat brisk E-major bounty completion pop with punchy triangle bass.
		constexpr std::array<JingleNote, 6> notes = {{
			{76, 0.00f, 0.08f, 0.27f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f},	 // E5
			{52, 0.00f, 0.16f, 0.25f, 0.50f, true, 0.005f, 1.10f, 0.0f, 0.0f},	 // E3 bass
			{80, 0.08f, 0.08f, 0.28f, 0.25f, false, 0.004f, 1.15f, 0.0f, 0.0f},	 // G#5
			{83, 0.16f, 0.09f, 0.29f, 0.25f, false, 0.004f, 1.12f, 0.0f, 0.0f},	 // B5
			{88, 0.25f, 0.41f, 0.30f, 0.25f, false, 0.005f, 1.05f, 5.2f, 0.10f}, // E6 ring
			{52, 0.25f, 0.41f, 0.24f, 0.50f, true, 0.006f, 1.08f, 0.0f, 0.0f},	 // E3 bass
		}};
		return synth_jingle(0.68f, notes.data(), notes.size(), 0.03f, 0.25f, 0xB0071C0Du);
	}

	std::vector<int16_t> synth_achievement_fanfare()
	{
		// Sparkling compact A-major fanfare for Achievement unlocks.
		constexpr std::array<JingleNote, 10> notes = {{
			{69, 0.00f, 0.07f, 0.24f, 0.125f, false, 0.004f, 1.20f, 0.0f, 0.0f}, // A4
			{57, 0.00f, 0.21f, 0.24f, 0.50f, true, 0.005f, 1.10f, 0.0f, 0.0f},	 // A3 bass
			{73, 0.07f, 0.07f, 0.25f, 0.125f, false, 0.004f, 1.20f, 0.0f, 0.0f}, // C#5
			{76, 0.14f, 0.07f, 0.26f, 0.125f, false, 0.004f, 1.18f, 0.0f, 0.0f}, // E5
			{81, 0.21f, 0.14f, 0.29f, 0.25f, false, 0.004f, 1.12f, 0.0f, 0.0f},	 // A5
			{85, 0.35f, 0.14f, 0.28f, 0.25f, false, 0.004f, 1.12f, 0.0f, 0.0f},	 // C#6
			{88, 0.49f, 0.61f, 0.30f, 0.50f, false, 0.006f, 1.02f, 5.8f, 0.12f}, // E6 lead
			{81, 0.49f, 0.56f, 0.17f, 0.25f, false, 0.008f, 1.10f, 0.0f, 0.0f},	 // A5 harm
			{57, 0.49f, 0.61f, 0.26f, 0.50f, true, 0.008f, 1.05f, 0.0f, 0.0f},	 // A3 bass
			{93, 0.63f, 0.44f, 0.16f, 0.125f, true, 0.008f, 1.15f, 0.0f, 0.0f},	 // A6 sparkle
		}};
		return synth_jingle(1.12f, notes.data(), notes.size(), 0.04f, 0.49f, 0xAC41E7E0u);
	}

	std::vector<int16_t> synth_sfx(SfxId id)
	{
		switch (id)
		{
		case SfxId::ui_tap:
			return synth_ui_tap();
		case SfxId::ui_back:
			return synth_ui_back();
		case SfxId::card_draw:
			return synth_card_draw();
		case SfxId::land_tap:
			return synth_land_tap();
		case SfxId::spell_cast:
			return synth_spell_cast();
		case SfxId::trigger_chime:
			return synth_trigger_chime();
		case SfxId::hit_damage:
			return synth_hit_damage();
		case SfxId::creature_die:
			return synth_creature_die();
		case SfxId::victory_fanfare:
			return synth_victory_fanfare();
		case SfxId::defeat_sting:
			return synth_defeat_sting();
		case SfxId::booster_tear:
			return synth_booster_tear();
		case SfxId::card_flip:
			return synth_card_flip();
		case SfxId::rare_reveal:
			return synth_rare_reveal();
		case SfxId::combat_clash:
			return synth_sweep(420.0f, 90.0f, 0.14f, 0.56f, 0.5f, 0.55f, 0x1313u);
		case SfxId::shield_block:
			return synth_sweep(260.0f, 180.0f, 0.10f, 0.44f, 0.25f, 0.20f, 0x1414u);
		case SfxId::equip_clang:
			return synth_sweep(980.0f, 1380.0f, 0.16f, 0.34f, 0.125f, 0.08f, 0x1515u);
		case SfxId::exile_whoosh:
			return synth_sweep(880.0f, 120.0f, 0.24f, 0.40f, 0.25f, 0.45f, 0x1616u);
		case SfxId::counter_shatter:
			return synth_sweep(1240.0f, 220.0f, 0.20f, 0.48f, 0.5f, 0.65f, 0x1717u);
		case SfxId::scry_chime:
			return synth_sweep(660.0f, 990.0f, 0.15f, 0.28f, 0.125f, 0.0f, 0x1818u);
		case SfxId::ability_activate:
			return synth_sweep(330.0f, 760.0f, 0.16f, 0.36f, 0.25f, 0.10f, 0x1919u);
		case SfxId::door_step:
			return synth_sweep(220.0f, 140.0f, 0.07f, 0.32f, 0.5f, 0.15f, 0x2020u);
		case SfxId::trophy_fanfare:
			return synth_trophy_fanfare();
		case SfxId::badge_jingle:
			return synth_badge_jingle();
		case SfxId::puzzle_clear_jingle:
			return synth_puzzle_clear_jingle();
		case SfxId::saga_chime:
			return synth_saga_chime();
		case SfxId::cycling_swoosh:
			return synth_cycling_swoosh();
		case SfxId::flashback_echo:
			return synth_flashback_echo();
		case SfxId::modal_select:
			return synth_modal_select();
		case SfxId::bounty_complete:
			return synth_bounty_complete();
		case SfxId::achievement_fanfare:
			return synth_achievement_fanfare();
		}
		return {};
	}

	labrador::WaveBankData build_sfx_bank_data()
	{
		labrador::WaveBankData bank;
		bank.name = sfx_bank_name;
		bank.waves.reserve(sfx_names.size());
		for (std::size_t i = 0; i < sfx_names.size(); ++i)
		{
			bank.waves.push_back(make_wave(sfx_names[i], synth_sfx(static_cast<SfxId>(i))));
		}
		return bank;
	}

	struct RecoveryRetryEntry
	{
		const AudioManager* owner = nullptr;
		BgmTrack track = BgmTrack::none;
		labrador::AudioResources::MusicHandle override_handle;
		const labrador::MusicStream* stream = nullptr;
	};

	std::vector<RecoveryRetryEntry>& recovery_retries() noexcept
	{
		static std::vector<RecoveryRetryEntry> entries;
		return entries;
	}

	void clear_recovery_retry(const AudioManager* owner) noexcept
	{
		std::vector<RecoveryRetryEntry>& entries = recovery_retries();
		entries.erase(std::remove_if(entries.begin(), entries.end(),
									 [owner](const RecoveryRetryEntry& entry) noexcept
									 { return entry.owner == owner; }),
					  entries.end());
	}

	bool has_recovery_retry(const AudioManager* owner, BgmTrack track,
							labrador::AudioResources::MusicHandle override_handle,
							const labrador::MusicStream* stream) noexcept
	{
		const std::vector<RecoveryRetryEntry>& entries = recovery_retries();
		for (const RecoveryRetryEntry& entry : entries)
		{
			if (entry.owner == owner && entry.track == track &&
				entry.override_handle == override_handle && entry.stream == stream)
			{
				return true;
			}
		}
		return false;
	}

	void mark_recovery_retry(const AudioManager* owner, BgmTrack track,
							 labrador::AudioResources::MusicHandle override_handle,
							 const labrador::MusicStream* stream)
	{
		std::vector<RecoveryRetryEntry>& entries = recovery_retries();
		for (RecoveryRetryEntry& entry : entries)
		{
			if (entry.owner == owner)
			{
				entry.track = track;
				entry.override_handle = override_handle;
				entry.stream = stream;
				return;
			}
		}
		entries.push_back(RecoveryRetryEntry{owner, track, override_handle, stream});
	}

	bool is_stream_playing(labrador::MusicStream* stream) noexcept
	{
		if (stream == nullptr || !stream->audible())
		{
			return false;
		}
		try
		{
			return stream->state() == labrador::SoundState::playing;
		}
		catch (...)
		{
			return false;
		}
	}
} // namespace

void AudioManager::init(labrador::AudioDevice* device, labrador::AudioResources* resources)
{
	clear_recovery_retry(this);
	this->device_ = nullptr;
	this->resources_ = nullptr;
	this->bank_handle_ = {};
	this->sfx_group_ = {};
	this->music_group_ = {};
	this->sfx_handles_.fill({});
	this->club_bgm_ = {};
	this->duel_bgm_ = {};
	this->boss_bgm_ = {};
	this->cup_bgm_ = {};
	this->puzzle_bgm_ = {};
	this->victory_bgm_ = {};
	this->spire_bgm_ = {};
	this->adaptive_stems_.fill({});
	this->target_tension_ = 0.0f;
	this->target_low_life_ = 0.0f;
	this->smooth_tension_ = 0.0f;
	this->smooth_low_life_ = 0.0f;
	this->fade_out_tension_ = 0.0f;
	this->fade_out_low_life_ = 0.0f;
	this->last_tension_vol_ = -1.0f;
	this->last_low_life_vol_ = -1.0f;
	this->active_ = {};
	this->fading_out_ = {};
	this->active_progress_ = 0.0f;
	this->fade_out_progress_ = 0.0f;
	this->active_gain_ = 0.0f;
	this->fade_out_gain_ = 0.0f;
	this->reset_duck_state();
	this->reset_sfx_combo();

	if (device == nullptr || resources == nullptr)
	{
		return;
	}

	this->device_ = device;
	this->resources_ = resources;

	this->sfx_group_ = this->ensure_group(sfx_group_name);
	this->music_group_ = this->ensure_group(music_group_name);

	labrador::WaveBankData bank_data = build_sfx_bank_data();
	const labrador::AudioDevice::WaveBankHandle wave_bank =
		device->open_memory_bank(std::move(bank_data));

	std::unique_ptr<labrador::SoundBank> bank;
	try
	{
		bank = std::make_unique<labrador::SoundBank>(
			device, wave_bank, labrador::Registry<labrador::SoundBank::SoundEffect>("SoundEffect"));
	}
	catch (...)
	{
		try
		{
			device->close_wave_bank(wave_bank);
		}
		catch (...)
		{
		}
		throw;
	}

	resources->add_sound_bank(sfx_bank_name, std::move(bank));
	this->bank_handle_ = resources->resolve_sound_bank(sfx_bank_name);

	labrador::SoundBank* registered = resources->sound_bank(this->bank_handle_);
	for (std::size_t i = 0; i < sfx_count; ++i)
	{
		this->sfx_handles_[i] = registered->resolve_wave(sfx_names[i]);
		registered->set_wave_group(this->sfx_handles_[i], this->sfx_group_);
	}

	this->push_group_volumes();
}

void AudioManager::bind_music(labrador::AudioResources::MusicHandle club_bgm,
							  labrador::AudioResources::MusicHandle duel_bgm,
							  labrador::AudioResources::MusicHandle boss_bgm,
							  labrador::AudioResources::MusicHandle cup_bgm,
							  labrador::AudioResources::MusicHandle puzzle_bgm,
							  labrador::AudioResources::MusicHandle victory_bgm,
							  labrador::AudioResources::MusicHandle spire_bgm)
{
	const auto replacing_or_clearing_slot = [](labrador::AudioResources::MusicHandle prev,
											   labrador::AudioResources::MusicHandle next) noexcept
	{ return prev.valid() && prev != next; };
	// Only hard-stop and drop per-club/NPC overrides when a previously-valid
	// slot is replaced or cleared (pack switch). Lazy population of invalid
	// handles keeps unchanged tracks and custom overrides playing seamlessly.
	const bool replacing_handles = replacing_or_clearing_slot(this->club_bgm_, club_bgm) ||
								   replacing_or_clearing_slot(this->duel_bgm_, duel_bgm) ||
								   replacing_or_clearing_slot(this->boss_bgm_, boss_bgm) ||
								   replacing_or_clearing_slot(this->cup_bgm_, cup_bgm) ||
								   replacing_or_clearing_slot(this->puzzle_bgm_, puzzle_bgm) ||
								   replacing_or_clearing_slot(this->victory_bgm_, victory_bgm) ||
								   replacing_or_clearing_slot(this->spire_bgm_, spire_bgm);

	labrador::AudioResources::MusicHandle prev_active_handle;
	labrador::AudioResources::MusicHandle prev_fade_handle;
	if (replacing_handles)
	{
		this->stop_bgm_tracks();
		this->adaptive_stems_.fill({});
		// Avoid holding a stale per-club/NPC handle from a prior pack.
		this->desired_.override_handle = {};
		this->desired_override_stem_.clear();
	}
	else
	{
		prev_active_handle = this->resolve_selection_handle(this->active_);
		prev_fade_handle = this->resolve_selection_handle(this->fading_out_);
	}

	this->club_bgm_ = club_bgm;
	this->duel_bgm_ = duel_bgm;
	this->boss_bgm_ = boss_bgm;
	this->cup_bgm_ = cup_bgm;
	this->puzzle_bgm_ = puzzle_bgm;
	this->victory_bgm_ = victory_bgm;
	this->spire_bgm_ = spire_bgm;

	this->assign_music_group(this->club_bgm_);
	this->assign_music_group(this->duel_bgm_);
	this->assign_music_group(this->boss_bgm_);
	this->assign_music_group(this->cup_bgm_);
	this->assign_music_group(this->puzzle_bgm_);
	this->assign_music_group(this->victory_bgm_);
	this->assign_music_group(this->spire_bgm_);

	if (!replacing_handles)
	{
		// Preserve the exact stream identity of active/fading selections when a
		// newly populated handle changes how their fallback BgmTrack resolves.
		if (!this->active_.is_empty() && prev_active_handle.valid() &&
			this->resolve_selection_handle(this->active_) != prev_active_handle)
		{
			this->active_.override_handle = prev_active_handle;
		}
		if (!this->fading_out_.is_empty() && prev_fade_handle.valid() &&
			this->resolve_selection_handle(this->fading_out_) != prev_fade_handle)
		{
			this->fading_out_.override_handle = prev_fade_handle;
		}
		// Do not let a newly bound (stopped) handle retroactively attach to an
		// in-flight fade-out slot that had no resolved stream before binding.
		if (!this->fading_out_.is_empty() && !prev_fade_handle.valid())
		{
			this->fading_out_ = {};
			this->fade_out_progress_ = 0.0f;
			this->fade_out_gain_ = 0.0f;
		}
	}

	clear_recovery_retry(this);

	if (this->unlocked_ && !this->desired_.is_empty())
	{
		const labrador::AudioResources::MusicHandle next_handle =
			this->resolve_selection_handle(this->desired_);
		if (this->active_.is_empty() || (next_handle.valid() && next_handle != prev_active_handle))
		{
			if (!prev_active_handle.valid() && this->active_ == this->desired_)
			{
				this->active_ = {};
				this->active_progress_ = 0.0f;
				this->active_gain_ = 0.0f;
			}
			this->apply_desired_bgm();
		}
	}
}

void AudioManager::bind_adaptive_stems(BgmTrack track,
									   labrador::AudioResources::MusicHandle tension,
									   labrador::AudioResources::MusicHandle low_life)
{
	const std::size_t idx = static_cast<std::size_t>(track);
	if (track == BgmTrack::none || idx >= bgm_track_count)
	{
		return;
	}
	this->assign_music_group(tension);
	this->assign_music_group(low_life);

	const AdaptiveStemPair prev = this->adaptive_stems_[idx];
	this->adaptive_stems_[idx] = AdaptiveStemPair{tension, low_life};

	const auto handle_in_use = [this](labrador::AudioResources::MusicHandle handle) noexcept -> bool
	{
		if (!handle.valid())
		{
			return false;
		}
		if (handle == this->resolve_selection_handle(this->active_) ||
			handle == this->resolve_selection_handle(this->fading_out_))
		{
			return true;
		}
		for (const AdaptiveStemPair& pair : this->adaptive_stems_)
		{
			if (pair.tension == handle || pair.low_life == handle)
			{
				return true;
			}
		}
		return false;
	};
	const auto stop_if_unused = [this, &handle_in_use](labrador::AudioResources::MusicHandle handle) noexcept
	{
		if (!handle.valid() || handle_in_use(handle))
		{
			return;
		}
		labrador::MusicStream* stream = this->stream_from_handle(handle);
		if (stream != nullptr && stream->audible())
		{
			try
			{
				stream->stop();
			}
			catch (...)
			{
			}
		}
	};
	stop_if_unused(prev.tension);
	stop_if_unused(prev.low_life);

	if (this->active_.track == track)
	{
		this->last_tension_vol_ = -1.0f;
		this->last_low_life_vol_ = -1.0f;
		if (this->unlocked_ && this->adaptive_enabled_ &&
			is_stream_playing(this->selection_stream(this->active_)) &&
			this->stems_for_selection(this->active_) != nullptr)
		{
			const auto start_if_new = [this](labrador::AudioResources::MusicHandle old_h,
											 labrador::AudioResources::MusicHandle new_h,
											 float vol) noexcept
			{
				if (!new_h.valid() || new_h == old_h ||
					new_h == this->resolve_selection_handle(this->active_))
				{
					return;
				}
				labrador::MusicStream* stream = this->stream_from_handle(new_h);
				if (stream != nullptr && stream->audible())
				{
					try
					{
						stream->play(true, std::clamp(vol, 0.0f, 1.0f));
					}
					catch (...)
					{
					}
				}
			};
			start_if_new(prev.tension, tension, this->active_gain_ * this->smooth_tension_);
			if (low_life != tension)
			{
				start_if_new(prev.low_life, low_life,
							 this->active_gain_ * this->smooth_low_life_);
			}
		}
	}
}

void AudioManager::clear_adaptive_stems() noexcept
{
	if (!this->active_.is_empty())
	{
		this->stop_selection_stems(this->active_);
	}
	if (!this->fading_out_.is_empty() && this->fading_out_ != this->active_)
	{
		this->stop_selection_stems(this->fading_out_);
	}
	this->adaptive_stems_.fill({});
	this->fade_out_tension_ = 0.0f;
	this->fade_out_low_life_ = 0.0f;
	this->last_tension_vol_ = -1.0f;
	this->last_low_life_vol_ = -1.0f;
}

void AudioManager::set_adaptive_enabled(bool enabled) noexcept
{
	if (this->adaptive_enabled_ == enabled)
	{
		return;
	}
	if (!enabled)
	{
		if (!this->active_.is_empty())
		{
			this->stop_selection_stems(this->active_);
		}
		if (!this->fading_out_.is_empty() && this->fading_out_ != this->active_)
		{
			this->stop_selection_stems(this->fading_out_);
		}
		this->adaptive_enabled_ = false;
		this->smooth_tension_ = 0.0f;
		this->smooth_low_life_ = 0.0f;
		this->fade_out_tension_ = 0.0f;
		this->fade_out_low_life_ = 0.0f;
		this->last_tension_vol_ = -1.0f;
		this->last_low_life_vol_ = -1.0f;
		return;
	}

	this->adaptive_enabled_ = true;
	this->last_tension_vol_ = -1.0f;
	this->last_low_life_vol_ = -1.0f;
	if (this->unlocked_ && this->resources_ != nullptr && !this->active_.is_empty() &&
		is_stream_playing(this->selection_stream(this->active_)))
	{
		this->start_selection_stems(this->active_);
	}
}

bool AudioManager::adaptive_enabled() const noexcept
{
	return this->adaptive_enabled_;
}

void AudioManager::set_adaptive_intensity(float tension, float low_life) noexcept
{
	this->target_tension_ = sanitize_level(tension, 0.0f, 1.0f, this->target_tension_);
	this->target_low_life_ = sanitize_level(low_life, 0.0f, 1.0f, this->target_low_life_);
}

float AudioManager::tension_gain() const noexcept
{
	return this->smooth_tension_;
}

float AudioManager::low_life_gain() const noexcept
{
	return this->smooth_low_life_;
}

labrador::AudioResources::MusicHandle
AudioManager::resolve_music_handle(BgmTrack track) const noexcept
{
	switch (track)
	{
	case BgmTrack::club:
		return this->club_bgm_;
	case BgmTrack::duel:
		return this->duel_bgm_;
	case BgmTrack::boss:
		return this->boss_bgm_.valid()
				   ? this->boss_bgm_
				   : (this->duel_bgm_.valid() ? this->duel_bgm_ : this->club_bgm_);
	case BgmTrack::cup:
		return this->cup_bgm_.valid()
				   ? this->cup_bgm_
				   : (this->duel_bgm_.valid() ? this->duel_bgm_ : this->club_bgm_);
	case BgmTrack::puzzle:
		return this->puzzle_bgm_.valid()
				   ? this->puzzle_bgm_
				   : (this->duel_bgm_.valid() ? this->duel_bgm_ : this->club_bgm_);
	case BgmTrack::victory:
		return this->victory_bgm_.valid() ? this->victory_bgm_ : this->club_bgm_;
	case BgmTrack::spire:
		return this->spire_bgm_.valid()
				   ? this->spire_bgm_
				   : (this->duel_bgm_.valid() ? this->duel_bgm_ : this->club_bgm_);
	case BgmTrack::none:
	default:
		return {};
	}
}

void AudioManager::apply_settings(float sfx_volume, float music_volume, bool muted)
{
	this->apply_settings(sfx_volume, music_volume, muted, muted);
}

void AudioManager::apply_settings(float sfx_volume, float music_volume, bool sfx_muted,
								  bool music_muted)
{
	this->sfx_volume_ = sanitize_level(sfx_volume, 0.0f, 1.0f, 0.0f);
	this->music_volume_ = sanitize_level(music_volume, 0.0f, 1.0f, 0.0f);
	this->sfx_muted_ = sfx_muted;
	this->music_muted_ = music_muted;
	this->push_group_volumes();
}

void AudioManager::set_focus_muted(bool muted) noexcept
{
	if (this->focus_muted_ == muted)
	{
		return;
	}
	this->focus_muted_ = muted;
	this->push_group_volumes();
}

bool AudioManager::sfx_muted() const noexcept
{
	return this->sfx_muted_;
}

bool AudioManager::music_muted() const noexcept
{
	return this->music_muted_;
}

bool AudioManager::focus_muted() const noexcept
{
	return this->focus_muted_;
}

float AudioManager::duck_gain() const noexcept
{
	return this->duck_gain_;
}

void AudioManager::notify_user_gesture()
{
	if (this->unlocked_)
	{
		return;
	}
	this->unlocked_ = true;
	this->apply_desired_bgm();
}

bool AudioManager::unlocked() const noexcept
{
	return this->unlocked_;
}

void AudioManager::play_sfx(SfxId id, float volume, float pitch)
{
	if (!this->unlocked_ || this->sfx_muted_ || this->focus_muted_ || this->device_ == nullptr ||
		this->resources_ == nullptr || !this->bank_handle_.valid())
	{
		return;
	}

	const std::size_t index = static_cast<std::size_t>(id);
	if (index >= sfx_count)
	{
		return;
	}

	const float safe_volume = sanitize_level(volume, 0.0f, 1.0f, 0.0f);
	if (safe_volume <= 0.0f || this->sfx_volume_ <= 0.0f)
	{
		return;
	}

	float combo_pitch = 0.0f;
	if (is_combo_sfx(id))
	{
		const int step = (this->sfx_combo_timer_ > 0.0f) ? this->sfx_combo_step_ : 0;
		const std::size_t idx =
			std::min<std::size_t>(static_cast<std::size_t>(step), sfx_combo_semitones.size() - 1u);
		combo_pitch = std::min(0.5f, static_cast<float>(sfx_combo_semitones[idx]) / 12.0f);
		this->sfx_combo_step_ =
			std::min(step + 1, static_cast<int>(sfx_combo_semitones.size()) - 1);
		this->sfx_combo_timer_ = sfx_combo_decay_sec;
	}
	const float safe_pitch = sanitize_level(pitch + combo_pitch, -1.0f, 1.0f, 0.0f);

	const labrador::SoundBank::WaveHandle wave = this->sfx_handles_[index];
	if (!wave.valid())
	{
		return;
	}

	try
	{
		labrador::SoundBank* bank = this->resources_->sound_bank(this->bank_handle_);
		if (bank != nullptr && bank->audible())
		{
			bank->play_wave(wave, safe_volume, safe_pitch, 0.0f);
			const DuckSpec duck = duck_spec_for_sfx(id);
			if (duck.gain < 1.0f)
			{
				this->trigger_duck(duck.gain, duck.hold_sec, duck.release_sec);
			}
		}
	}
	catch (const std::out_of_range&)
	{
	}
}

void AudioManager::reset_sfx_combo() noexcept
{
	this->sfx_combo_timer_ = 0.0f;
	this->sfx_combo_step_ = 0;
}

void AudioManager::request_bgm(BgmTrack track)
{
	this->desired_ = TrackSelection{track, {}};
	this->desired_override_stem_.clear();
	if (!this->unlocked_)
	{
		return;
	}
	this->apply_desired_bgm();
}

void AudioManager::request_music(labrador::AudioResources::MusicHandle handle,
								 BgmTrack fallback_track, std::string_view override_stem)
{
	if (this->desired_override_stem_ != override_stem)
	{
		this->desired_override_stem_.assign(override_stem);
	}
	if (handle.valid())
	{
		this->assign_music_group(handle);
		this->desired_ = TrackSelection{fallback_track, handle};
	}
	else
	{
		this->desired_ = TrackSelection{fallback_track, {}};
	}
	if (!this->unlocked_)
	{
		return;
	}
	this->apply_desired_bgm();
}

void AudioManager::reset_bgm_state()
{
	this->stop_bgm_tracks();
	this->desired_ = {};
	this->desired_override_stem_.clear();
	const float prev_duck = this->duck_gain_;
	this->reset_duck_state();
	if (this->duck_gain_ != prev_duck)
	{
		this->push_group_volumes();
	}
}

void AudioManager::update(float dt)
{
	if (!std::isfinite(dt) || dt <= 0.0f)
	{
		return;
	}

	if (this->sfx_combo_timer_ > 0.0f)
	{
		this->sfx_combo_timer_ = std::max(0.0f, this->sfx_combo_timer_ - dt);
		if (this->sfx_combo_timer_ <= 0.0f)
		{
			this->sfx_combo_step_ = 0;
		}
	}

	const float prev_duck = this->duck_gain_;
	if (this->duck_hold_ > 0.0f || this->duck_release_ > 0.0f)
	{
		this->duck_timer_ += dt;
		if (this->duck_timer_ < this->duck_hold_)
		{
			this->duck_gain_ = this->duck_target_;
		}
		else if (this->duck_release_ > 0.0f &&
				 this->duck_timer_ < this->duck_hold_ + this->duck_release_)
		{
			const float t = (this->duck_timer_ - this->duck_hold_) / this->duck_release_;
			const float eased = t * t * (3.0f - 2.0f * t);
			this->duck_gain_ = this->duck_target_ + (1.0f - this->duck_target_) * eased;
		}
		else
		{
			this->reset_duck_state();
		}
	}
	if (this->duck_gain_ != prev_duck)
	{
		this->push_group_volumes();
	}

	if (this->adaptive_enabled_)
	{
		const auto slew_toward = [dt](float current, float target) noexcept -> float
		{
			if (target > current)
			{
				return std::min(target, current + adaptive_rise_rate * dt);
			}
			if (target < current)
			{
				return std::max(target, current - adaptive_fall_rate * dt);
			}
			return current;
		};
		this->smooth_tension_ = slew_toward(this->smooth_tension_, this->target_tension_);
		this->smooth_low_life_ = slew_toward(this->smooth_low_life_, this->target_low_life_);
	}

	if (!this->unlocked_ || this->resources_ == nullptr)
	{
		return;
	}

	const float step = dt / crossfade_duration_sec;

	if (!this->fading_out_.is_empty())
	{
		this->fade_out_progress_ = std::max(0.0f, this->fade_out_progress_ - step);
		this->fade_out_gain_ = equal_power_gain(this->fade_out_progress_);
		labrador::MusicStream* out_stream = this->selection_stream(this->fading_out_);
		labrador::MusicStream* in_stream = this->selection_stream(this->active_);
		if (out_stream != nullptr && out_stream != in_stream && out_stream->audible())
		{
			if (this->fade_out_progress_ <= 0.0f)
			{
				out_stream->stop();
			}
			else
			{
				out_stream->set_volume(this->fade_out_gain_);
			}
		}
		if (this->fade_out_progress_ <= 0.0f)
		{
			this->stop_selection_stems(this->fading_out_, &this->active_);
			this->fading_out_ = {};
			this->fade_out_gain_ = 0.0f;
			this->fade_out_tension_ = 0.0f;
			this->fade_out_low_life_ = 0.0f;
		}
		else if (this->adaptive_enabled_)
		{
			this->set_selection_stem_volumes(
				this->fading_out_, this->fade_out_gain_ * this->fade_out_tension_,
				this->fade_out_gain_ * this->fade_out_low_life_, &this->active_, true);
		}
	}

	if (!this->active_.is_empty())
	{
		labrador::MusicStream* in_stream = this->selection_stream(this->active_);
		bool restart_failed = false;
		if (in_stream != nullptr && in_stream->audible())
		{
			labrador::SoundState stream_state = labrador::SoundState::paused;
			try
			{
				stream_state = in_stream->state();
			}
			catch (...)
			{
				stream_state = labrador::SoundState::paused;
			}
			if (stream_state == labrador::SoundState::playing)
			{
				clear_recovery_retry(this);
			}
			else if (stream_state == labrador::SoundState::stopped &&
					 (this->device_ == nullptr || this->device_->unlocked()) &&
					 !has_recovery_retry(this, this->active_.track, this->active_.override_handle,
										 in_stream))
			{
				// SDL3 audio device recovery stops active streams while keeping
				// handles valid; restart looping playback once per selection.
				mark_recovery_retry(this, this->active_.track, this->active_.override_handle,
									in_stream);
				this->active_progress_ = 0.0f;
				this->active_gain_ = 0.0f;
				this->last_tension_vol_ = -1.0f;
				this->last_low_life_vol_ = -1.0f;
				try
				{
					in_stream->play(true, 0.0f);
					if (this->adaptive_enabled_)
					{
						this->start_selection_stems(this->active_);
					}
				}
				catch (...)
				{
					restart_failed = true;
				}
			}
		}

		if (!restart_failed && this->active_progress_ < 1.0f && in_stream != nullptr &&
			in_stream->audible())
		{
			this->active_progress_ = std::min(1.0f, this->active_progress_ + step);
			this->active_gain_ = equal_power_gain(this->active_progress_);
			in_stream->set_volume(this->active_gain_);
		}
		if (!restart_failed && this->adaptive_enabled_)
		{
			this->set_selection_stem_volumes(
				this->active_, this->active_gain_ * this->smooth_tension_,
				this->active_gain_ * this->smooth_low_life_, nullptr, false);
		}
	}
	else
	{
		clear_recovery_retry(this);
	}
}

labrador::AudioResources::SoundGroupHandle AudioManager::ensure_group(const char* name)
{
	try
	{
		return this->resources_->resolve_sound_group(name);
	}
	catch (const std::out_of_range&)
	{
		return this->resources_->add_sound_group(name);
	}
}

labrador::AudioResources::MusicHandle
AudioManager::resolve_selection_handle(const TrackSelection& selection) const noexcept
{
	if (selection.override_handle.valid())
	{
		return selection.override_handle;
	}
	return this->resolve_music_handle(selection.track);
}

labrador::MusicStream* AudioManager::music_stream(BgmTrack track) const noexcept
{
	return this->selection_stream(TrackSelection{track, {}});
}

labrador::MusicStream*
AudioManager::stream_from_handle(labrador::AudioResources::MusicHandle handle) const noexcept
{
	if (this->resources_ == nullptr || !handle.valid())
	{
		return nullptr;
	}
	try
	{
		return this->resources_->music(handle);
	}
	catch (const std::out_of_range&)
	{
		return nullptr;
	}
}

labrador::MusicStream*
AudioManager::selection_stream(const TrackSelection& selection) const noexcept
{
	return this->stream_from_handle(this->resolve_selection_handle(selection));
}

const AdaptiveStemPair*
AudioManager::stems_for_selection(const TrackSelection& selection) const noexcept
{
	if (!this->adaptive_enabled_ || selection.track == BgmTrack::none)
	{
		return nullptr;
	}
	const std::size_t idx = static_cast<std::size_t>(selection.track);
	if (idx >= bgm_track_count)
	{
		return nullptr;
	}
	// Do not layer a base track's stems onto an unrelated custom override track.
	if (selection.override_handle.valid() &&
		selection.override_handle != this->resolve_music_handle(selection.track))
	{
		return nullptr;
	}
	const AdaptiveStemPair& pair = this->adaptive_stems_[idx];
	if (!pair.tension.valid() && !pair.low_life.valid())
	{
		return nullptr;
	}
	return &pair;
}

void AudioManager::start_selection_stems(const TrackSelection& selection) noexcept
{
	const AdaptiveStemPair* pair = this->stems_for_selection(selection);
	if (pair == nullptr)
	{
		return;
	}
	const labrador::AudioResources::MusicHandle base_handle =
		this->resolve_selection_handle(selection);
	const auto start_stem = [this, base_handle](labrador::AudioResources::MusicHandle handle,
												labrador::AudioResources::MusicHandle skip) noexcept
	{
		if (!handle.valid() || handle == base_handle || handle == skip)
		{
			return;
		}
		this->assign_music_group(handle);
		labrador::MusicStream* stream = this->stream_from_handle(handle);
		if (stream != nullptr && stream->audible())
		{
			try
			{
				stream->play(true, 0.0f);
			}
			catch (...)
			{
			}
		}
	};
	start_stem(pair->tension, {});
	start_stem(pair->low_life, pair->tension);
	this->last_tension_vol_ = 0.0f;
	this->last_low_life_vol_ = 0.0f;
}

void AudioManager::stop_selection_stems(const TrackSelection& selection,
										const TrackSelection* keep_selection) noexcept
{
	const std::size_t idx = static_cast<std::size_t>(selection.track);
	if (selection.track == BgmTrack::none || idx >= bgm_track_count)
	{
		return;
	}
	const AdaptiveStemPair& pair = this->adaptive_stems_[idx];
	const labrador::AudioResources::MusicHandle base_handle =
		this->resolve_selection_handle(selection);
	const labrador::AudioResources::MusicHandle keep_base =
		(keep_selection != nullptr) ? this->resolve_selection_handle(*keep_selection)
									: labrador::AudioResources::MusicHandle{};
	const AdaptiveStemPair* keep_pair =
		(keep_selection != nullptr) ? this->stems_for_selection(*keep_selection) : nullptr;
	const auto stop_stem = [this, base_handle, keep_base, keep_pair](
							   labrador::AudioResources::MusicHandle handle,
							   labrador::AudioResources::MusicHandle skip) noexcept
	{
		if (!handle.valid() || handle == base_handle || handle == skip || handle == keep_base)
		{
			return;
		}
		if (keep_pair != nullptr && (handle == keep_pair->tension || handle == keep_pair->low_life))
		{
			return;
		}
		labrador::MusicStream* stream = this->stream_from_handle(handle);
		if (stream != nullptr && stream->audible())
		{
			try
			{
				stream->stop();
			}
			catch (...)
			{
			}
		}
	};
	stop_stem(pair.tension, {});
	stop_stem(pair.low_life, pair.tension);
}

void AudioManager::set_selection_stem_volumes(const TrackSelection& selection, float tension_vol,
											  float low_life_vol,
											  const TrackSelection* skip_selection,
											  bool force) noexcept
{
	const AdaptiveStemPair* pair = this->stems_for_selection(selection);
	if (pair == nullptr)
	{
		return;
	}
	const labrador::AudioResources::MusicHandle base_handle =
		this->resolve_selection_handle(selection);
	const labrador::AudioResources::MusicHandle skip_base =
		(skip_selection != nullptr) ? this->resolve_selection_handle(*skip_selection)
									: labrador::AudioResources::MusicHandle{};
	const AdaptiveStemPair* skip_pair =
		(skip_selection != nullptr) ? this->stems_for_selection(*skip_selection) : nullptr;

	const auto apply_vol = [this, base_handle, skip_base, skip_pair](
							   labrador::AudioResources::MusicHandle handle, float raw_vol,
							   float* last_vol, bool force_write) noexcept
	{
		if (!handle.valid() || handle == base_handle || handle == skip_base)
		{
			return;
		}
		if (skip_pair != nullptr && (handle == skip_pair->tension || handle == skip_pair->low_life))
		{
			return;
		}
		const float clamped = sanitize_level(raw_vol, 0.0f, 1.0f, 0.0f);
		if (!force_write && last_vol != nullptr && *last_vol >= 0.0f &&
			std::fabs(clamped - *last_vol) <= 1e-4f)
		{
			return;
		}
		labrador::MusicStream* stream = this->stream_from_handle(handle);
		if (stream != nullptr && stream->audible())
		{
			try
			{
				stream->set_volume(clamped);
				if (last_vol != nullptr)
				{
					*last_vol = clamped;
				}
			}
			catch (...)
			{
			}
		}
	};

	const bool is_active_slot = (skip_selection == nullptr);
	apply_vol(pair->tension, tension_vol, is_active_slot ? &this->last_tension_vol_ : nullptr,
			  force);
	if (pair->low_life != pair->tension)
	{
		apply_vol(pair->low_life, low_life_vol,
				  is_active_slot ? &this->last_low_life_vol_ : nullptr, force);
	}
}

void AudioManager::assign_music_group(labrador::AudioResources::MusicHandle handle) noexcept
{
	if (this->resources_ == nullptr || !handle.valid() || !this->music_group_.valid())
	{
		return;
	}
	try
	{
		labrador::MusicStream* stream = this->resources_->music(handle);
		if (stream != nullptr)
		{
			stream->set_group(this->music_group_);
		}
	}
	catch (const std::out_of_range&)
	{
	}
	catch (const std::logic_error&)
	{
	}
}

void AudioManager::trigger_duck(float target_gain, float hold_sec, float release_sec) noexcept
{
	const float clamped_target = sanitize_level(target_gain, 0.0f, 1.0f, 1.0f);
	const float safe_hold = std::max(0.0f, std::isfinite(hold_sec) ? hold_sec : 0.0f);
	const float safe_release = std::max(0.0f, std::isfinite(release_sec) ? release_sec : 0.0f);
	if (clamped_target >= 1.0f || (safe_hold <= 0.0f && safe_release <= 0.0f))
	{
		return;
	}

	const bool already_active = (this->duck_hold_ > 0.0f || this->duck_release_ > 0.0f);
	if (!already_active)
	{
		this->duck_target_ = clamped_target;
		this->duck_gain_ = clamped_target;
		this->duck_timer_ = 0.0f;
		this->duck_hold_ = safe_hold;
		this->duck_release_ = safe_release;
	}
	else
	{
		const float rem_hold = std::max(0.0f, this->duck_hold_ - this->duck_timer_);
		const float rem_release =
			(this->duck_timer_ < this->duck_hold_)
				? this->duck_release_
				: std::max(0.0f, (this->duck_hold_ + this->duck_release_) - this->duck_timer_);
		this->duck_target_ = std::min(this->duck_gain_, clamped_target);
		this->duck_gain_ = this->duck_target_;
		this->duck_timer_ = 0.0f;
		this->duck_hold_ = std::max(rem_hold, safe_hold);
		this->duck_release_ = std::max(rem_release, safe_release);
	}
	this->push_group_volumes();
}

void AudioManager::reset_duck_state() noexcept
{
	this->duck_gain_ = 1.0f;
	this->duck_target_ = 1.0f;
	this->duck_timer_ = 0.0f;
	this->duck_hold_ = 0.0f;
	this->duck_release_ = 0.0f;
}

void AudioManager::push_group_volumes() noexcept
{
	if (this->resources_ == nullptr)
	{
		return;
	}
	const float eff_sfx = (this->sfx_muted_ || this->focus_muted_) ? 0.0f : this->sfx_volume_;
	const float eff_music = (this->music_muted_ || this->focus_muted_)
								? 0.0f
								: (this->music_volume_ * this->duck_gain_);
	try
	{
		if (this->sfx_group_.valid())
		{
			this->resources_->set_group_volume(this->sfx_group_, eff_sfx);
		}
		if (this->music_group_.valid())
		{
			this->resources_->set_group_volume(this->music_group_, eff_music);
		}
	}
	catch (const std::out_of_range&)
	{
	}
}

void AudioManager::stop_bgm_tracks() noexcept
{
	auto stop_selection = [this](const TrackSelection& selection) noexcept
	{
		labrador::MusicStream* stream = this->selection_stream(selection);
		if (stream != nullptr && stream->audible())
		{
			try
			{
				stream->stop();
			}
			catch (...)
			{
			}
		}
	};
	if (!this->active_.is_empty())
	{
		stop_selection(this->active_);
		this->stop_selection_stems(this->active_);
	}
	if (!this->fading_out_.is_empty() && this->fading_out_ != this->active_)
	{
		stop_selection(this->fading_out_);
		this->stop_selection_stems(this->fading_out_);
	}
	clear_recovery_retry(this);
	this->active_ = {};
	this->fading_out_ = {};
	this->active_progress_ = 0.0f;
	this->fade_out_progress_ = 0.0f;
	this->active_gain_ = 0.0f;
	this->fade_out_gain_ = 0.0f;
	this->fade_out_tension_ = 0.0f;
	this->fade_out_low_life_ = 0.0f;
	this->last_tension_vol_ = -1.0f;
	this->last_low_life_vol_ = -1.0f;
}

void AudioManager::apply_desired_bgm() noexcept
{
	if (this->resources_ == nullptr || this->desired_ == this->active_)
	{
		return;
	}

	if (this->desired_.override_handle.valid())
	{
		this->assign_music_group(this->desired_.override_handle);
	}

	const labrador::AudioResources::MusicHandle next_handle =
		this->resolve_selection_handle(this->desired_);
	const labrador::AudioResources::MusicHandle current_handle =
		this->resolve_selection_handle(this->active_);
	const labrador::AudioResources::MusicHandle fade_out_handle =
		this->resolve_selection_handle(this->fading_out_);

	labrador::MusicStream* next_stream = this->selection_stream(this->desired_);
	labrador::MusicStream* current_stream = this->selection_stream(this->active_);
	labrador::MusicStream* fade_stream = this->selection_stream(this->fading_out_);

	const bool fade_stream_playing = is_stream_playing(fade_stream);
	const bool current_stream_playing = is_stream_playing(current_stream);

	// Rapid switch back to the track that is still fading out: swap seamlessly.
	if (!this->desired_.is_empty() && !this->fading_out_.is_empty() && next_handle.valid() &&
		next_handle == fade_out_handle && fade_stream_playing)
	{
		const bool has_active_to_swap =
			!this->active_.is_empty() && current_stream != fade_stream && current_stream_playing;
		clear_recovery_retry(this);
		if (has_active_to_swap)
		{
			std::swap(this->active_, this->fading_out_);
			this->active_ = this->desired_;
			std::swap(this->active_progress_, this->fade_out_progress_);
			std::swap(this->active_gain_, this->fade_out_gain_);
			std::swap(this->smooth_tension_, this->fade_out_tension_);
			std::swap(this->smooth_low_life_, this->fade_out_low_life_);
		}
		else
		{
			this->active_ = this->desired_;
			this->active_progress_ = this->fade_out_progress_;
			this->active_gain_ = this->fade_out_gain_;
			this->smooth_tension_ = this->fade_out_tension_;
			this->smooth_low_life_ = this->fade_out_low_life_;
			this->fading_out_ = {};
			this->fade_out_progress_ = 0.0f;
			this->fade_out_gain_ = 0.0f;
			this->fade_out_tension_ = 0.0f;
			this->fade_out_low_life_ = 0.0f;
		}
		this->last_tension_vol_ = -1.0f;
		this->last_low_life_vol_ = -1.0f;
		return;
	}

	// If the desired track resolves to the exact same fallback stream already playing,
	// avoid restarting or crossfading it against itself, but still reconcile adaptive
	// stems between the outgoing and incoming TrackSelections.
	if (next_stream != nullptr && next_handle.valid() && next_handle == current_handle &&
		current_stream_playing)
	{
		clear_recovery_retry(this);
		const TrackSelection prev_active = this->active_;
		const AdaptiveStemPair* prev_stems = this->stems_for_selection(prev_active);
		this->active_ = this->desired_;
		const AdaptiveStemPair* next_stems = this->stems_for_selection(this->active_);
		if (prev_active.track != this->active_.track ||
			prev_active.override_handle != this->active_.override_handle)
		{
			const bool same_stems = (prev_stems != nullptr && next_stems != nullptr &&
									 prev_stems->tension == next_stems->tension &&
									 prev_stems->low_life == next_stems->low_life);
			if (!same_stems)
			{
				this->stop_selection_stems(prev_active, &this->active_);
				this->last_tension_vol_ = -1.0f;
				this->last_low_life_vol_ = -1.0f;
				if (this->adaptive_enabled_ && next_stems != nullptr)
				{
					this->start_selection_stems(this->active_);
				}
			}
		}
		return;
	}

	// Only stop/recycle fading_out_ when active_ has an audible playing stream
	// to displace it; otherwise let the existing fade-out tail finish cleanly.
	const bool has_outgoing_active = !this->active_.is_empty() && current_stream != nullptr &&
									 current_stream != next_stream && current_stream->audible() &&
									 current_stream_playing;
	if (has_outgoing_active)
	{
		if (!this->fading_out_.is_empty())
		{
			if (fade_stream != nullptr && fade_stream != current_stream &&
				fade_stream != next_stream)
			{
				try
				{
					if (fade_stream->audible())
					{
						fade_stream->stop();
					}
				}
				catch (...)
				{
				}
			}
			this->stop_selection_stems(this->fading_out_, &this->active_);
			this->fading_out_ = {};
			this->fade_out_progress_ = 0.0f;
			this->fade_out_gain_ = 0.0f;
			this->fade_out_tension_ = 0.0f;
			this->fade_out_low_life_ = 0.0f;
		}

		this->fading_out_ = this->active_;
		this->fade_out_progress_ = this->active_progress_;
		this->fade_out_gain_ = equal_power_gain(this->fade_out_progress_);
		this->fade_out_tension_ = this->smooth_tension_;
		this->fade_out_low_life_ = this->smooth_low_life_;
	}
	else if (!this->fading_out_.is_empty() && (!fade_stream_playing || fade_stream == next_stream))
	{
		this->stop_selection_stems(this->fading_out_, &this->desired_);
		this->fading_out_ = {};
		this->fade_out_progress_ = 0.0f;
		this->fade_out_gain_ = 0.0f;
		this->fade_out_tension_ = 0.0f;
		this->fade_out_low_life_ = 0.0f;
	}

	clear_recovery_retry(this);
	this->active_ = this->desired_;
	this->active_progress_ = 0.0f;
	this->active_gain_ = 0.0f;
	this->last_tension_vol_ = -1.0f;
	this->last_low_life_vol_ = -1.0f;
	if (this->active_.is_empty())
	{
		return;
	}

	try
	{
		if (next_stream != nullptr && next_stream->audible())
		{
			next_stream->play(true, 0.0f);
			if (this->adaptive_enabled_)
			{
				this->start_selection_stems(this->active_);
			}
		}
	}
	catch (...)
	{
		this->stop_selection_stems(this->active_, &this->fading_out_);
		this->active_ = {};
		this->active_progress_ = 0.0f;
		this->active_gain_ = 0.0f;
	}
}
} // namespace manaclub::game
