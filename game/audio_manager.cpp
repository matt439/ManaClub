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

		constexpr std::array<const char*, 22> sfx_names = {
			"ui_tap",
			"ui_back",
			"card_draw",
			"land_tap",
			"spell_cast",
			"trigger_chime",
			"hit_damage",
			"creature_die",
			"victory_fanfare",
			"defeat_sting",
			"booster_tear",
			"card_flip",
			"rare_reveal",
			"combat_clash",
			"shield_block",
			"equip_clang",
			"exile_whoosh",
			"counter_shatter",
			"scry_chime",
			"ability_activate",
			"door_step",
			"trophy_fanfare",
		};

		float sanitize_level(float value, float min_val, float max_val,
			float fallback) noexcept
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
			return static_cast<std::size_t>(
				std::lround(static_cast<double>(clamped) * sample_rate));
		}

		float note_hz(int midi_note) noexcept
		{
			return static_cast<float>(
				440.0 * std::pow(2.0, (static_cast<double>(midi_note) - 69.0) / 12.0));
		}

		float square_wave(float phase, float duty = 0.5f) noexcept
		{
			const float wrapped = phase - std::floor(phase);
			return wrapped < duty ? 1.0f : -1.0f;
		}

		float triangle_wave(float phase) noexcept
		{
			const float wrapped = phase - std::floor(phase);
			return 4.0f * std::fabs(wrapped - 0.5f) - 1.0f;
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
				const float unit = static_cast<float>(x & 0x00FFFFFFu) /
					static_cast<float>(0x00800000u);
				return unit - 1.0f;
			}

		private:
			std::uint32_t state_;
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

		std::vector<int16_t> synth_arpeggio(
			float total_duration,
			const ArpeggioNote* notes,
			std::size_t note_count,
			float shimmer_gain = 0.0f,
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
					phases[n] += freq * inv_sr;
					const float env = std::pow(
						envelope_ar(local_t, 0.006f, note.duration), 1.15f);
					const float osc = note.use_triangle
						? triangle_wave(phases[n])
						: square_wave(phases[n], note.duty);
					mix += osc * env * note.gain;
				}
				if (shimmer_gain > 0.0f)
				{
					const float s_env = envelope_ar(t, 0.02f, total_duration);
					mix += noise.next() * shimmer_gain * s_env * s_env;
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
				phase += freq * inv_sr;
				const float env = envelope_ar(t, 0.003f, duration);
				const float sig = (0.7f * square_wave(phase, 0.25f) +
					0.3f * triangle_wave(phase)) * env * env * 0.45f;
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
				phase += freq * inv_sr;
				const float env = envelope_ar(t, 0.004f, duration);
				const float sig = (0.6f * square_wave(phase, 0.5f) +
					0.4f * triangle_wave(phase)) * env * 0.42f;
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
			float prev = 0.0f;
			float phase = 0.0f;
			for (std::size_t i = 0; i < frames; ++i)
			{
				const float t = static_cast<float>(i) * inv_sr;
				const float progress = t / duration;
				// Mild low-pass noise sweep + gentle flick tone.
				const float raw = noise.next();
				const float filtered = 0.55f * prev + 0.45f * raw;
				prev = filtered;
				const float whoosh_env = std::sin(progress * 3.14159265f);
				const float freq = 320.0f + 460.0f * progress;
				phase += freq * inv_sr;
				const float flick_env = envelope_ar(t, 0.005f, 0.045f);
				const float sig = filtered * whoosh_env * 0.42f +
					triangle_wave(phase) * flick_env * 0.22f;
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
				phase += freq * inv_sr;
				const float env = std::pow(envelope_ar(t, 0.004f, duration), 1.4f);
				const float sig = (0.75f * triangle_wave(phase) +
					0.25f * square_wave(phase * 2.0f, 0.25f)) * env * 0.55f;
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
				phase1 += f1 * inv_sr;
				phase2 += f2 * inv_sr;
				const float env = envelope_ar(t, 0.015f, duration);
				const float osc = 0.55f * square_wave(phase1, 0.25f) +
					0.30f * triangle_wave(phase2) +
					0.15f * noise.next() * (1.0f - 0.5f * progress);
				pcm[i] = to_pcm16(osc * env * 0.48f);
			}
			return pcm;
		}

		std::vector<int16_t> synth_trigger_chime()
		{
			constexpr std::array<ArpeggioNote, 2> notes = { {
				{ 76, 0.00f, 0.14f, 0.34f, 0.25f, false }, // E5
				{ 83, 0.06f, 0.18f, 0.38f, 0.50f, true },  // B5
			} };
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
				phase += freq * inv_sr;
				const float env = std::pow(envelope_ar(t, 0.002f, duration), 1.5f);
				const float punch = square_wave(phase, 0.5f) * 0.55f;
				const float crunch = noise.next() * std::max(0.0f, 1.0f - progress * 2.2f) * 0.65f;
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
				phase += freq * inv_sr;
				// Sample-and-hold stepped noise for retro crunch.
				if ((i % 4u) == 0u)
				{
					held_noise = noise.next();
				}
				const float env = std::pow(envelope_ar(t, 0.004f, duration), 1.25f);
				const float sig = (0.5f * square_wave(phase, 0.5f) + 0.5f * held_noise) *
					env * 0.52f;
				pcm[i] = to_pcm16(sig);
			}
			return pcm;
		}

		std::vector<int16_t> synth_victory_fanfare()
		{
			constexpr std::array<ArpeggioNote, 5> notes = { {
				{ 60, 0.00f, 0.10f, 0.30f, 0.25f, false }, // C4
				{ 64, 0.09f, 0.10f, 0.30f, 0.25f, false }, // E4
				{ 67, 0.18f, 0.10f, 0.32f, 0.25f, false }, // G4
				{ 72, 0.27f, 0.34f, 0.38f, 0.50f, false }, // C5
				{ 60, 0.27f, 0.34f, 0.28f, 0.50f, true },  // C4 bass
			} };
			return synth_arpeggio(0.62f, notes.data(), notes.size());
		}

		std::vector<int16_t> synth_defeat_sting()
		{
			constexpr std::array<ArpeggioNote, 5> notes = { {
				{ 62, 0.00f, 0.15f, 0.30f, 0.50f, false }, // D4
				{ 61, 0.13f, 0.15f, 0.30f, 0.50f, false }, // Db4
				{ 60, 0.26f, 0.16f, 0.30f, 0.50f, false }, // C4
				{ 56, 0.39f, 0.20f, 0.34f, 0.50f, false }, // Ab3
				{ 44, 0.39f, 0.20f, 0.30f, 0.50f, true },  // Ab2 bass
			} };
			return synth_arpeggio(0.60f, notes.data(), notes.size());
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
				const float raw = noise.next();
				// High-pass rip texture with subtle periodic stutter.
				const float hp = raw - 0.7f * prev;
				prev = raw;
				const float flutter = 0.65f + 0.35f * std::sin(t * 210.0f);
				const float env = envelope_ar(t, 0.012f, duration) *
					(0.75f + 0.25f * progress);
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
				phase += freq * inv_sr;
				const float snap_env = envelope_ar(t, 0.002f, 0.032f);
				const float tone_env = envelope_ar(t, 0.005f, duration);
				const float sig = noise.next() * snap_env * 0.45f +
					triangle_wave(phase) * tone_env * 0.30f;
				pcm[i] = to_pcm16(sig);
			}
			return pcm;
		}

		std::vector<int16_t> synth_rare_reveal()
		{
			constexpr std::array<ArpeggioNote, 6> notes = { {
				{ 72, 0.00f, 0.14f, 0.24f, 0.125f, false }, // C5
				{ 76, 0.06f, 0.14f, 0.24f, 0.125f, false }, // E5
				{ 79, 0.12f, 0.16f, 0.26f, 0.125f, false }, // G5
				{ 84, 0.18f, 0.32f, 0.30f, 0.25f, false },  // C6
				{ 88, 0.24f, 0.30f, 0.24f, 0.25f, true },   // E6
				{ 91, 0.30f, 0.26f, 0.22f, 0.125f, true },  // G6
			} };
			return synth_arpeggio(0.56f, notes.data(), notes.size(), 0.08f, 0x7F4A7C15u);
		}

		std::vector<int16_t> synth_sweep(float f0, float f1, float duration, float gain, float duty, float noise_mix, std::uint32_t seed)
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
				phase += freq * inv_sr;
				const float env = envelope_ar(t, 0.005f, duration);
				const float tone = square_wave(phase, duty) * (1.0f - noise_mix) + noise.next() * noise_mix;
				pcm[i] = to_pcm16(tone * env * gain);
			}
			return pcm;
		}

		std::vector<int16_t> synth_trophy_fanfare()
		{
			constexpr std::array<ArpeggioNote, 6> notes = { {
				{ 64, 0.00f, 0.12f, 0.28f, 0.25f, false },
				{ 68, 0.08f, 0.12f, 0.30f, 0.25f, false },
				{ 71, 0.16f, 0.14f, 0.32f, 0.25f, false },
				{ 76, 0.24f, 0.42f, 0.38f, 0.50f, false },
				{ 64, 0.24f, 0.42f, 0.24f, 0.50f, true },
				{ 80, 0.32f, 0.34f, 0.22f, 0.25f, true },
			} };
			return synth_arpeggio(0.68f, notes.data(), notes.size());
		}

		labrador::WaveBankData build_sfx_bank_data()
		{
			labrador::WaveBankData bank;
			bank.name = sfx_bank_name;
			bank.waves.reserve(sfx_names.size());

			bank.waves.push_back(make_wave(sfx_names[0], synth_ui_tap()));
			bank.waves.push_back(make_wave(sfx_names[1], synth_ui_back()));
			bank.waves.push_back(make_wave(sfx_names[2], synth_card_draw()));
			bank.waves.push_back(make_wave(sfx_names[3], synth_land_tap()));
			bank.waves.push_back(make_wave(sfx_names[4], synth_spell_cast()));
			bank.waves.push_back(make_wave(sfx_names[5], synth_trigger_chime()));
			bank.waves.push_back(make_wave(sfx_names[6], synth_hit_damage()));
			bank.waves.push_back(make_wave(sfx_names[7], synth_creature_die()));
			bank.waves.push_back(make_wave(sfx_names[8], synth_victory_fanfare()));
			bank.waves.push_back(make_wave(sfx_names[9], synth_defeat_sting()));
			bank.waves.push_back(make_wave(sfx_names[10], synth_booster_tear()));
			bank.waves.push_back(make_wave(sfx_names[11], synth_card_flip()));
			bank.waves.push_back(make_wave(sfx_names[12], synth_rare_reveal()));
			bank.waves.push_back(make_wave(sfx_names[13], synth_sweep(420.0f, 90.0f, 0.14f, 0.56f, 0.5f, 0.55f, 0x1313u)));   // combat_clash
			bank.waves.push_back(make_wave(sfx_names[14], synth_sweep(260.0f, 180.0f, 0.10f, 0.44f, 0.25f, 0.20f, 0x1414u))); // shield_block
			bank.waves.push_back(make_wave(sfx_names[15], synth_sweep(980.0f, 1380.0f, 0.16f, 0.34f, 0.125f, 0.08f, 0x1515u))); // equip_clang
			bank.waves.push_back(make_wave(sfx_names[16], synth_sweep(880.0f, 120.0f, 0.24f, 0.40f, 0.25f, 0.45f, 0x1616u))); // exile_whoosh
			bank.waves.push_back(make_wave(sfx_names[17], synth_sweep(1240.0f, 220.0f, 0.20f, 0.48f, 0.5f, 0.65f, 0x1717u))); // counter_shatter
			bank.waves.push_back(make_wave(sfx_names[18], synth_sweep(660.0f, 990.0f, 0.15f, 0.28f, 0.125f, 0.0f, 0x1818u))); // scry_chime
			bank.waves.push_back(make_wave(sfx_names[19], synth_sweep(330.0f, 760.0f, 0.16f, 0.36f, 0.25f, 0.10f, 0x1919u))); // ability_activate
			bank.waves.push_back(make_wave(sfx_names[20], synth_sweep(220.0f, 140.0f, 0.07f, 0.32f, 0.5f, 0.15f, 0x2020u)));  // door_step
			bank.waves.push_back(make_wave(sfx_names[21], synth_trophy_fanfare()));                                            // trophy_fanfare
			return bank;
		}
	}

	void AudioManager::init(labrador::AudioDevice* device, labrador::AudioResources* resources)
	{
		this->device_ = nullptr;
		this->resources_ = nullptr;
		this->bank_handle_ = {};
		this->sfx_group_ = {};
		this->music_group_ = {};
		this->sfx_handles_.fill({});
		this->club_bgm_ = {};
		this->duel_bgm_ = {};
		this->boss_bgm_ = {};
		this->active_track_ = BgmTrack::none;
		this->fading_out_track_ = BgmTrack::none;
		this->active_gain_ = 0.0f;
		this->fade_out_gain_ = 0.0f;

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
				device,
				wave_bank,
				labrador::Registry<labrador::SoundBank::SoundEffect>("SoundEffect"));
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

	void AudioManager::bind_music(
		labrador::AudioResources::MusicHandle club_bgm,
		labrador::AudioResources::MusicHandle duel_bgm,
		labrador::AudioResources::MusicHandle boss_bgm)
	{
		this->club_bgm_ = club_bgm;
		this->duel_bgm_ = duel_bgm;
		this->boss_bgm_ = boss_bgm;

		this->assign_music_group(this->club_bgm_);
		this->assign_music_group(this->duel_bgm_);
		this->assign_music_group(this->boss_bgm_);

		if (this->unlocked_ && this->desired_track_ != BgmTrack::none &&
			this->active_track_ == BgmTrack::none)
		{
			this->apply_desired_bgm();
		}
	}

	void AudioManager::apply_settings(float sfx_volume, float music_volume, bool muted)
	{
		this->sfx_volume_ = sanitize_level(sfx_volume, 0.0f, 1.0f, 0.0f);
		this->music_volume_ = sanitize_level(music_volume, 0.0f, 1.0f, 0.0f);
		this->muted_ = muted;
		this->push_group_volumes();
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
		if (!this->unlocked_ || this->muted_ ||
			this->device_ == nullptr || this->resources_ == nullptr ||
			!this->bank_handle_.valid())
		{
			return;
		}

		const std::size_t index = static_cast<std::size_t>(id);
		if (index >= sfx_count)
		{
			return;
		}

		const float safe_volume = sanitize_level(volume, 0.0f, 1.0f, 0.0f);
		const float safe_pitch = sanitize_level(pitch, -1.0f, 1.0f, 0.0f);
		if (safe_volume <= 0.0f)
		{
			return;
		}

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
			}
		}
		catch (const std::out_of_range&)
		{
		}
	}

	void AudioManager::request_bgm(BgmTrack track)
	{
		this->desired_track_ = track;
		if (!this->unlocked_)
		{
			return;
		}
		this->apply_desired_bgm();
	}

	void AudioManager::update(float dt)
	{
		if (!this->unlocked_ || this->resources_ == nullptr ||
			std::isnan(dt) || dt <= 0.0f)
		{
			return;
		}

		const float step = dt / crossfade_duration_sec;

		if (this->fading_out_track_ != BgmTrack::none)
		{
			this->fade_out_gain_ = std::max(0.0f, this->fade_out_gain_ - step);
			labrador::MusicStream* out_stream = this->music_stream(this->fading_out_track_);
			labrador::MusicStream* in_stream = this->music_stream(this->active_track_);
			if (out_stream != nullptr && out_stream != in_stream && out_stream->audible())
			{
				if (this->fade_out_gain_ <= 0.0f)
				{
					out_stream->stop();
				}
				else
				{
					out_stream->set_volume(this->fade_out_gain_);
				}
			}
			if (this->fade_out_gain_ <= 0.0f)
			{
				this->fading_out_track_ = BgmTrack::none;
			}
		}

		if (this->active_track_ != BgmTrack::none && this->active_gain_ < 1.0f)
		{
			this->active_gain_ = std::min(1.0f, this->active_gain_ + step);
			labrador::MusicStream* in_stream = this->music_stream(this->active_track_);
			if (in_stream != nullptr && in_stream->audible())
			{
				in_stream->set_volume(this->active_gain_);
			}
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

	labrador::MusicStream* AudioManager::music_stream(BgmTrack track) const noexcept
	{
		if (this->resources_ == nullptr)
		{
			return nullptr;
		}

		labrador::AudioResources::MusicHandle handle;
		switch (track)
		{
		case BgmTrack::club:
			handle = this->club_bgm_;
			break;
		case BgmTrack::duel:
			handle = this->duel_bgm_;
			break;
		case BgmTrack::boss:
			handle = this->boss_bgm_.valid() ? this->boss_bgm_ : this->duel_bgm_;
			break;
		case BgmTrack::none:
		default:
			return nullptr;
		}

		if (!handle.valid())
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

	void AudioManager::assign_music_group(
		labrador::AudioResources::MusicHandle handle) noexcept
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

	void AudioManager::push_group_volumes() noexcept
	{
		if (this->resources_ == nullptr)
		{
			return;
		}
		const float eff_sfx = this->muted_ ? 0.0f : this->sfx_volume_;
		const float eff_music = this->muted_ ? 0.0f : this->music_volume_;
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

	void AudioManager::apply_desired_bgm() noexcept
	{
		if (this->resources_ == nullptr || this->desired_track_ == this->active_track_)
		{
			return;
		}

		// Rapid switch back to the track that is still fading out: swap seamlessly.
		if (this->desired_track_ != BgmTrack::none &&
			this->desired_track_ == this->fading_out_track_)
		{
			std::swap(this->active_track_, this->fading_out_track_);
			std::swap(this->active_gain_, this->fade_out_gain_);
			return;
		}

		labrador::MusicStream* next_stream = this->music_stream(this->desired_track_);
		labrador::MusicStream* current_stream = this->music_stream(this->active_track_);

		// If a third track is already fading out, stop it immediately before recycling the slot.
		if (this->fading_out_track_ != BgmTrack::none)
		{
			labrador::MusicStream* old_fade = this->music_stream(this->fading_out_track_);
			if (old_fade != nullptr && old_fade != current_stream &&
				old_fade != next_stream && old_fade->audible())
			{
				old_fade->stop();
			}
			this->fading_out_track_ = BgmTrack::none;
			this->fade_out_gain_ = 0.0f;
		}

		if (this->active_track_ != BgmTrack::none &&
			current_stream != nullptr && current_stream->audible())
		{
			this->fading_out_track_ = this->active_track_;
			this->fade_out_gain_ = this->active_gain_;
		}

		this->active_track_ = this->desired_track_;
		if (this->active_track_ == BgmTrack::none)
		{
			this->active_gain_ = 0.0f;
			return;
		}

		if (this->fading_out_track_ != BgmTrack::none &&
			this->fade_out_gain_ > 0.0f)
		{
			this->active_gain_ = 0.0f;
		}
		else
		{
			this->active_gain_ = 1.0f;
		}

		if (next_stream != nullptr && next_stream->audible())
		{
			next_stream->play(true, this->active_gain_);
		}
	}
}
