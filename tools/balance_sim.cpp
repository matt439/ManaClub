#include "engine/assets/json.h"
#include "game/pack_loader.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"
#include "world/pack.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
	constexpr int k_max_steps_per_game = 4000;
	constexpr int k_max_games_per_pair = 1000000;
	constexpr int k_max_threads = 1024;
	constexpr std::size_t k_job_window_size = 8192;
	constexpr double k_deck_outlier_low = 0.25;
	constexpr double k_deck_outlier_high = 0.75;
	constexpr std::int64_t k_card_min_sample = 10;
	constexpr double k_card_iwd_outlier_threshold = 0.12;
	constexpr double k_card_stranded_play_rate_threshold = 0.20;
	constexpr std::size_t k_mana_curve_bins = 7; // 0, 1, 2, 3, 4, 5, 6+

	constexpr std::uint8_t k_card_flag_in_deck = 1u << 0;
	constexpr std::uint8_t k_card_flag_opening_hand = 1u << 1;
	constexpr std::uint8_t k_card_flag_drawn = 1u << 2;
	constexpr std::uint8_t k_card_flag_played = 1u << 3;
	constexpr std::uint8_t k_card_flag_played_from_hand = 1u << 4;
	constexpr std::uint8_t k_card_flag_cycled = 1u << 5;
	constexpr std::uint8_t k_card_flag_flashback = 1u << 6;
	constexpr std::uint8_t k_card_flag_mulliganed = 1u << 7;

	constexpr std::array<const char*, manaclub::rules::mana_color_count> k_color_keys{
		"W", "U", "B", "R", "G"
	};

	struct CliOptions
	{
		std::string pack_dir;
		int games_per_pair = 4;
		std::uint64_t seed = 1;
		manaclub::rules::AiDifficulty tier = manaclub::rules::AiDifficulty::veteran;
		bool json_output = false;
		int threads = 0; // 0 means auto-detect hardware_concurrency
		std::string out_path;
		std::string html_path;
		std::string baseline_path;
		bool fail_on_outlier = false;
		std::optional<std::int64_t> max_timeouts;
		std::optional<double> min_win_rate_pct;
		std::optional<double> max_win_rate_pct;
	};

	struct CardIndex
	{
		std::vector<std::string> ids;
		std::map<std::string, std::size_t, std::less<>> id_to_index;

		std::optional<std::size_t> find(std::string_view card_id) const noexcept
		{
			const auto it = this->id_to_index.find(card_id);
			if (it == this->id_to_index.end())
			{
				return std::nullopt;
			}
			return it->second;
		}
	};

	struct DeckProfile
	{
		std::int64_t total_cards = 0;
		std::int64_t land_count = 0;
		std::int64_t nonland_count = 0;
		std::uint64_t total_mana_value = 0;
		std::array<std::int64_t, k_mana_curve_bins> mana_curve{};
		std::array<std::int64_t, manaclub::rules::mana_color_count> color_cards{};
		std::int64_t colorless_cards = 0;
		std::array<std::int64_t, manaclub::rules::mana_color_count> color_pips{};
		std::array<std::int64_t, manaclub::rules::mana_color_count> land_sources{};
		std::int64_t type_land = 0;
		std::int64_t type_creature = 0;
		std::int64_t type_instant = 0;
		std::int64_t type_sorcery = 0;
		std::int64_t type_artifact = 0;
		std::int64_t type_enchantment = 0;
		std::vector<std::size_t> unique_card_indices;

		double avg_mana_value() const noexcept
		{
			if (this->nonland_count <= 0)
			{
				return 0.0;
			}
			return static_cast<double>(this->total_mana_value) /
				static_cast<double>(this->nonland_count);
		}
	};

	struct PairStats
	{
		std::int64_t wins_i = 0;
		std::int64_t wins_j = 0;
		std::int64_t draws = 0;
		std::int64_t timeouts = 0;
		std::int64_t total_games = 0;
		std::uint64_t total_turns = 0;
	};

	struct DeckStats
	{
		std::int64_t wins = 0;
		std::int64_t losses = 0;
		std::int64_t draws = 0;
		std::int64_t timeouts = 0;
		std::int64_t games = 0;
		std::uint64_t total_turns = 0;

		double win_rate() const noexcept
		{
			if (this->games <= 0)
			{
				return 0.0;
			}
			return static_cast<double>(this->wins) / static_cast<double>(this->games);
		}

		double avg_turns() const noexcept
		{
			if (this->games <= 0)
			{
				return 0.0;
			}
			return static_cast<double>(this->total_turns) / static_cast<double>(this->games);
		}
	};

	struct CardStats
	{
		std::int64_t games_in_deck = 0;
		std::int64_t in_opening_hand = 0;
		std::int64_t drawn_games = 0;
		std::int64_t played_games = 0;
		std::int64_t played_from_hand_games = 0;
		std::int64_t cycled_games = 0;
		std::int64_t flashback_games = 0;
		std::int64_t mulliganed_away = 0;
		std::int64_t wins_in_deck = 0;
		std::int64_t wins_opening_hand = 0;
		std::int64_t wins_when_drawn = 0;
		std::int64_t wins_when_played = 0;

		std::optional<double> wr_in_deck() const noexcept
		{
			if (this->games_in_deck <= 0)
			{
				return std::nullopt;
			}
			return static_cast<double>(this->wins_in_deck) /
				static_cast<double>(this->games_in_deck);
		}

		std::optional<double> wr_opening_hand() const noexcept
		{
			if (this->in_opening_hand <= 0)
			{
				return std::nullopt;
			}
			return static_cast<double>(this->wins_opening_hand) /
				static_cast<double>(this->in_opening_hand);
		}

		std::optional<double> wrwd() const noexcept
		{
			if (this->drawn_games <= 0)
			{
				return std::nullopt;
			}
			return static_cast<double>(this->wins_when_drawn) /
				static_cast<double>(this->drawn_games);
		}

		std::optional<double> wrwp() const noexcept
		{
			if (this->played_games <= 0)
			{
				return std::nullopt;
			}
			return static_cast<double>(this->wins_when_played) /
				static_cast<double>(this->played_games);
		}

		std::optional<double> iwd() const noexcept
		{
			const std::optional<double> w_drawn = this->wrwd();
			const std::optional<double> w_deck = this->wr_in_deck();
			if (!w_drawn.has_value() || !w_deck.has_value())
			{
				return std::nullopt;
			}
			return *w_drawn - *w_deck;
		}

		std::optional<double> play_rate() const noexcept
		{
			if (this->drawn_games <= 0)
			{
				return std::nullopt;
			}
			return static_cast<double>(this->played_from_hand_games) /
				static_cast<double>(this->drawn_games);
		}

		bool is_low_sample() const noexcept
		{
			return this->games_in_deck > 0 && this->drawn_games < k_card_min_sample;
		}

		bool is_high_iwd() const noexcept
		{
			const std::optional<double> val = this->iwd();
			return this->drawn_games >= k_card_min_sample &&
				val.has_value() &&
				*val >= k_card_iwd_outlier_threshold;
		}

		bool is_low_iwd() const noexcept
		{
			const std::optional<double> val = this->iwd();
			return this->drawn_games >= k_card_min_sample &&
				val.has_value() &&
				*val <= -k_card_iwd_outlier_threshold;
		}

		bool is_stranded(bool is_land) const noexcept
		{
			if (is_land || this->drawn_games < k_card_min_sample)
			{
				return false;
			}
			const std::optional<double> pr = this->play_rate();
			return pr.has_value() && *pr < k_card_stranded_play_rate_threshold;
		}

		std::string_view outlier_flag(bool is_land) const noexcept
		{
			if (this->is_high_iwd())
			{
				return "high_iwd";
			}
			if (this->is_low_iwd())
			{
				return "low_iwd";
			}
			if (this->is_stranded(is_land))
			{
				return "stranded";
			}
			if (this->is_low_sample())
			{
				return "low_sample";
			}
			return "none";
		}
	};

	struct GameCardTelemetry
	{
		std::uint32_t card_index = 0;
		std::uint8_t flags = 0;
	};

	struct GameOutcome
	{
		int winner = -1; // 0, 1, or -1 for draw/timeout
		bool timed_out = false;
		int turns = 1;
		std::array<std::vector<GameCardTelemetry>, 2> seat_cards;
	};

	struct GameJob
	{
		std::size_t job_id = 0;
		std::size_t pair_i = 0;
		std::size_t pair_j = 0;
		std::size_t p0 = 0;
		std::size_t p1 = 0;
		std::uint64_t seed = 0;
	};

	struct WorkerJobResult
	{
		std::size_t local_idx = 0;
		GameOutcome outcome;
	};

	struct BaselineDeck
	{
		std::string id;
		double win_rate = 0.0;
	};

	struct BaselineCard
	{
		std::string id;
		std::optional<double> wrwd;
		std::optional<double> wrwp;
		std::optional<double> iwd;
		std::optional<double> play_rate;
	};

	struct BaselineReport
	{
		std::string path;
		std::string pack_id;
		std::string tier;
		std::uint64_t seed = 0;
		std::int64_t total_games = 0;
		std::int64_t total_timeouts = 0;
		double avg_turns = 0.0;
		std::vector<std::string> deck_ids;
		std::map<std::string, BaselineDeck, std::less<>> decks;
		std::map<std::pair<std::string, std::string>, double> matrix_wr;
		std::map<std::string, BaselineCard, std::less<>> cards;
	};

	struct MatrixDeltaEntry
	{
		std::string row_id;
		std::string col_id;
		double current = 0.0;
		double baseline = 0.0;
		double delta = 0.0;
	};

	struct BaselineDiff
	{
		std::int64_t timeouts_delta = 0;
		double avg_turns_delta = 0.0;
		std::size_t decks_matched = 0;
		std::size_t cards_matched = 0;
		std::vector<std::string> new_decks;
		std::vector<std::string> removed_decks;
		std::vector<std::string> new_cards;
		std::vector<std::string> removed_cards;
		std::vector<MatrixDeltaEntry> matrix_deltas;
	};

	struct GateEvaluation
	{
		bool enabled = false;
		bool passed = true;
		std::vector<std::string> violations;
	};

	void print_usage(const char* argv0)
	{
		std::cerr
			<< "Usage: " << argv0
			<< " --pack <dir> [--games N] [--seed S] [--tier rookie|veteran|master]"
			<< " [--threads N] [--json] [--out <path>] [--html <path>]"
			<< " [--baseline <prev.json>] [--max-timeouts N] [--fail-on-outlier]"
			<< " [--min-win-rate <pct>] [--max-win-rate <pct>]\n";
	}

	bool all_ascii_digits(std::string_view text) noexcept
	{
		if (text.empty())
		{
			return false;
		}
		for (const char ch : text)
		{
			if (!std::isdigit(static_cast<unsigned char>(ch)))
			{
				return false;
			}
		}
		return true;
	}

	std::uint64_t parse_u64(std::string_view text, const char* flag)
	{
		if (text.empty())
		{
			throw std::runtime_error(std::string("Missing value for ") + flag);
		}
		if (!all_ascii_digits(text))
		{
			throw std::runtime_error(
				std::string("Invalid unsigned integer for ") + flag + ": '" + std::string(text) + "'");
		}
		std::string buf(text);
		errno = 0;
		char* end = nullptr;
		const unsigned long long val = std::strtoull(buf.c_str(), &end, 10);
		if (errno == ERANGE || end == buf.c_str() || *end != '\0')
		{
			throw std::runtime_error(
				std::string("Out-of-range unsigned integer for ") + flag + ": '" + buf + "'");
		}
		return static_cast<std::uint64_t>(val);
	}

	int parse_positive_int(std::string_view text, const char* flag, int max_value)
	{
		const std::uint64_t val = parse_u64(text, flag);
		if (val == 0 || val > static_cast<std::uint64_t>(max_value))
		{
			throw std::runtime_error(
				std::string("Value for ") + flag + " must be in [1, " +
				std::to_string(max_value) + "].");
		}
		return static_cast<int>(val);
	}

	std::int64_t parse_non_negative_i64(std::string_view text, const char* flag)
	{
		const std::uint64_t val = parse_u64(text, flag);
		if (val > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
		{
			throw std::runtime_error(
				std::string("Value for ") + flag + " exceeds int64 range.");
		}
		return static_cast<std::int64_t>(val);
	}

	double parse_percentage(std::string_view text, const char* flag)
	{
		if (text.empty())
		{
			throw std::runtime_error(std::string("Missing value for ") + flag);
		}
		if (std::isspace(static_cast<unsigned char>(text.front())) ||
			text.front() == '-' ||
			text.front() == '+')
		{
			throw std::runtime_error(
				std::string("Invalid percentage for ") + flag + ": '" + std::string(text) + "'");
		}
		std::string buf(text);
		errno = 0;
		char* end = nullptr;
		const double val = std::strtod(buf.c_str(), &end);
		if (errno == ERANGE || end == buf.c_str() || *end != '\0' || !std::isfinite(val))
		{
			throw std::runtime_error(
				std::string("Invalid percentage for ") + flag + ": '" + buf + "'");
		}
		if (val < 0.0 || val > 100.0)
		{
			throw std::runtime_error(
				std::string("Percentage for ") + flag + " must be in [0, 100].");
		}
		return val;
	}

	int resolve_thread_count(int requested) noexcept
	{
		if (requested > 0)
		{
			return std::min(requested, k_max_threads);
		}
		const unsigned int hw = std::thread::hardware_concurrency();
		if (hw == 0)
		{
			return 1;
		}
		return static_cast<int>(std::min<unsigned int>(hw, static_cast<unsigned int>(k_max_threads)));
	}

	CliOptions parse_args(int argc, char** argv)
	{
		CliOptions opts;
		for (int i = 1; i < argc; ++i)
		{
			const std::string_view arg(argv[i]);
			auto require_next = [&](const char* flag) -> std::string_view
			{
				if (i + 1 >= argc)
				{
					throw std::runtime_error(std::string("Missing argument after ") + flag);
				}
				return std::string_view(argv[++i]);
			};

			if (arg == "--pack")
			{
				opts.pack_dir = std::string(require_next("--pack"));
			}
			else if (arg == "--games")
			{
				opts.games_per_pair = parse_positive_int(
					require_next("--games"), "--games", k_max_games_per_pair);
			}
			else if (arg == "--seed")
			{
				opts.seed = parse_u64(require_next("--seed"), "--seed");
			}
			else if (arg == "--tier")
			{
				opts.tier = manaclub::rules::parse_ai_difficulty(require_next("--tier"));
			}
			else if (arg == "--threads")
			{
				opts.threads = parse_positive_int(
					require_next("--threads"), "--threads", k_max_threads);
			}
			else if (arg == "--json")
			{
				opts.json_output = true;
			}
			else if (arg == "--out")
			{
				opts.out_path = std::string(require_next("--out"));
				if (opts.out_path.empty())
				{
					throw std::runtime_error("Option --out requires a non-empty path.");
				}
			}
			else if (arg == "--html")
			{
				opts.html_path = std::string(require_next("--html"));
				if (opts.html_path.empty())
				{
					throw std::runtime_error("Option --html requires a non-empty path.");
				}
			}
			else if (arg == "--baseline")
			{
				opts.baseline_path = std::string(require_next("--baseline"));
				if (opts.baseline_path.empty())
				{
					throw std::runtime_error("Option --baseline requires a non-empty path.");
				}
			}
			else if (arg == "--max-timeouts")
			{
				opts.max_timeouts = parse_non_negative_i64(
					require_next("--max-timeouts"), "--max-timeouts");
			}
			else if (arg == "--fail-on-outlier")
			{
				opts.fail_on_outlier = true;
			}
			else if (arg == "--min-win-rate")
			{
				opts.min_win_rate_pct = parse_percentage(
					require_next("--min-win-rate"), "--min-win-rate");
			}
			else if (arg == "--max-win-rate")
			{
				opts.max_win_rate_pct = parse_percentage(
					require_next("--max-win-rate"), "--max-win-rate");
			}
			else if (arg == "--help" || arg == "-h")
			{
				print_usage(argv[0]);
				std::exit(0);
			}
			else
			{
				throw std::runtime_error("Unknown option: " + std::string(arg));
			}
		}

		if (opts.pack_dir.empty())
		{
			throw std::runtime_error("Required option --pack <dir> was not provided.");
		}
		if (opts.min_win_rate_pct.has_value() &&
			opts.max_win_rate_pct.has_value() &&
			*opts.min_win_rate_pct > *opts.max_win_rate_pct)
		{
			throw std::runtime_error("--min-win-rate cannot exceed --max-win-rate.");
		}
		opts.threads = resolve_thread_count(opts.threads);
		return opts;
	}

	int resolve_actor(const manaclub::rules::MatchState& match) noexcept
	{
		if (match.phase == manaclub::rules::Phase::mulligan)
		{
			return (!match.players[0].mulligan_kept || match.players[0].bottom_cards_needed > 0)
				? 0
				: 1;
		}
		if (manaclub::rules::needs_scry_choice(match))
		{
			return match.pending_scry()->player;
		}
		if (manaclub::rules::needs_forced_discard(match))
		{
			return match.pending_discard()->player;
		}
		if (manaclub::rules::needs_forced_sacrifice(match))
		{
			return match.pending_sacrifice()->player;
		}
		if (manaclub::rules::needs_land_fetch(match))
		{
			return match.pending_land_fetch()->player;
		}
		if (manaclub::rules::needs_trigger_target(match))
		{
			return match.pending_triggers.front().controller;
		}
		if (manaclub::rules::needs_attacker_declaration(match))
		{
			return match.active_player;
		}
		if (manaclub::rules::needs_blocker_declaration(match))
		{
			return 1 - match.active_player;
		}
		if (manaclub::rules::needs_cleanup_discard(match))
		{
			return match.active_player;
		}
		return match.priority_player;
	}

	std::uint64_t mix_seed(std::uint64_t a, std::uint64_t b) noexcept
	{
		std::uint64_t z = a ^ ((b + 0x9e3779b97f4a7c15ULL) * 0xbf58476d1ce4e5b9ULL);
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31);
	}

	CardIndex build_card_index(const manaclub::world::PackData& pack)
	{
		std::set<std::string> unique_ids;
		for (const manaclub::rules::CardDef& card : pack.cards)
		{
			unique_ids.insert(card.id);
		}
		for (const manaclub::world::DeckDef& deck : pack.decks)
		{
			for (const manaclub::world::DeckEntry& entry : deck.entries)
			{
				if (entry.count > 0)
				{
					unique_ids.insert(entry.card_id);
				}
			}
		}

		CardIndex index;
		index.ids.reserve(unique_ids.size());
		for (const std::string& id : unique_ids)
		{
			const std::size_t idx = index.ids.size();
			index.ids.push_back(id);
			index.id_to_index.emplace(index.ids.back(), idx);
		}
		return index;
	}

	DeckProfile build_deck_profile(
		const manaclub::world::DeckDef& deck,
		const manaclub::rules::CardCatalog& catalog,
		const CardIndex& card_index)
	{
		DeckProfile profile;
		std::set<std::size_t> unique_cards;

		for (const manaclub::world::DeckEntry& entry : deck.entries)
		{
			if (entry.count <= 0)
			{
				continue;
			}
			const std::int64_t count = static_cast<std::int64_t>(entry.count);
			profile.total_cards += count;
			if (const std::optional<std::size_t> idx = card_index.find(entry.card_id))
			{
				unique_cards.insert(*idx);
			}

			const manaclub::rules::CardDef* def = catalog.find(entry.card_id);
			if (def == nullptr)
			{
				continue;
			}

			switch (def->type)
			{
			case manaclub::rules::CardType::land:
				profile.type_land += count;
				break;
			case manaclub::rules::CardType::creature:
				profile.type_creature += count;
				break;
			case manaclub::rules::CardType::instant:
				profile.type_instant += count;
				break;
			case manaclub::rules::CardType::sorcery:
				profile.type_sorcery += count;
				break;
			case manaclub::rules::CardType::artifact:
				profile.type_artifact += count;
				break;
			case manaclub::rules::CardType::enchantment:
				profile.type_enchantment += count;
				break;
			}

			if (def->type == manaclub::rules::CardType::land)
			{
				profile.land_count += count;
				const auto produced = manaclub::rules::card_mana_colors(*def);
				for (const manaclub::rules::ManaColor c : produced)
				{
					profile.land_sources[manaclub::rules::color_index(c)] += count;
				}
			}
			else
			{
				profile.nonland_count += count;
				const int mv = std::max(0, def->cost.total());
				profile.total_mana_value +=
					static_cast<std::uint64_t>(mv) * static_cast<std::uint64_t>(count);
				const std::size_t bin = std::min<std::size_t>(
					static_cast<std::size_t>(mv), k_mana_curve_bins - 1);
				profile.mana_curve[bin] += count;

				bool has_cost_color = false;
				for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
				{
					if (def->cost.colored[c] > 0)
					{
						has_cost_color = true;
						profile.color_cards[c] += count;
						profile.color_pips[c] += static_cast<std::int64_t>(def->cost.colored[c]) * count;
					}
				}
				if (!has_cost_color)
				{
					if (def->color.has_value())
					{
						profile.color_cards[manaclub::rules::color_index(*def->color)] += count;
					}
					else
					{
						profile.colorless_cards += count;
					}
				}
			}
		}

		profile.unique_card_indices.assign(unique_cards.begin(), unique_cards.end());
		return profile;
	}

	std::string card_color_code(const manaclub::rules::CardDef& def)
	{
		int count = 0;
		char single = 'C';
		for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
		{
			if (def.cost.colored[c] > 0)
			{
				++count;
				single = manaclub::rules::to_char(static_cast<manaclub::rules::ManaColor>(c));
			}
		}
		if (count > 1)
		{
			return "M";
		}
		if (count == 1)
		{
			return std::string(1, single);
		}
		if (def.type == manaclub::rules::CardType::land)
		{
			const auto produced = manaclub::rules::card_mana_colors(def);
			if (produced.size() > 1)
			{
				return "M";
			}
			if (produced.size() == 1)
			{
				return std::string(1, manaclub::rules::to_char(produced[0]));
			}
			return "C";
		}
		if (def.color.has_value())
		{
			return std::string(1, manaclub::rules::to_char(*def.color));
		}
		return "C";
	}

	void copy_hand_snapshot(
		const std::vector<std::string>& src,
		std::vector<std::string>& dst)
	{
		dst.resize(src.size());
		for (std::size_t i = 0; i < src.size(); ++i)
		{
			dst[i] = src[i];
		}
	}

	void mark_hand_cards(
		const CardIndex& card_index,
		const std::vector<std::string>& hand,
		std::vector<std::uint8_t>& seat_flags,
		std::uint8_t flag)
	{
		for (const std::string& card_id : hand)
		{
			if (const std::optional<std::size_t> idx = card_index.find(card_id))
			{
				seat_flags[*idx] = static_cast<std::uint8_t>(seat_flags[*idx] | flag);
			}
		}
	}

	void detect_drawn_cards(
		const CardIndex& card_index,
		const std::vector<std::string>& prev_hand,
		const std::vector<std::string>& cur_hand,
		std::optional<std::size_t> removed_idx_a,
		std::optional<std::size_t> removed_idx_b,
		std::vector<std::uint8_t>& matched_buf,
		std::vector<std::uint8_t>& seat_flags)
	{
		matched_buf.assign(prev_hand.size(), 0u);
		if (removed_idx_a.has_value() && *removed_idx_a < matched_buf.size())
		{
			matched_buf[*removed_idx_a] = 1u;
		}
		if (removed_idx_b.has_value() && *removed_idx_b < matched_buf.size())
		{
			matched_buf[*removed_idx_b] = 1u;
		}

		for (const std::string& card_id : cur_hand)
		{
			bool matched = false;
			for (std::size_t i = 0; i < prev_hand.size(); ++i)
			{
				if (matched_buf[i] == 0u && prev_hand[i] == card_id)
				{
					matched_buf[i] = 1u;
					matched = true;
					break;
				}
			}
			if (!matched)
			{
				if (const std::optional<std::size_t> idx = card_index.find(card_id))
				{
					seat_flags[*idx] = static_cast<std::uint8_t>(seat_flags[*idx] | k_card_flag_drawn);
				}
			}
		}
	}

	GameOutcome run_game(
		const manaclub::world::PackData& pack,
		const manaclub::rules::CardCatalog& catalog,
		const CardIndex& card_index,
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		const std::vector<std::size_t>& unique_cards_0,
		const std::vector<std::size_t>& unique_cards_1,
		std::uint64_t seed,
		manaclub::rules::AiDifficulty tier)
	{
		manaclub::rules::MatchState match = manaclub::rules::create_match_with_mulligan(
			deck_0,
			deck_1,
			seed,
			0,
			pack.max_creature_slots,
			pack.max_support_slots);
		match.record_log = false;
		match.record_commands = false;

		const std::size_t num_cards = card_index.ids.size();
		std::array<std::vector<std::uint8_t>, 2> seat_flags{
			std::vector<std::uint8_t>(num_cards, 0u),
			std::vector<std::uint8_t>(num_cards, 0u)
		};
		for (const std::size_t idx : unique_cards_0)
		{
			seat_flags[0][idx] |= k_card_flag_in_deck;
		}
		for (const std::size_t idx : unique_cards_1)
		{
			seat_flags[1][idx] |= k_card_flag_in_deck;
		}

		std::array<std::vector<std::string>, 2> prev_hand;
		std::array<std::size_t, 2> prev_lib_size{ 0, 0 };
		if (match.phase != manaclub::rules::Phase::mulligan)
		{
			for (std::size_t s = 0; s < 2; ++s)
			{
				mark_hand_cards(
					card_index,
					match.players[s].hand,
					seat_flags[s],
					static_cast<std::uint8_t>(k_card_flag_opening_hand | k_card_flag_drawn));
				copy_hand_snapshot(match.players[s].hand, prev_hand[s]);
				prev_lib_size[s] = match.players[s].library.size();
			}
		}

		std::vector<std::size_t> mulliganed_indices;
		std::vector<std::uint8_t> matched_buf;

		int steps = 0;
		while (!manaclub::rules::match_over(match) && steps < k_max_steps_per_game)
		{
			const manaclub::rules::Phase prev_phase = match.phase;
			const int actor = resolve_actor(match);
			const auto actor_idx = static_cast<std::size_t>(actor);
			const manaclub::rules::AiDecision decision =
				manaclub::rules::choose_ai_action(match, catalog, actor, tier);

			mulliganed_indices.clear();
			std::optional<std::size_t> action_card_idx;
			std::uint8_t action_card_flag = 0u;
			std::optional<std::size_t> removed_hand_idx_a;
			std::optional<std::size_t> removed_hand_idx_b;

			const manaclub::rules::PlayerState& actor_state = match.players[actor_idx];
			switch (decision.kind)
			{
			case manaclub::rules::AiActionKind::mulligan:
				for (const std::string& cid : actor_state.hand)
				{
					if (const std::optional<std::size_t> idx = card_index.find(cid))
					{
						mulliganed_indices.push_back(*idx);
					}
				}
				break;
			case manaclub::rules::AiActionKind::bottom_card:
				if (decision.hand_index < actor_state.hand.size())
				{
					if (const std::optional<std::size_t> idx =
							card_index.find(actor_state.hand[decision.hand_index]))
					{
						mulliganed_indices.push_back(*idx);
					}
				}
				break;
			case manaclub::rules::AiActionKind::play_land:
				if (decision.hand_index < actor_state.hand.size())
				{
					action_card_idx = card_index.find(actor_state.hand[decision.hand_index]);
					action_card_flag = static_cast<std::uint8_t>(
						k_card_flag_played | k_card_flag_played_from_hand);
					removed_hand_idx_a = decision.hand_index;
				}
				break;
			case manaclub::rules::AiActionKind::cast_spell:
				if (decision.hand_index < actor_state.hand.size())
				{
					action_card_idx = card_index.find(actor_state.hand[decision.hand_index]);
					action_card_flag = static_cast<std::uint8_t>(
						k_card_flag_played | k_card_flag_played_from_hand);
					removed_hand_idx_a = decision.hand_index;
					removed_hand_idx_b = decision.additional_cost_hand_index;
				}
				break;
			case manaclub::rules::AiActionKind::cycle_card:
				if (decision.hand_index < actor_state.hand.size())
				{
					action_card_idx = card_index.find(actor_state.hand[decision.hand_index]);
					action_card_flag = k_card_flag_cycled;
					removed_hand_idx_a = decision.hand_index;
				}
				break;
			case manaclub::rules::AiActionKind::cast_flashback:
				if (decision.graveyard_index < actor_state.graveyard.size())
				{
					action_card_idx = card_index.find(actor_state.graveyard[decision.graveyard_index]);
					action_card_flag = static_cast<std::uint8_t>(
						k_card_flag_played | k_card_flag_flashback);
					removed_hand_idx_b = decision.additional_cost_hand_index;
				}
				break;
			case manaclub::rules::AiActionKind::discard_card:
			case manaclub::rules::AiActionKind::forced_discard:
				removed_hand_idx_a = decision.hand_index;
				break;
			case manaclub::rules::AiActionKind::pass:
			case manaclub::rules::AiActionKind::keep:
			case manaclub::rules::AiActionKind::declare_attackers:
			case manaclub::rules::AiActionKind::declare_blockers:
			case manaclub::rules::AiActionKind::order_blockers:
			case manaclub::rules::AiActionKind::choose_trigger_target:
			case manaclub::rules::AiActionKind::activate_ability:
			case manaclub::rules::AiActionKind::activate_equip:
			case manaclub::rules::AiActionKind::scry_choice:
			case manaclub::rules::AiActionKind::forced_sacrifice:
			case manaclub::rules::AiActionKind::land_fetch:
				break;
			}

			if (!manaclub::rules::apply_ai_decision(match, catalog, actor, decision))
			{
				break;
			}

			for (const std::size_t idx : mulliganed_indices)
			{
				seat_flags[actor_idx][idx] = static_cast<std::uint8_t>(
					seat_flags[actor_idx][idx] | k_card_flag_mulliganed);
			}
			if (action_card_idx.has_value())
			{
				seat_flags[actor_idx][*action_card_idx] = static_cast<std::uint8_t>(
					seat_flags[actor_idx][*action_card_idx] | action_card_flag);
			}

			if (prev_phase == manaclub::rules::Phase::mulligan &&
				match.phase != manaclub::rules::Phase::mulligan)
			{
				for (std::size_t s = 0; s < 2; ++s)
				{
					mark_hand_cards(
						card_index,
						match.players[s].hand,
						seat_flags[s],
						static_cast<std::uint8_t>(k_card_flag_opening_hand | k_card_flag_drawn));
					copy_hand_snapshot(match.players[s].hand, prev_hand[s]);
					prev_lib_size[s] = match.players[s].library.size();
				}
			}
			else if (prev_phase != manaclub::rules::Phase::mulligan)
			{
				for (std::size_t s = 0; s < 2; ++s)
				{
					const std::size_t cur_lib_size = match.players[s].library.size();
					const std::optional<std::size_t> rem_a =
						(s == actor_idx) ? removed_hand_idx_a : std::nullopt;
					const std::optional<std::size_t> rem_b =
						(s == actor_idx) ? removed_hand_idx_b : std::nullopt;
					std::size_t removed_count = 0;
					if (rem_a.has_value() && *rem_a < prev_hand[s].size())
					{
						++removed_count;
					}
					if (rem_b.has_value() &&
						*rem_b < prev_hand[s].size() &&
						(!rem_a.has_value() || *rem_b != *rem_a))
					{
						++removed_count;
					}
					if (cur_lib_size < prev_lib_size[s] ||
						match.players[s].hand.size() + removed_count > prev_hand[s].size())
					{
						detect_drawn_cards(
							card_index,
							prev_hand[s],
							match.players[s].hand,
							rem_a,
							rem_b,
							matched_buf,
							seat_flags[s]);
					}
					copy_hand_snapshot(match.players[s].hand, prev_hand[s]);
					prev_lib_size[s] = cur_lib_size;
				}
			}

			++steps;
		}

		GameOutcome out;
		out.turns = std::max(1, match.turn_number);
		if (!manaclub::rules::match_over(match))
		{
			out.timed_out = true;
			out.winner = -1;
		}
		else if (match.winner.has_value())
		{
			out.winner = *match.winner;
		}

		for (std::size_t s = 0; s < 2; ++s)
		{
			std::size_t count = 0;
			for (const std::uint8_t f : seat_flags[s])
			{
				if (f != 0u)
				{
					++count;
				}
			}
			out.seat_cards[s].reserve(count);
			for (std::size_t idx = 0; idx < num_cards; ++idx)
			{
				const std::uint8_t f = seat_flags[s][idx];
				if (f != 0u)
				{
					out.seat_cards[s].push_back(GameCardTelemetry{
						static_cast<std::uint32_t>(idx),
						f
					});
				}
			}
		}
		return out;
	}

	void merge_job_outcome(
		const GameJob& job,
		const GameOutcome& outcome,
		std::vector<std::vector<PairStats>>& matrix,
		std::vector<DeckStats>& deck_stats,
		std::vector<CardStats>& card_stats,
		std::int64_t& total_games,
		std::uint64_t& total_turns,
		std::int64_t& total_timeouts) noexcept
	{
		PairStats& ps = matrix[job.pair_i][job.pair_j];
		++ps.total_games;
		ps.total_turns += static_cast<std::uint64_t>(outcome.turns);
		++total_games;
		total_turns += static_cast<std::uint64_t>(outcome.turns);
		++deck_stats[job.pair_i].games;
		++deck_stats[job.pair_j].games;
		deck_stats[job.pair_i].total_turns += static_cast<std::uint64_t>(outcome.turns);
		deck_stats[job.pair_j].total_turns += static_cast<std::uint64_t>(outcome.turns);

		if (outcome.timed_out)
		{
			++ps.timeouts;
			++deck_stats[job.pair_i].timeouts;
			++deck_stats[job.pair_j].timeouts;
			++total_timeouts;
		}

		if (outcome.winner < 0)
		{
			++ps.draws;
			++deck_stats[job.pair_i].draws;
			++deck_stats[job.pair_j].draws;
		}
		else
		{
			const std::size_t winner_deck = (outcome.winner == 0) ? job.p0 : job.p1;
			if (winner_deck == job.pair_i)
			{
				++ps.wins_i;
				++deck_stats[job.pair_i].wins;
				++deck_stats[job.pair_j].losses;
			}
			else
			{
				++ps.wins_j;
				++deck_stats[job.pair_j].wins;
				++deck_stats[job.pair_i].losses;
			}
		}

		for (int s = 0; s < 2; ++s)
		{
			const bool seat_won = (outcome.winner == s);
			for (const GameCardTelemetry& entry : outcome.seat_cards[static_cast<std::size_t>(s)])
			{
				CardStats& cs = card_stats[static_cast<std::size_t>(entry.card_index)];
				const std::uint8_t f = entry.flags;
				if ((f & k_card_flag_in_deck) != 0u)
				{
					++cs.games_in_deck;
					if (seat_won)
					{
						++cs.wins_in_deck;
					}
				}
				if ((f & k_card_flag_opening_hand) != 0u)
				{
					++cs.in_opening_hand;
					if (seat_won)
					{
						++cs.wins_opening_hand;
					}
				}
				if ((f & k_card_flag_drawn) != 0u)
				{
					++cs.drawn_games;
					if (seat_won)
					{
						++cs.wins_when_drawn;
					}
				}
				if ((f & k_card_flag_played) != 0u)
				{
					++cs.played_games;
					if (seat_won)
					{
						++cs.wins_when_played;
					}
				}
				if ((f & k_card_flag_played_from_hand) != 0u)
				{
					++cs.played_from_hand_games;
				}
				if ((f & k_card_flag_cycled) != 0u)
				{
					++cs.cycled_games;
				}
				if ((f & k_card_flag_flashback) != 0u)
				{
					++cs.flashback_games;
				}
				if ((f & k_card_flag_mulliganed) != 0u)
				{
					++cs.mulliganed_away;
				}
			}
		}
	}

	bool is_outlier(const DeckStats& s) noexcept
	{
		if (s.games <= 0)
		{
			return false;
		}
		const double wr = s.win_rate();
		return wr < k_deck_outlier_low || wr > k_deck_outlier_high;
	}

	std::optional<double> optional_delta(
		const std::optional<double>& cur,
		const std::optional<double>& base) noexcept
	{
		if (!cur.has_value() || !base.has_value())
		{
			return std::nullopt;
		}
		return *cur - *base;
	}

	void validate_color_map_object(const labrador::JsonValue& obj, bool include_colorless)
	{
		if (include_colorless)
		{
			constexpr std::array<std::string_view, 6> k_allowed{ "W", "U", "B", "R", "G", "colorless" };
			obj.reject_unknown_keys(k_allowed);
			for (const std::string_view k : k_allowed)
			{
				if (obj.has(std::string(k).c_str()))
				{
					(void)obj.integer64(std::string(k).c_str());
				}
			}
		}
		else
		{
			constexpr std::array<std::string_view, 5> k_allowed{ "W", "U", "B", "R", "G" };
			obj.reject_unknown_keys(k_allowed);
			for (const std::string_view k : k_allowed)
			{
				if (obj.has(std::string(k).c_str()))
				{
					(void)obj.integer64(std::string(k).c_str());
				}
			}
		}
	}

	std::uint64_t read_u64_field(const labrador::JsonValue& obj, const char* key)
	{
		return obj.uinteger64(key);
	}

	BaselineReport read_baseline_report(const std::string& path)
	{
		const labrador::JsonDocument doc = labrador::read_json_file(path.c_str());
		const labrador::JsonValue root = doc.root();
		constexpr std::array<std::string_view, 14> k_root_keys{
			"pack_id",
			"tier",
			"seed",
			"threads",
			"games_per_pair",
			"total_games",
			"total_timeouts",
			"avg_turns",
			"decks",
			"matrix",
			"outliers",
			"cards",
			"baseline_diff",
			"gates",
		};
		root.reject_unknown_keys(k_root_keys);

		BaselineReport rep;
		rep.path = path;
		rep.pack_id = root.string("pack_id");
		rep.tier = root.string("tier");
		rep.seed = read_u64_field(root, "seed");
		if (root.has("threads"))
		{
			(void)root.integer64("threads");
		}
		(void)root.integer64("games_per_pair");
		rep.total_games = root.integer64("total_games");
		rep.total_timeouts = root.integer64("total_timeouts");
		rep.avg_turns = root.number_double("avg_turns");

		const labrador::JsonValue decks_arr = root.array("decks");
		constexpr std::array<std::string_view, 21> k_deck_keys{
			"id",
			"name",
			"archetype_tag",
			"wins",
			"losses",
			"draws",
			"timeouts",
			"games",
			"win_rate",
			"avg_turns",
			"outlier",
			"total_cards",
			"land_count",
			"nonland_count",
			"avg_mana_value",
			"mana_curve",
			"color_breakdown",
			"type_counts",
			"baseline_win_rate",
			"win_rate_delta",
			"difficulty_tag",
		};
		rep.deck_ids.reserve(decks_arr.size());
		for (std::size_t i = 0; i < decks_arr.size(); ++i)
		{
			const labrador::JsonValue d = decks_arr.at(i);
			d.reject_unknown_keys(k_deck_keys);
			BaselineDeck bd;
			bd.id = d.string("id");
			bd.win_rate = d.number_double("win_rate");
			if (rep.decks.contains(bd.id))
			{
				throw std::runtime_error(
					"'" + path + "': duplicate deck id '" + bd.id + "' in decks[" +
					std::to_string(i) + "]");
			}
			if (d.has("color_breakdown"))
			{
				const labrador::JsonValue cb = d.object("color_breakdown");
				constexpr std::array<std::string_view, 3> k_cb_keys{ "cards", "pips", "land_sources" };
				cb.reject_unknown_keys(k_cb_keys);
				if (cb.has("cards"))
				{
					validate_color_map_object(cb.object("cards"), true);
				}
				if (cb.has("pips"))
				{
					validate_color_map_object(cb.object("pips"), false);
				}
				if (cb.has("land_sources"))
				{
					validate_color_map_object(cb.object("land_sources"), false);
				}
			}
			if (d.has("type_counts"))
			{
				const labrador::JsonValue tc = d.object("type_counts");
				constexpr std::array<std::string_view, 6> k_tc_keys{
					"land", "creature", "instant", "sorcery", "artifact", "enchantment"
				};
				tc.reject_unknown_keys(k_tc_keys);
				for (const std::string_view k : k_tc_keys)
				{
					if (tc.has(std::string(k).c_str()))
					{
						(void)tc.integer64(std::string(k).c_str());
					}
				}
			}
			if (d.has("mana_curve"))
			{
				const labrador::JsonValue mc = d.array("mana_curve");
				for (std::size_t b = 0; b < mc.size(); ++b)
				{
					(void)mc.at(b).as_integer64();
				}
			}
			rep.deck_ids.push_back(bd.id);
			rep.decks.emplace(bd.id, std::move(bd));
		}

		const labrador::JsonValue matrix = root.array("matrix");
		if (matrix.size() != rep.deck_ids.size())
		{
			throw std::runtime_error(
				"'" + path + "': matrix row count (" + std::to_string(matrix.size()) +
				") does not match decks count (" + std::to_string(rep.deck_ids.size()) + ").");
		}
		for (std::size_t i = 0; i < matrix.size(); ++i)
		{
			const labrador::JsonValue row = matrix.at(i);
			if (row.size() != rep.deck_ids.size())
			{
				throw std::runtime_error(
					"'" + path + "': matrix[" + std::to_string(i) + "] length (" +
					std::to_string(row.size()) + ") does not match decks count (" +
					std::to_string(rep.deck_ids.size()) + ").");
			}
			for (std::size_t j = 0; j < row.size(); ++j)
			{
				const labrador::JsonValue cell = row.at(j);
				if (cell.is_null())
				{
					continue;
				}
				const double wr = cell.as_number_double();
				rep.matrix_wr.emplace(std::make_pair(rep.deck_ids[i], rep.deck_ids[j]), wr);
			}
		}

		const labrador::JsonValue outliers = root.array("outliers");
		constexpr std::array<std::string_view, 3> k_outlier_keys{ "id", "win_rate", "flag" };
		for (std::size_t i = 0; i < outliers.size(); ++i)
		{
			outliers.at(i).reject_unknown_keys(k_outlier_keys);
		}

		if (root.has("cards"))
		{
			const labrador::JsonValue cards = root.array("cards");
			constexpr std::array<std::string_view, 37> k_card_keys{
				"id",
				"name",
				"type",
				"mana_cost",
				"mana_value",
				"color",
				"rarity",
				"games_in_deck",
				"in_opening_hand",
				"drawn_games",
				"played_games",
				"played_from_hand_games",
				"cycled_games",
				"flashback_games",
				"mulliganed_away",
				"wins_in_deck",
				"wins_opening_hand",
				"wins_when_drawn",
				"wins_when_played",
				"wr_in_deck",
				"wr_opening_hand",
				"wrwd",
				"wrwp",
				"iwd",
				"play_rate",
				"iwd_outlier",
				"stranded",
				"low_sample",
				"outlier_flag",
				"baseline_wrwd",
				"wrwd_delta",
				"baseline_wrwp",
				"wrwp_delta",
				"baseline_iwd",
				"iwd_delta",
				"baseline_play_rate",
				"play_rate_delta",
			};
			for (std::size_t i = 0; i < cards.size(); ++i)
			{
				const labrador::JsonValue c = cards.at(i);
				c.reject_unknown_keys(k_card_keys);
				BaselineCard bc;
				bc.id = c.string("id");
				if (rep.cards.contains(bc.id))
				{
					throw std::runtime_error(
						"'" + path + "': duplicate card id '" + bc.id + "' in cards[" +
						std::to_string(i) + "]");
				}
				if (c.has("wrwd"))
				{
					bc.wrwd = c.number_double("wrwd");
				}
				if (c.has("wrwp"))
				{
					bc.wrwp = c.number_double("wrwp");
				}
				if (c.has("iwd"))
				{
					bc.iwd = c.number_double("iwd");
				}
				if (c.has("play_rate"))
				{
					bc.play_rate = c.number_double("play_rate");
				}
				rep.cards.emplace(bc.id, std::move(bc));
			}
		}

		if (root.has("baseline_diff"))
		{
			const labrador::JsonValue bd = root.object("baseline_diff");
			constexpr std::array<std::string_view, 16> k_bd_keys{
				"baseline_path",
				"baseline_pack_id",
				"baseline_tier",
				"baseline_seed",
				"baseline_total_games",
				"baseline_total_timeouts",
				"timeouts_delta",
				"baseline_avg_turns",
				"avg_turns_delta",
				"decks_matched",
				"cards_matched",
				"new_decks",
				"removed_decks",
				"new_cards",
				"removed_cards",
				"matrix_deltas",
			};
			bd.reject_unknown_keys(k_bd_keys);
			if (bd.has("matrix_deltas"))
			{
				const labrador::JsonValue md = bd.array("matrix_deltas");
				constexpr std::array<std::string_view, 5> k_md_keys{
					"row_id", "col_id", "current", "baseline", "delta"
				};
				for (std::size_t i = 0; i < md.size(); ++i)
				{
					md.at(i).reject_unknown_keys(k_md_keys);
				}
			}
		}

		if (root.has("gates"))
		{
			const labrador::JsonValue g = root.object("gates");
			constexpr std::array<std::string_view, 6> k_gate_keys{
				"fail_on_outlier",
				"max_timeouts",
				"min_win_rate_pct",
				"max_win_rate_pct",
				"passed",
				"violations",
			};
			g.reject_unknown_keys(k_gate_keys);
		}

		return rep;
	}

	BaselineDiff compute_baseline_diff(
		const manaclub::world::PackData& pack,
		const CardIndex& card_index,
		const std::vector<std::vector<PairStats>>& matrix,
		std::int64_t total_timeouts,
		double avg_turns,
		const BaselineReport& baseline)
	{
		BaselineDiff diff;
		diff.timeouts_delta = total_timeouts - baseline.total_timeouts;
		diff.avg_turns_delta = avg_turns - baseline.avg_turns;

		std::set<std::string> current_decks;
		for (const manaclub::world::DeckDef& deck : pack.decks)
		{
			current_decks.insert(deck.id);
			if (baseline.decks.contains(deck.id))
			{
				++diff.decks_matched;
			}
			else
			{
				diff.new_decks.push_back(deck.id);
			}
		}
		for (const std::string& id : baseline.deck_ids)
		{
			if (!current_decks.contains(id))
			{
				diff.removed_decks.push_back(id);
			}
		}

		std::set<std::string> current_cards;
		for (const std::string& id : card_index.ids)
		{
			current_cards.insert(id);
			if (baseline.cards.contains(id))
			{
				++diff.cards_matched;
			}
			else
			{
				diff.new_cards.push_back(id);
			}
		}
		for (const auto& [id, _] : baseline.cards)
		{
			if (!current_cards.contains(id))
			{
				diff.removed_cards.push_back(id);
			}
		}

		const std::size_t n = pack.decks.size();
		for (std::size_t i = 0; i < n; ++i)
		{
			for (std::size_t j = 0; j < n; ++j)
			{
				if (i == j)
				{
					continue;
				}
				const PairStats& ps = (i < j) ? matrix[i][j] : matrix[j][i];
				if (ps.total_games <= 0)
				{
					continue;
				}
				const auto key = std::make_pair(pack.decks[i].id, pack.decks[j].id);
				const auto it = baseline.matrix_wr.find(key);
				if (it == baseline.matrix_wr.end())
				{
					continue;
				}
				const std::int64_t wins = (i < j) ? ps.wins_i : ps.wins_j;
				const double cur_wr = static_cast<double>(wins) / static_cast<double>(ps.total_games);
				diff.matrix_deltas.push_back(MatrixDeltaEntry{
					pack.decks[i].id,
					pack.decks[j].id,
					cur_wr,
					it->second,
					cur_wr - it->second
				});
			}
		}

		return diff;
	}

	GateEvaluation evaluate_gates(
		const CliOptions& opts,
		const manaclub::world::PackData& pack,
		const std::vector<DeckStats>& deck_stats,
		std::int64_t total_timeouts)
	{
		GateEvaluation eval;
		eval.enabled =
			opts.fail_on_outlier ||
			opts.max_timeouts.has_value() ||
			opts.min_win_rate_pct.has_value() ||
			opts.max_win_rate_pct.has_value();

		if (!eval.enabled)
		{
			return eval;
		}

		if (opts.max_timeouts.has_value() && total_timeouts > *opts.max_timeouts)
		{
			eval.violations.push_back(
				"Timeouts " + std::to_string(total_timeouts) +
				" exceeded --max-timeouts " + std::to_string(*opts.max_timeouts));
		}

		for (std::size_t i = 0; i < pack.decks.size(); ++i)
		{
			const DeckStats& ds = deck_stats[i];
			if (ds.games <= 0)
			{
				continue;
			}
			const double pct = ds.win_rate() * 100.0;
			if (opts.fail_on_outlier && is_outlier(ds))
			{
				std::ostringstream oss;
				oss << "Deck '" << pack.decks[i].id << "' is an outlier at "
					<< std::fixed << std::setprecision(1) << pct << "% win rate (<25% or >75%)";
				eval.violations.push_back(oss.str());
			}
			if (opts.min_win_rate_pct.has_value() && pct < *opts.min_win_rate_pct)
			{
				std::ostringstream oss;
				oss << "Deck '" << pack.decks[i].id << "' win rate "
					<< std::fixed << std::setprecision(1) << pct << "% is below --min-win-rate "
					<< *opts.min_win_rate_pct << "%";
				eval.violations.push_back(oss.str());
			}
			if (opts.max_win_rate_pct.has_value() && pct > *opts.max_win_rate_pct)
			{
				std::ostringstream oss;
				oss << "Deck '" << pack.decks[i].id << "' win rate "
					<< std::fixed << std::setprecision(1) << pct << "% exceeds --max-win-rate "
					<< *opts.max_win_rate_pct << "%";
				eval.violations.push_back(oss.str());
			}
		}

		eval.passed = eval.violations.empty();
		return eval;
	}

	void write_color_counts_object(
		labrador::JsonWriter& w,
		const std::array<std::int64_t, manaclub::rules::mana_color_count>& counts,
		std::optional<std::int64_t> colorless)
	{
		w.begin_object();
		for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
		{
			w.key(k_color_keys[c]);
			w.integer(counts[c]);
		}
		if (colorless.has_value())
		{
			w.key("colorless");
			w.integer(*colorless);
		}
		w.end_object();
	}

	std::string build_json_report(
		const manaclub::world::PackData& pack,
		const manaclub::rules::CardCatalog& catalog,
		const CardIndex& card_index,
		const CliOptions& opts,
		const std::vector<DeckProfile>& deck_profiles,
		const std::vector<std::vector<PairStats>>& matrix,
		const std::vector<DeckStats>& deck_stats,
		const std::vector<CardStats>& card_stats,
		std::int64_t total_games,
		std::uint64_t total_turns,
		std::int64_t total_timeouts,
		const BaselineReport* baseline,
		const BaselineDiff* diff,
		const GateEvaluation& gates)
	{
		const std::size_t n = pack.decks.size();
		const double avg_turns = total_games > 0
			? static_cast<double>(total_turns) / static_cast<double>(total_games)
			: 0.0;

		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("pack_id");
		w.string(pack.id);
		w.key("tier");
		w.string(manaclub::rules::to_string(opts.tier));
		w.key("seed");
		w.uinteger(opts.seed);
		w.key("threads");
		w.integer(static_cast<std::int64_t>(opts.threads));
		w.key("games_per_pair");
		w.integer(static_cast<std::int64_t>(opts.games_per_pair));
		w.key("total_games");
		w.integer(total_games);
		w.key("total_timeouts");
		w.integer(total_timeouts);
		w.key("avg_turns");
		w.number(avg_turns);

		w.key("decks");
		w.begin_array();
		for (std::size_t i = 0; i < n; ++i)
		{
			const DeckStats& ds = deck_stats[i];
			const DeckProfile& dp = deck_profiles[i];
			const double wr = ds.win_rate();

			w.begin_object();
			w.key("id");
			w.string(pack.decks[i].id);
			w.key("name");
			w.string(pack.decks[i].name);
			w.key("archetype_tag");
			w.string(pack.decks[i].archetype_tag);
			w.key("wins");
			w.integer(ds.wins);
			w.key("losses");
			w.integer(ds.losses);
			w.key("draws");
			w.integer(ds.draws);
			w.key("timeouts");
			w.integer(ds.timeouts);
			w.key("games");
			w.integer(ds.games);
			w.key("win_rate");
			w.number(wr);
			w.key("avg_turns");
			w.number(ds.avg_turns());
			w.key("outlier");
			w.boolean(is_outlier(ds));
			w.key("total_cards");
			w.integer(dp.total_cards);
			w.key("land_count");
			w.integer(dp.land_count);
			w.key("nonland_count");
			w.integer(dp.nonland_count);
			w.key("avg_mana_value");
			w.number(dp.avg_mana_value());

			w.key("mana_curve");
			w.begin_array();
			for (const std::int64_t count : dp.mana_curve)
			{
				w.integer(count);
			}
			w.end_array();

			w.key("color_breakdown");
			w.begin_object();
			w.key("cards");
			write_color_counts_object(w, dp.color_cards, dp.colorless_cards);
			w.key("pips");
			write_color_counts_object(w, dp.color_pips, std::nullopt);
			w.key("land_sources");
			write_color_counts_object(w, dp.land_sources, std::nullopt);
			w.end_object();

			w.key("type_counts");
			w.begin_object();
			w.key("land");
			w.integer(dp.type_land);
			w.key("creature");
			w.integer(dp.type_creature);
			w.key("instant");
			w.integer(dp.type_instant);
			w.key("sorcery");
			w.integer(dp.type_sorcery);
			w.key("artifact");
			w.integer(dp.type_artifact);
			w.key("enchantment");
			w.integer(dp.type_enchantment);
			w.end_object();

			if (baseline != nullptr)
			{
				const auto it = baseline->decks.find(pack.decks[i].id);
				if (it != baseline->decks.end())
				{
					w.key("baseline_win_rate");
					w.number(it->second.win_rate);
					w.key("win_rate_delta");
					w.number(wr - it->second.win_rate);
				}
			}
			w.end_object();
		}
		w.end_array();

		w.key("matrix");
		w.begin_array();
		for (std::size_t i = 0; i < n; ++i)
		{
			w.begin_array();
			for (std::size_t j = 0; j < n; ++j)
			{
				if (i == j)
				{
					w.null_value();
					continue;
				}
				const PairStats& ps = (i < j) ? matrix[i][j] : matrix[j][i];
				const std::int64_t wins = (i < j) ? ps.wins_i : ps.wins_j;
				const double wr = ps.total_games > 0
					? static_cast<double>(wins) / static_cast<double>(ps.total_games)
					: 0.0;
				w.number(wr);
			}
			w.end_array();
		}
		w.end_array();

		w.key("outliers");
		w.begin_array();
		for (std::size_t i = 0; i < n; ++i)
		{
			if (is_outlier(deck_stats[i]))
			{
				w.begin_object();
				w.key("id");
				w.string(pack.decks[i].id);
				w.key("win_rate");
				w.number(deck_stats[i].win_rate());
				w.key("flag");
				w.string(deck_stats[i].win_rate() < k_deck_outlier_low ? "low" : "high");
				w.end_object();
			}
		}
		w.end_array();

		w.key("cards");
		w.begin_array();
		for (std::size_t idx = 0; idx < card_index.ids.size(); ++idx)
		{
			const std::string& cid = card_index.ids[idx];
			const manaclub::rules::CardDef* def = catalog.find(cid);
			const bool is_land = def != nullptr && def->type == manaclub::rules::CardType::land;
			const CardStats& cs = card_stats[idx];
			const std::optional<double> wr_deck = cs.wr_in_deck();
			const std::optional<double> wr_open = cs.wr_opening_hand();
			const std::optional<double> wrwd = cs.wrwd();
			const std::optional<double> wrwp = cs.wrwp();
			const std::optional<double> iwd = cs.iwd();
			const std::optional<double> pr = cs.play_rate();

			w.begin_object();
			w.key("id");
			w.string(cid);
			w.key("name");
			w.string(def != nullptr ? def->name : cid);
			w.key("type");
			w.string(def != nullptr ? manaclub::rules::to_string(def->type) : std::string_view("unknown"));
			w.key("mana_cost");
			w.string(def != nullptr && !is_land ? manaclub::rules::format_mana_cost(def->cost) : std::string(""));
			w.key("mana_value");
			w.integer(def != nullptr && !is_land ? static_cast<std::int64_t>(std::max(0, def->cost.total())) : 0);
			w.key("color");
			w.string(def != nullptr ? card_color_code(*def) : std::string("C"));
			w.key("rarity");
			w.string(def != nullptr ? manaclub::rules::to_string(def->rarity) : std::string_view("unknown"));
			w.key("games_in_deck");
			w.integer(cs.games_in_deck);
			w.key("in_opening_hand");
			w.integer(cs.in_opening_hand);
			w.key("drawn_games");
			w.integer(cs.drawn_games);
			w.key("played_games");
			w.integer(cs.played_games);
			w.key("played_from_hand_games");
			w.integer(cs.played_from_hand_games);
			w.key("cycled_games");
			w.integer(cs.cycled_games);
			w.key("flashback_games");
			w.integer(cs.flashback_games);
			w.key("mulliganed_away");
			w.integer(cs.mulliganed_away);
			w.key("wins_in_deck");
			w.integer(cs.wins_in_deck);
			w.key("wins_opening_hand");
			w.integer(cs.wins_opening_hand);
			w.key("wins_when_drawn");
			w.integer(cs.wins_when_drawn);
			w.key("wins_when_played");
			w.integer(cs.wins_when_played);
			if (wr_deck.has_value())
			{
				w.key("wr_in_deck");
				w.number(*wr_deck);
			}
			if (wr_open.has_value())
			{
				w.key("wr_opening_hand");
				w.number(*wr_open);
			}
			if (wrwd.has_value())
			{
				w.key("wrwd");
				w.number(*wrwd);
			}
			if (wrwp.has_value())
			{
				w.key("wrwp");
				w.number(*wrwp);
			}
			if (iwd.has_value())
			{
				w.key("iwd");
				w.number(*iwd);
			}
			if (pr.has_value())
			{
				w.key("play_rate");
				w.number(*pr);
			}
			w.key("iwd_outlier");
			w.boolean(cs.is_high_iwd() || cs.is_low_iwd());
			w.key("stranded");
			w.boolean(cs.is_stranded(is_land));
			w.key("low_sample");
			w.boolean(cs.is_low_sample());
			w.key("outlier_flag");
			w.string(cs.outlier_flag(is_land));

			if (baseline != nullptr)
			{
				const auto it = baseline->cards.find(cid);
				if (it != baseline->cards.end())
				{
					const BaselineCard& bc = it->second;
					if (bc.wrwd.has_value())
					{
						w.key("baseline_wrwd");
						w.number(*bc.wrwd);
					}
					if (const std::optional<double> d = optional_delta(wrwd, bc.wrwd))
					{
						w.key("wrwd_delta");
						w.number(*d);
					}
					if (bc.wrwp.has_value())
					{
						w.key("baseline_wrwp");
						w.number(*bc.wrwp);
					}
					if (const std::optional<double> d = optional_delta(wrwp, bc.wrwp))
					{
						w.key("wrwp_delta");
						w.number(*d);
					}
					if (bc.iwd.has_value())
					{
						w.key("baseline_iwd");
						w.number(*bc.iwd);
					}
					if (const std::optional<double> d = optional_delta(iwd, bc.iwd))
					{
						w.key("iwd_delta");
						w.number(*d);
					}
					if (bc.play_rate.has_value())
					{
						w.key("baseline_play_rate");
						w.number(*bc.play_rate);
					}
					if (const std::optional<double> d = optional_delta(pr, bc.play_rate))
					{
						w.key("play_rate_delta");
						w.number(*d);
					}
				}
			}

			w.end_object();
		}
		w.end_array();

		if (baseline != nullptr && diff != nullptr)
		{
			w.key("baseline_diff");
			w.begin_object();
			w.key("baseline_path");
			w.string(baseline->path);
			w.key("baseline_pack_id");
			w.string(baseline->pack_id);
			w.key("baseline_tier");
			w.string(baseline->tier);
			w.key("baseline_seed");
			w.uinteger(baseline->seed);
			w.key("baseline_total_games");
			w.integer(baseline->total_games);
			w.key("baseline_total_timeouts");
			w.integer(baseline->total_timeouts);
			w.key("timeouts_delta");
			w.integer(diff->timeouts_delta);
			w.key("baseline_avg_turns");
			w.number(baseline->avg_turns);
			w.key("avg_turns_delta");
			w.number(diff->avg_turns_delta);
			w.key("decks_matched");
			w.integer(static_cast<std::int64_t>(diff->decks_matched));
			w.key("cards_matched");
			w.integer(static_cast<std::int64_t>(diff->cards_matched));

			w.key("new_decks");
			w.begin_array();
			for (const std::string& id : diff->new_decks)
			{
				w.string(id);
			}
			w.end_array();

			w.key("removed_decks");
			w.begin_array();
			for (const std::string& id : diff->removed_decks)
			{
				w.string(id);
			}
			w.end_array();

			w.key("new_cards");
			w.begin_array();
			for (const std::string& id : diff->new_cards)
			{
				w.string(id);
			}
			w.end_array();

			w.key("removed_cards");
			w.begin_array();
			for (const std::string& id : diff->removed_cards)
			{
				w.string(id);
			}
			w.end_array();

			w.key("matrix_deltas");
			w.begin_array();
			for (const MatrixDeltaEntry& entry : diff->matrix_deltas)
			{
				w.begin_object();
				w.key("row_id");
				w.string(entry.row_id);
				w.key("col_id");
				w.string(entry.col_id);
				w.key("current");
				w.number(entry.current);
				w.key("baseline");
				w.number(entry.baseline);
				w.key("delta");
				w.number(entry.delta);
				w.end_object();
			}
			w.end_array();
			w.end_object();
		}

		w.key("gates");
		w.begin_object();
		w.key("fail_on_outlier");
		w.boolean(opts.fail_on_outlier);
		if (opts.max_timeouts.has_value())
		{
			w.key("max_timeouts");
			w.integer(*opts.max_timeouts);
		}
		if (opts.min_win_rate_pct.has_value())
		{
			w.key("min_win_rate_pct");
			w.number(*opts.min_win_rate_pct);
		}
		if (opts.max_win_rate_pct.has_value())
		{
			w.key("max_win_rate_pct");
			w.number(*opts.max_win_rate_pct);
		}
		w.key("passed");
		w.boolean(gates.passed);
		w.key("violations");
		w.begin_array();
		for (const std::string& msg : gates.violations)
		{
			w.string(msg);
		}
		w.end_array();
		w.end_object();

		w.end_object();
		return w.finish() + "\n";
	}

	std::string escape_html(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		for (const char ch : text)
		{
			switch (ch)
			{
			case '&':
				out += "&amp;";
				break;
			case '<':
				out += "&lt;";
				break;
			case '>':
				out += "&gt;";
				break;
			case '"':
				out += "&quot;";
				break;
			case '\'':
				out += "&#39;";
				break;
			default:
				out.push_back(ch);
				break;
			}
		}
		return out;
	}

	std::string fmt_pct(const std::optional<double>& ratio, int precision = 1)
	{
		if (!ratio.has_value())
		{
			return "&mdash;";
		}
		std::ostringstream oss;
		oss << std::fixed << std::setprecision(precision) << (*ratio * 100.0) << "%";
		return oss.str();
	}

	std::string fmt_signed_pp(const std::optional<double>& ratio, int precision = 1)
	{
		if (!ratio.has_value())
		{
			return "&mdash;";
		}
		const double raw_pp = *ratio * 100.0;
		const double half_ulp = 0.5 * std::pow(10.0, -static_cast<double>(precision));
		const double pp = (std::fabs(raw_pp) < half_ulp) ? 0.0 : raw_pp;
		std::ostringstream oss;
		oss << std::fixed << std::setprecision(precision);
		if (pp >= 0.0)
		{
			oss << "+";
		}
		oss << pp << "pp";
		return oss.str();
	}

	std::string fmt_fixed(double value, int precision = 2)
	{
		std::ostringstream oss;
		oss << std::fixed << std::setprecision(precision) << value;
		return oss.str();
	}

	std::string fmt_sort_num(const std::optional<double>& value)
	{
		if (!value.has_value())
		{
			return "";
		}
		std::ostringstream oss;
		oss << std::fixed << std::setprecision(6) << *value;
		return oss.str();
	}

	std::string heatmap_bg(double wr)
	{
		const double clamped = std::clamp(wr, 0.0, 1.0);
		const double t = (clamped - 0.5) * 2.0; // -1 (low) .. 0 .. +1 (high)
		int r = 46;
		int g = 56;
		int b = 70;
		if (t >= 0.0)
		{
			// Neutral slate -> teal/green
			r = static_cast<int>(std::lround(46.0 + (26.0 - 46.0) * t));
			g = static_cast<int>(std::lround(56.0 + (122.0 - 56.0) * t));
			b = static_cast<int>(std::lround(70.0 + (104.0 - 70.0) * t));
		}
		else
		{
			// Neutral slate -> muted crimson
			const double u = -t;
			r = static_cast<int>(std::lround(46.0 + (148.0 - 46.0) * u));
			g = static_cast<int>(std::lround(56.0 + (54.0 - 56.0) * u));
			b = static_cast<int>(std::lround(70.0 + (62.0 - 70.0) * u));
		}
		std::ostringstream oss;
		oss << "rgb(" << r << "," << g << "," << b << ")";
		return oss.str();
	}

	std::string build_html_report(
		const manaclub::world::PackData& pack,
		const manaclub::rules::CardCatalog& catalog,
		const CardIndex& card_index,
		const CliOptions& opts,
		const std::vector<DeckProfile>& deck_profiles,
		const std::vector<std::vector<PairStats>>& matrix,
		const std::vector<DeckStats>& deck_stats,
		const std::vector<CardStats>& card_stats,
		std::int64_t total_games,
		std::uint64_t total_turns,
		std::int64_t total_timeouts,
		const BaselineReport* baseline,
		const BaselineDiff* diff,
		const GateEvaluation& gates)
	{
		const std::size_t n = pack.decks.size();
		const double avg_turns = total_games > 0
			? static_cast<double>(total_turns) / static_cast<double>(total_games)
			: 0.0;
		const bool has_baseline = baseline != nullptr && diff != nullptr;

		std::size_t deck_outlier_count = 0;
		for (const DeckStats& ds : deck_stats)
		{
			if (is_outlier(ds))
			{
				++deck_outlier_count;
			}
		}

		std::size_t card_flag_count = 0;
		for (std::size_t idx = 0; idx < card_index.ids.size(); ++idx)
		{
			const manaclub::rules::CardDef* def = catalog.find(card_index.ids[idx]);
			const bool is_land = def != nullptr && def->type == manaclub::rules::CardType::land;
			const CardStats& cs = card_stats[idx];
			if (cs.is_high_iwd() || cs.is_low_iwd() || cs.is_stranded(is_land))
			{
				++card_flag_count;
			}
		}

		std::ostringstream h;
		h << "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n"
			<< "<meta charset=\"utf-8\">\n"
			<< "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
			<< "<title>ManaClub Balance Report &mdash; " << escape_html(pack.id) << "</title>\n"
			<< "<style>\n"
			<< ":root{--bg:#0f141b;--panel:#171e28;--panel2:#1d2633;--border:#2b3648;"
			<< "--text:#e6edf5;--muted:#98a7bd;--teal:#36c2a0;--red:#f07178;--amber:#f2b84b;"
			<< "--blue:#68a7f5;--pill:#232e3e;}\n"
			<< "*{box-sizing:border-box}\n"
			<< "body{margin:0;padding:24px;background:var(--bg);color:var(--text);"
			<< "font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;line-height:1.4}\n"
			<< "h1{margin:0 0 6px;font-size:22px}h2{margin:28px 0 10px;font-size:17px}\n"
			<< ".sub{color:var(--muted);font-size:13px;margin-bottom:18px}\n"
			<< ".kpis{display:grid;grid-template-columns:repeat(auto-fit,minmax(145px,1fr));gap:10px;margin-bottom:20px}\n"
			<< ".kpi{background:var(--panel);border:1px solid var(--border);border-radius:8px;padding:12px 14px}\n"
			<< ".kpi .lbl{font-size:11px;text-transform:uppercase;letter-spacing:.05em;color:var(--muted)}\n"
			<< ".kpi .val{font-size:20px;font-weight:700;font-variant-numeric:tabular-nums;margin-top:4px}\n"
			<< ".kpi .dlt{font-size:12px;margin-top:2px;font-variant-numeric:tabular-nums}\n"
			<< ".panel{background:var(--panel);border:1px solid var(--border);border-radius:8px;padding:14px;overflow-x:auto}\n"
			<< "table{border-collapse:collapse;width:100%;font-size:13px;font-variant-numeric:tabular-nums}\n"
			<< "th,td{padding:7px 9px;border-bottom:1px solid var(--border);text-align:left;white-space:nowrap}\n"
			<< "th{background:var(--panel2);color:var(--muted);font-size:11px;text-transform:uppercase;"
			<< "letter-spacing:.04em;position:sticky;top:0;z-index:1}\n"
			<< "th.sortable{cursor:pointer;user-select:none}\n"
			<< "th.sortable:hover{color:var(--text)}\n"
			<< "td.num,th.num{text-align:right}\n"
			<< "td.ctr,th.ctr{text-align:center}\n"
			<< ".badge{display:inline-block;padding:2px 7px;border-radius:999px;font-size:11px;font-weight:600;margin-right:3px}\n"
			<< ".b-ok{background:#1c3d35;color:#62dfbe}.b-high{background:#472429;color:#ff9ba1}"
			<< ".b-low{background:#42341b;color:#f7c96b}.b-strand{background:#2d294a;color:#c2b5ff}"
			<< ".b-small{background:var(--pill);color:var(--muted)}\n"
			<< ".pos{color:var(--teal)}.neg{color:var(--red)}.mut{color:var(--muted)}\n"
			<< ".heat td.cell{text-align:center;font-weight:600;border:1px solid var(--bg);min-width:68px}\n"
			<< ".heat td.diag{background:#121821;color:#556377;text-align:center}\n"
			<< ".heat .cell-d{display:block;font-size:10px;font-weight:400;opacity:.92}\n"
			<< ".curve{display:inline-flex;align-items:flex-end;gap:2px;height:26px;vertical-align:middle}\n"
			<< ".curve .bar{width:8px;background:var(--blue);border-radius:2px 2px 0 0;min-height:2px}\n"
			<< ".pip{display:inline-block;min-width:18px;text-align:center;padding:1px 4px;border-radius:4px;"
			<< "font-size:10px;font-weight:700;margin-right:2px}\n"
			<< ".pip-W{background:#f0ead2;color:#2b281c}.pip-U{background:#2f78c4;color:#eef6ff}"
			<< ".pip-B{background:#342f3d;color:#e6e0f0;border:1px solid #595069}.pip-R{background:#c94a3f;color:#fff4f2}"
			<< ".pip-G{background:#35854f;color:#effbf2}.pip-M{background:#b58c38;color:#1c1608}"
			<< ".pip-C{background:#4e5a6b;color:#e9eef5}\n"
			<< ".controls{display:flex;flex-wrap:wrap;gap:10px;align-items:center;margin-bottom:10px}\n"
			<< ".controls input[type=search],.controls select{background:var(--panel2);color:var(--text);"
			<< "border:1px solid var(--border);border-radius:6px;padding:6px 10px;font-size:13px}\n"
			<< ".controls label{font-size:13px;color:var(--muted);display:flex;align-items:center;gap:5px;cursor:pointer}\n"
			<< ".gate-fail{border-color:#8b333c;background:#26161a}.gate-pass{border-color:#245d50;background:#132420}\n"
			<< "ul.compact{margin:6px 0 0 18px;padding:0;font-size:13px}\n"
			<< "</style>\n</head>\n<body>\n";

		h << "<h1>ManaClub Balance Report &mdash; " << escape_html(pack.display_name)
			<< " <span class=\"mut\">(" << escape_html(pack.id) << ")</span></h1>\n"
			<< "<div class=\"sub\">Tier: <strong>" << escape_html(manaclub::rules::to_string(opts.tier))
			<< "</strong> &middot; Seed: <strong>" << opts.seed
			<< "</strong> &middot; Threads: <strong>" << opts.threads
			<< "</strong> &middot; Games/pair: <strong>" << opts.games_per_pair
			<< "</strong>";
		if (has_baseline)
		{
			h << " &middot; Baseline: <strong>" << escape_html(baseline->path) << "</strong>";
		}
		h << "</div>\n";

		// KPI cards
		h << "<div class=\"kpis\">\n";
		h << "<div class=\"kpi\"><div class=\"lbl\">Total Games</div><div class=\"val\">"
			<< total_games << "</div></div>\n";
		h << "<div class=\"kpi\"><div class=\"lbl\">Avg Turns</div><div class=\"val\">"
			<< fmt_fixed(avg_turns, 2) << "</div>";
		if (has_baseline)
		{
			const char* cls = diff->avg_turns_delta >= 0.0 ? "pos" : "neg";
			h << "<div class=\"dlt " << cls << "\">"
				<< (diff->avg_turns_delta >= 0.0 ? "+" : "")
				<< fmt_fixed(diff->avg_turns_delta, 2) << " vs base</div>";
		}
		h << "</div>\n";
		h << "<div class=\"kpi\"><div class=\"lbl\">Timeouts</div><div class=\"val\">"
			<< total_timeouts << "</div>";
		if (has_baseline)
		{
			const char* cls = diff->timeouts_delta > 0 ? "neg" : (diff->timeouts_delta < 0 ? "pos" : "mut");
			h << "<div class=\"dlt " << cls << "\">"
				<< (diff->timeouts_delta >= 0 ? "+" : "")
				<< diff->timeouts_delta << " vs base</div>";
		}
		h << "</div>\n";
		h << "<div class=\"kpi\"><div class=\"lbl\">Deck Outliers</div><div class=\"val\">"
			<< deck_outlier_count << " / " << n << "</div></div>\n";
		h << "<div class=\"kpi\"><div class=\"lbl\">Flagged Cards</div><div class=\"val\">"
			<< card_flag_count << " / " << card_index.ids.size() << "</div></div>\n";
		if (gates.enabled)
		{
			h << "<div class=\"kpi " << (gates.passed ? "gate-pass" : "gate-fail")
				<< "\"><div class=\"lbl\">CI Gate</div><div class=\"val\">"
				<< (gates.passed ? "PASS" : "FAIL") << "</div></div>\n";
		}
		h << "</div>\n";

		if (gates.enabled && !gates.passed)
		{
			h << "<div class=\"panel gate-fail\" style=\"margin-bottom:16px\"><strong>CI Gate Violations</strong><ul class=\"compact\">\n";
			for (const std::string& v : gates.violations)
			{
				h << "<li>" << escape_html(v) << "</li>\n";
			}
			h << "</ul></div>\n";
		}

		// Deck Summary
		h << "<h2>Deck Summary &amp; Curves</h2>\n<div class=\"panel\"><table><thead><tr>"
			<< "<th>#</th><th>Deck ID</th><th>Name</th><th>Archetype</th>"
			<< "<th class=\"num\">W-L-D</th><th class=\"num\">Win%</th>";
		if (has_baseline)
		{
			h << "<th class=\"num\">&Delta; Win%</th>";
		}
		h << "<th class=\"num\">TO</th><th class=\"num\">Avg Trn</th>"
			<< "<th class=\"num\">Avg MV</th><th class=\"num\">L/NL</th>"
			<< "<th>Colors (Pips)</th><th>Curve (0&ndash;6+)</th><th>Status</th>"
			<< "</tr></thead><tbody>\n";

		for (std::size_t i = 0; i < n; ++i)
		{
			const DeckStats& ds = deck_stats[i];
			const DeckProfile& dp = deck_profiles[i];
			const std::string wld = std::to_string(ds.wins) + "-" +
				std::to_string(ds.losses) + "-" + std::to_string(ds.draws);
			std::int64_t max_bin = 1;
			for (const std::int64_t b : dp.mana_curve)
			{
				max_bin = std::max(max_bin, b);
			}

			h << "<tr><td>D" << i << "</td>"
				<< "<td><code>" << escape_html(pack.decks[i].id) << "</code></td>"
				<< "<td>" << escape_html(pack.decks[i].name) << "</td>"
				<< "<td class=\"mut\">" << escape_html(pack.decks[i].archetype_tag) << "</td>"
				<< "<td class=\"num\">" << wld << "</td>"
				<< "<td class=\"num\">" << fmt_pct(ds.games > 0 ? std::optional<double>(ds.win_rate()) : std::nullopt, 1) << "</td>";
			if (has_baseline)
			{
				const auto it = baseline->decks.find(pack.decks[i].id);
				if (it != baseline->decks.end() && ds.games > 0)
				{
					const double d = ds.win_rate() - it->second.win_rate;
					const char* cls = d >= 0.0005 ? "pos" : (d <= -0.0005 ? "neg" : "mut");
					h << "<td class=\"num " << cls << "\">" << fmt_signed_pp(d, 1) << "</td>";
				}
				else
				{
					h << "<td class=\"num mut\">&mdash;</td>";
				}
			}
			h << "<td class=\"num\">" << ds.timeouts << "</td>"
				<< "<td class=\"num\">" << fmt_fixed(ds.avg_turns(), 2) << "</td>"
				<< "<td class=\"num\">" << fmt_fixed(dp.avg_mana_value(), 2) << "</td>"
				<< "<td class=\"num\">" << dp.land_count << "/" << dp.nonland_count << "</td><td>";
			for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
			{
				if (dp.color_pips[c] > 0 || dp.land_sources[c] > 0)
				{
					h << "<span class=\"pip pip-" << k_color_keys[c] << "\" title=\""
						<< dp.color_cards[c] << " cards, " << dp.color_pips[c] << " pips, "
						<< dp.land_sources[c] << " land sources\">"
						<< k_color_keys[c] << ":" << dp.color_pips[c] << "</span>";
				}
			}
			if (dp.colorless_cards > 0)
			{
				h << "<span class=\"pip pip-C\" title=\"" << dp.colorless_cards
					<< " colorless nonland cards\">C:" << dp.colorless_cards << "</span>";
			}
			h << "</td><td><span class=\"curve\">";
			for (std::size_t b = 0; b < k_mana_curve_bins; ++b)
			{
				const int px = dp.mana_curve[b] > 0
					? std::max(3, static_cast<int>(std::lround(
						24.0 * static_cast<double>(dp.mana_curve[b]) / static_cast<double>(max_bin))))
					: 2;
				h << "<span class=\"bar\" style=\"height:" << px << "px;opacity:"
					<< (dp.mana_curve[b] > 0 ? "1" : "0.2") << "\" title=\"MV "
					<< (b == k_mana_curve_bins - 1 ? std::string("6+") : std::to_string(b))
					<< ": " << dp.mana_curve[b] << "\"></span>";
			}
			h << "</span></td><td>";
			if (is_outlier(ds))
			{
				const bool high = ds.win_rate() > k_deck_outlier_high;
				h << "<span class=\"badge " << (high ? "b-high" : "b-low") << "\">"
					<< (high ? "OUTLIER HIGH" : "OUTLIER LOW") << "</span>";
			}
			else
			{
				h << "<span class=\"badge b-ok\">OK</span>";
			}
			h << "</td></tr>\n";
		}
		h << "</tbody></table></div>\n";

		// Matchup Heatmap
		h << "<h2>Matchup Heatmap (Row Win% vs Column)</h2>\n<div class=\"panel\"><table class=\"heat\"><thead><tr><th></th>";
		for (std::size_t j = 0; j < n; ++j)
		{
			h << "<th class=\"ctr\" title=\"" << escape_html(pack.decks[j].id) << "\">D" << j << "</th>";
		}
		h << "</tr></thead><tbody>\n";
		for (std::size_t i = 0; i < n; ++i)
		{
			h << "<tr><th title=\"" << escape_html(pack.decks[i].id) << "\">D" << i << " "
				<< escape_html(pack.decks[i].name) << "</th>";
			for (std::size_t j = 0; j < n; ++j)
			{
				if (i == j)
				{
					h << "<td class=\"diag\">&mdash;</td>";
					continue;
				}
				const PairStats& ps = (i < j) ? matrix[i][j] : matrix[j][i];
				const std::int64_t wins = (i < j) ? ps.wins_i : ps.wins_j;
				const std::int64_t losses = (i < j) ? ps.wins_j : ps.wins_i;
				const double wr = ps.total_games > 0
					? static_cast<double>(wins) / static_cast<double>(ps.total_games)
					: 0.0;
				const double avg_t = ps.total_games > 0
					? static_cast<double>(ps.total_turns) / static_cast<double>(ps.total_games)
					: 0.0;
				h << "<td class=\"cell\" style=\"background:" << heatmap_bg(wr)
					<< "\" title=\"" << escape_html(pack.decks[i].id) << " vs "
					<< escape_html(pack.decks[j].id) << ": " << wins << "-" << losses << "-"
					<< ps.draws << " (TO " << ps.timeouts << ", avg " << fmt_fixed(avg_t, 1)
					<< " turns)\">" << fmt_fixed(wr * 100.0, 1) << "%";
				if (has_baseline)
				{
					const auto it = baseline->matrix_wr.find(
						std::make_pair(pack.decks[i].id, pack.decks[j].id));
					if (it != baseline->matrix_wr.end() && ps.total_games > 0)
					{
						h << "<span class=\"cell-d\">" << fmt_signed_pp(wr - it->second, 1) << "</span>";
					}
				}
				h << "</td>";
			}
			h << "</tr>\n";
		}
		h << "</tbody></table></div>\n";

		// Card Telemetry Table
		h << "<h2>Card-Level Telemetry</h2>\n"
			<< "<div class=\"panel\">\n"
			<< "<div class=\"controls\">"
			<< "<input id=\"cardSearch\" type=\"search\" placeholder=\"Filter by card ID or name...\">"
			<< "<select id=\"typeFilter\">"
			<< "<option value=\"\">All types</option>"
			<< "<option value=\"land\">land</option>"
			<< "<option value=\"creature\">creature</option>"
			<< "<option value=\"instant\">instant</option>"
			<< "<option value=\"sorcery\">sorcery</option>"
			<< "<option value=\"artifact\">artifact</option>"
			<< "<option value=\"enchantment\">enchantment</option>"
			<< "</select>"
			<< "<label><input id=\"flagOnly\" type=\"checkbox\"> Flagged only</label>"
			<< "<span id=\"cardCount\" class=\"mut\"></span>"
			<< "</div>\n"
			<< "<table id=\"cardTable\"><thead><tr>"
			<< "<th class=\"sortable\" data-col=\"0\" data-type=\"str\">Card ID</th>"
			<< "<th class=\"sortable\" data-col=\"1\" data-type=\"str\">Name</th>"
			<< "<th class=\"sortable\" data-col=\"2\" data-type=\"str\">Type</th>"
			<< "<th class=\"sortable\" data-col=\"3\" data-type=\"num\">MV</th>"
			<< "<th class=\"sortable\" data-col=\"4\" data-type=\"str\">Color</th>"
			<< "<th class=\"sortable num\" data-col=\"5\" data-type=\"num\">Deck</th>"
			<< "<th class=\"sortable num\" data-col=\"6\" data-type=\"num\">Open</th>"
			<< "<th class=\"sortable num\" data-col=\"7\" data-type=\"num\">Drawn</th>"
			<< "<th class=\"sortable num\" data-col=\"8\" data-type=\"num\">Played</th>"
			<< "<th class=\"sortable num\" data-col=\"9\" data-type=\"num\">Cycled</th>"
			<< "<th class=\"sortable num\" data-col=\"10\" data-type=\"num\">FB</th>"
			<< "<th class=\"sortable num\" data-col=\"11\" data-type=\"num\">Mull</th>"
			<< "<th class=\"sortable num\" data-col=\"12\" data-type=\"num\">WRWD</th>"
			<< "<th class=\"sortable num\" data-col=\"13\" data-type=\"num\">WRWP</th>"
			<< "<th class=\"sortable num\" data-col=\"14\" data-type=\"num\">IWD</th>"
			<< "<th class=\"sortable num\" data-col=\"15\" data-type=\"num\">Play%</th>"
			<< "<th class=\"sortable\" data-col=\"16\" data-type=\"str\">Flags</th>";
		if (has_baseline)
		{
			h << "<th class=\"sortable num\" data-col=\"17\" data-type=\"num\">&Delta; WRWD</th>"
				<< "<th class=\"sortable num\" data-col=\"18\" data-type=\"num\">&Delta; WRWP</th>"
				<< "<th class=\"sortable num\" data-col=\"19\" data-type=\"num\">&Delta; IWD</th>"
				<< "<th class=\"sortable num\" data-col=\"20\" data-type=\"num\">&Delta; Play%</th>";
		}
		h << "</tr></thead><tbody>\n";

		for (std::size_t idx = 0; idx < card_index.ids.size(); ++idx)
		{
			const std::string& cid = card_index.ids[idx];
			const manaclub::rules::CardDef* def = catalog.find(cid);
			const bool is_land = def != nullptr && def->type == manaclub::rules::CardType::land;
			const std::string name = def != nullptr ? def->name : cid;
			const std::string_view type_sv = def != nullptr
				? manaclub::rules::to_string(def->type)
				: std::string_view("unknown");
			const std::string cost_str = def != nullptr && !is_land
				? manaclub::rules::format_mana_cost(def->cost)
				: std::string("");
			const int mv = def != nullptr && !is_land ? std::max(0, def->cost.total()) : 0;
			const std::string color = def != nullptr ? card_color_code(*def) : std::string("C");
			const CardStats& cs = card_stats[idx];
			const std::optional<double> wrwd = cs.wrwd();
			const std::optional<double> wrwp = cs.wrwp();
			const std::optional<double> iwd = cs.iwd();
			const std::optional<double> pr = cs.play_rate();
			const bool flagged = cs.is_high_iwd() || cs.is_low_iwd() || cs.is_stranded(is_land);
			const std::string_view flag_sv = cs.outlier_flag(is_land);

			h << "<tr data-type=\"" << escape_html(type_sv) << "\" data-flagged=\""
				<< (flagged ? "1" : "0") << "\">"
				<< "<td data-sort=\"" << escape_html(cid) << "\"><code>" << escape_html(cid) << "</code></td>"
				<< "<td data-sort=\"" << escape_html(name) << "\">" << escape_html(name) << "</td>"
				<< "<td data-sort=\"" << escape_html(type_sv) << "\">" << escape_html(type_sv) << "</td>"
				<< "<td data-sort=\"" << (is_land ? "" : std::to_string(mv)) << "\" title=\""
				<< escape_html(cost_str) << "\">" << (is_land ? "&mdash;" : escape_html(cost_str)) << "</td>"
				<< "<td data-sort=\"" << escape_html(color) << "\"><span class=\"pip pip-"
				<< escape_html(color) << "\">" << escape_html(color) << "</span></td>"
				<< "<td class=\"num\" data-sort=\"" << cs.games_in_deck << "\">" << cs.games_in_deck << "</td>"
				<< "<td class=\"num\" data-sort=\"" << cs.in_opening_hand << "\">" << cs.in_opening_hand << "</td>"
				<< "<td class=\"num\" data-sort=\"" << cs.drawn_games << "\">" << cs.drawn_games << "</td>"
				<< "<td class=\"num\" data-sort=\"" << cs.played_games << "\">" << cs.played_games << "</td>"
				<< "<td class=\"num\" data-sort=\"" << cs.cycled_games << "\">" << cs.cycled_games << "</td>"
				<< "<td class=\"num\" data-sort=\"" << cs.flashback_games << "\">" << cs.flashback_games << "</td>"
				<< "<td class=\"num\" data-sort=\"" << cs.mulliganed_away << "\">" << cs.mulliganed_away << "</td>"
				<< "<td class=\"num\" data-sort=\"" << fmt_sort_num(wrwd) << "\">" << fmt_pct(wrwd, 1) << "</td>"
				<< "<td class=\"num\" data-sort=\"" << fmt_sort_num(wrwp) << "\">" << fmt_pct(wrwp, 1) << "</td>";

			std::string iwd_cls;
			if (iwd.has_value() && cs.drawn_games >= k_card_min_sample)
			{
				if (*iwd >= k_card_iwd_outlier_threshold)
				{
					iwd_cls = " pos";
				}
				else if (*iwd <= -k_card_iwd_outlier_threshold)
				{
					iwd_cls = " neg";
				}
			}
			h << "<td class=\"num" << iwd_cls << "\" data-sort=\"" << fmt_sort_num(iwd) << "\">"
				<< fmt_signed_pp(iwd, 1) << "</td>"
				<< "<td class=\"num\" data-sort=\"" << fmt_sort_num(pr) << "\">" << fmt_pct(pr, 1) << "</td>"
				<< "<td data-sort=\"" << escape_html(flag_sv) << "\">";
			if (cs.is_high_iwd())
			{
				h << "<span class=\"badge b-high\">HIGH IWD</span>";
			}
			if (cs.is_low_iwd())
			{
				h << "<span class=\"badge b-low\">LOW IWD</span>";
			}
			if (cs.is_stranded(is_land))
			{
				h << "<span class=\"badge b-strand\">STRANDED</span>";
			}
			if (!flagged && cs.is_low_sample())
			{
				h << "<span class=\"badge b-small\">LOW N</span>";
			}
			h << "</td>";

			if (has_baseline)
			{
				const auto it = baseline->cards.find(cid);
				auto emit_delta_td = [&](const std::optional<double>& d)
				{
					const char* cls = "mut";
					if (d.has_value())
					{
						if (*d >= 0.0005)
						{
							cls = "pos";
						}
						else if (*d <= -0.0005)
						{
							cls = "neg";
						}
					}
					h << "<td class=\"num " << cls << "\" data-sort=\"" << fmt_sort_num(d) << "\">"
						<< fmt_signed_pp(d, 1) << "</td>";
				};
				if (it != baseline->cards.end())
				{
					emit_delta_td(optional_delta(wrwd, it->second.wrwd));
					emit_delta_td(optional_delta(wrwp, it->second.wrwp));
					emit_delta_td(optional_delta(iwd, it->second.iwd));
					emit_delta_td(optional_delta(pr, it->second.play_rate));
				}
				else
				{
					emit_delta_td(std::nullopt);
					emit_delta_td(std::nullopt);
					emit_delta_td(std::nullopt);
					emit_delta_td(std::nullopt);
				}
			}
			h << "</tr>\n";
		}
		h << "</tbody></table>\n<div class=\"sub\" style=\"margin:10px 0 0\">"
			<< "Notes: WRWD = Win Rate When Drawn (kept opening hand or drawn from library). "
			<< "WRWP = Win Rate When Played (land, cast from hand, or flashback). "
			<< "IWD = WRWD &minus; baseline games-in-deck win rate. "
			<< "Play% = played from hand / drawn. "
			<< "Card outlier badges require at least " << k_card_min_sample
			<< " drawn games (IWD &ge; &plusmn;" << static_cast<int>(k_card_iwd_outlier_threshold * 100.0)
			<< "pp or nonland Play% &lt; " << static_cast<int>(k_card_stranded_play_rate_threshold * 100.0)
			<< "%).</div></div>\n";

		if (has_baseline)
		{
			h << "<h2>Baseline Diff Summary</h2>\n<div class=\"panel\">"
				<< "<div>Baseline: <code>" << escape_html(baseline->path) << "</code> &middot; "
				<< "Pack: <strong>" << escape_html(baseline->pack_id) << "</strong> &middot; "
				<< "Tier: <strong>" << escape_html(baseline->tier) << "</strong> &middot; "
				<< "Seed: <strong>" << baseline->seed << "</strong> &middot; "
				<< "Games: <strong>" << baseline->total_games << "</strong> &middot; "
				<< "Decks matched: <strong>" << diff->decks_matched << "</strong> &middot; "
				<< "Cards matched: <strong>" << diff->cards_matched << "</strong></div>";
			if (!diff->new_decks.empty())
			{
				h << "<div><strong>New decks:</strong> ";
				for (std::size_t i = 0; i < diff->new_decks.size(); ++i)
				{
					h << (i > 0 ? ", " : "") << "<code>" << escape_html(diff->new_decks[i]) << "</code>";
				}
				h << "</div>";
			}
			if (!diff->removed_decks.empty())
			{
				h << "<div><strong>Removed decks:</strong> ";
				for (std::size_t i = 0; i < diff->removed_decks.size(); ++i)
				{
					h << (i > 0 ? ", " : "") << "<code>" << escape_html(diff->removed_decks[i]) << "</code>";
				}
				h << "</div>";
			}
			if (!diff->new_cards.empty())
			{
				h << "<div><strong>New cards (" << diff->new_cards.size() << "):</strong> ";
				for (std::size_t i = 0; i < diff->new_cards.size(); ++i)
				{
					h << (i > 0 ? ", " : "") << "<code>" << escape_html(diff->new_cards[i]) << "</code>";
				}
				h << "</div>";
			}
			if (!diff->removed_cards.empty())
			{
				h << "<div><strong>Removed cards (" << diff->removed_cards.size() << "):</strong> ";
				for (std::size_t i = 0; i < diff->removed_cards.size(); ++i)
				{
					h << (i > 0 ? ", " : "") << "<code>" << escape_html(diff->removed_cards[i]) << "</code>";
				}
				h << "</div>";
			}
			h << "</div>\n";
		}

		// Pure client-side sorting/filtering script (zero external deps, zero interpolated pack strings)
		h << "<script>\n"
			<< "(function(){\n"
			<< "const table=document.getElementById('cardTable');\n"
			<< "if(!table)return;\n"
			<< "const tbody=table.querySelector('tbody');\n"
			<< "const headers=table.querySelectorAll('th.sortable');\n"
			<< "const search=document.getElementById('cardSearch');\n"
			<< "const typeSel=document.getElementById('typeFilter');\n"
			<< "const flagOnly=document.getElementById('flagOnly');\n"
			<< "const countEl=document.getElementById('cardCount');\n"
			<< "let sortCol=14,sortDir=-1;\n"
			<< "function applyFilter(){\n"
			<< "  const q=(search.value||'').trim().toLowerCase();\n"
			<< "  const t=typeSel.value;\n"
			<< "  const f=flagOnly.checked;\n"
			<< "  let shown=0,total=0;\n"
			<< "  for(const tr of tbody.rows){\n"
			<< "    total++;\n"
			<< "    const id=tr.cells[0].textContent.toLowerCase();\n"
			<< "    const nm=tr.cells[1].textContent.toLowerCase();\n"
			<< "    const okQ=!q||id.includes(q)||nm.includes(q);\n"
			<< "    const okT=!t||tr.dataset.type===t;\n"
			<< "    const okF=!f||tr.dataset.flagged==='1';\n"
			<< "    const vis=okQ&&okT&&okF;\n"
			<< "    tr.style.display=vis?'':'none';\n"
			<< "    if(vis)shown++;\n"
			<< "  }\n"
			<< "  countEl.textContent='Showing '+shown+' of '+total+' cards';\n"
			<< "}\n"
			<< "function sortBy(col,type,dir){\n"
			<< "  const rows=Array.from(tbody.rows);\n"
			<< "  rows.sort((a,b)=>{\n"
			<< "    const av=a.cells[col].dataset.sort||'';\n"
			<< "    const bv=b.cells[col].dataset.sort||'';\n"
			<< "    if(type==='num'){\n"
			<< "      const am=av==='',bm=bv==='';\n"
			<< "      if(am&&bm)return a.cells[0].textContent.localeCompare(b.cells[0].textContent);\n"
			<< "      if(am)return 1;if(bm)return -1;\n"
			<< "      const diff=parseFloat(av)-parseFloat(bv);\n"
			<< "      return diff!==0?diff*dir:a.cells[0].textContent.localeCompare(b.cells[0].textContent);\n"
			<< "    }\n"
			<< "    const cmp=av.localeCompare(bv);\n"
			<< "    return cmp!==0?cmp*dir:a.cells[0].textContent.localeCompare(b.cells[0].textContent);\n"
			<< "  });\n"
			<< "  for(const r of rows)tbody.appendChild(r);\n"
			<< "  for(const th of headers){\n"
			<< "    const base=th.dataset.label||(th.dataset.label=th.textContent);\n"
			<< "    const c=parseInt(th.dataset.col,10);\n"
			<< "    th.textContent=c===col?base+(dir>0?' \\u25B2':' \\u25BC'):base;\n"
			<< "  }\n"
			<< "}\n"
			<< "for(const th of headers){\n"
			<< "  th.addEventListener('click',()=>{\n"
			<< "    const col=parseInt(th.dataset.col,10);\n"
			<< "    const type=th.dataset.type||'str';\n"
			<< "    if(col===sortCol){sortDir=-sortDir;}else{sortCol=col;sortDir=type==='num'?-1:1;}\n"
			<< "    sortBy(sortCol,type,sortDir);\n"
			<< "  });\n"
			<< "}\n"
			<< "search.addEventListener('input',applyFilter);\n"
			<< "typeSel.addEventListener('change',applyFilter);\n"
			<< "flagOnly.addEventListener('change',applyFilter);\n"
			<< "sortBy(sortCol,'num',sortDir);\n"
			<< "applyFilter();\n"
			<< "})();\n</script>\n</body>\n</html>\n";
		return h.str();
	}

	void write_text_file_atomic(const std::string& path_str, std::string_view content)
	{
		if (path_str.empty())
		{
			throw std::runtime_error("Output file path must not be empty.");
		}
		const std::filesystem::path target(path_str);
		if (!target.has_filename())
		{
			throw std::runtime_error("Output path has no filename: '" + path_str + "'");
		}
		const std::filesystem::path parent = target.parent_path();
		if (!parent.empty())
		{
			std::error_code ec;
			std::filesystem::create_directories(parent, ec);
			if (ec)
			{
				throw std::runtime_error(
					"Failed to create parent directory for '" + path_str + "': " + ec.message());
			}
		}

		const std::filesystem::path tmp_path =
			parent / (target.filename().string() + ".tmp");
		{
			std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
			if (!out)
			{
				throw std::runtime_error("Failed to open temporary output file: '" + tmp_path.string() + "'");
			}
			out.write(content.data(), static_cast<std::streamsize>(content.size()));
			out.flush();
			if (!out)
			{
				out.close();
				std::error_code rm_ec;
				std::filesystem::remove(tmp_path, rm_ec);
				throw std::runtime_error("Failed writing output file: '" + path_str + "'");
			}
		}

		std::error_code ec;
		std::filesystem::rename(tmp_path, target, ec);
		if (ec)
		{
			std::error_code rm_ec;
			std::filesystem::remove(tmp_path, rm_ec);
			throw std::runtime_error(
				"Failed to finalize output file '" + path_str + "': " + ec.message());
		}
	}

	void write_text_report(
		const manaclub::world::PackData& pack,
		const manaclub::rules::CardCatalog& catalog,
		const CardIndex& card_index,
		const CliOptions& opts,
		const std::vector<std::vector<PairStats>>& matrix,
		const std::vector<DeckStats>& deck_stats,
		const std::vector<CardStats>& card_stats,
		std::int64_t total_games,
		std::uint64_t total_turns,
		std::int64_t total_timeouts,
		const BaselineReport* baseline,
		const BaselineDiff* diff,
		const GateEvaluation& gates)
	{
		const std::size_t n = pack.decks.size();
		const bool has_baseline = baseline != nullptr && diff != nullptr;

		std::cout << "ManaClub Balance Simulation\n";
		std::cout << "Pack: " << pack.id << " (" << pack.display_name << ")\n";
		std::cout << "Decks: " << n
			<< " | Games/pair: " << opts.games_per_pair
			<< " | Total games: " << total_games
			<< " | Tier: " << manaclub::rules::to_string(opts.tier)
			<< " | Seed: " << opts.seed
			<< " | Threads: " << opts.threads << "\n";
		if (total_games > 0)
		{
			std::cout << std::fixed << std::setprecision(2)
				<< "Average turns/game: "
				<< (static_cast<double>(total_turns) / static_cast<double>(total_games))
				<< " | Timeouts: " << total_timeouts;
			if (has_baseline)
			{
				std::cout << " (delta turns: " << (diff->avg_turns_delta >= 0.0 ? "+" : "")
					<< diff->avg_turns_delta << ", delta TO: "
					<< (diff->timeouts_delta >= 0 ? "+" : "") << diff->timeouts_delta << ")";
			}
			std::cout << "\n";
		}
		if (has_baseline)
		{
			std::cout << "Baseline: " << baseline->path
				<< " (matched decks: " << diff->decks_matched
				<< ", matched cards: " << diff->cards_matched << ")\n";
		}
		std::cout << "\n";

		// Per-deck summary
		std::cout << "Per-Deck Summary:\n";
		std::cout << std::left << std::setw(4) << "#"
			<< std::setw(26) << "Deck ID"
			<< std::right << std::setw(12) << "W-L-D"
			<< std::setw(9) << "Win%";
		if (has_baseline)
		{
			std::cout << std::setw(9) << "dWin%";
		}
		std::cout << std::setw(9) << "AvgTrn" << "  Status\n";
		std::cout << std::string(has_baseline ? 79 : 70, '-') << "\n";

		std::vector<std::size_t> outliers;
		for (std::size_t i = 0; i < n; ++i)
		{
			const DeckStats& ds = deck_stats[i];
			const std::string wld = std::to_string(ds.wins) + "-" +
				std::to_string(ds.losses) + "-" + std::to_string(ds.draws);
			std::string id_short = pack.decks[i].id;
			if (id_short.size() > 24)
			{
				id_short.resize(24);
			}
			std::cout << std::left << std::setw(4) << ("D" + std::to_string(i))
				<< std::setw(26) << id_short
				<< std::right << std::setw(12) << wld
				<< std::fixed << std::setprecision(1)
				<< std::setw(8) << (ds.win_rate() * 100.0) << "%";
			if (has_baseline)
			{
				const auto it = baseline->decks.find(pack.decks[i].id);
				if (it != baseline->decks.end() && ds.games > 0)
				{
					const double dpp = (ds.win_rate() - it->second.win_rate) * 100.0;
					std::ostringstream dss;
					dss << std::fixed << std::setprecision(1)
						<< (dpp >= 0.0 ? "+" : "") << dpp << "pp";
					std::cout << std::setw(9) << dss.str();
				}
				else
				{
					std::cout << std::setw(9) << "-";
				}
			}
			std::cout << std::setw(9) << ds.avg_turns();
			if (is_outlier(ds))
			{
				outliers.push_back(i);
				std::cout << "  OUTLIER (" << (ds.win_rate() < k_deck_outlier_low ? "LOW" : "HIGH") << ")";
			}
			std::cout << "\n";
		}

		// Win-rate matrix (row win % vs col)
		std::cout << "\nWin-Rate Matrix (row % vs col):\n";
		std::cout << std::setw(5) << "";
		for (std::size_t j = 0; j < n; ++j)
		{
			std::cout << std::right << std::setw(5) << ("D" + std::to_string(j));
		}
		std::cout << "\n";
		for (std::size_t i = 0; i < n; ++i)
		{
			std::cout << std::left << std::setw(5) << ("D" + std::to_string(i));
			for (std::size_t j = 0; j < n; ++j)
			{
				if (i == j)
				{
					std::cout << std::right << std::setw(5) << "  -";
					continue;
				}
				const PairStats& ps = (i < j) ? matrix[i][j] : matrix[j][i];
				const std::int64_t wins = (i < j) ? ps.wins_i : ps.wins_j;
				const std::int64_t pct = ps.total_games > 0
					? (wins * 100 + ps.total_games / 2) / ps.total_games
					: 0;
				std::cout << std::right << std::setw(4) << pct << "%";
			}
			std::cout << "\n";
		}

		// Card telemetry highlight table
		std::vector<std::size_t> drawn_cards;
		for (std::size_t idx = 0; idx < card_index.ids.size(); ++idx)
		{
			if (card_stats[idx].drawn_games > 0)
			{
				drawn_cards.push_back(idx);
			}
		}
		std::sort(
			drawn_cards.begin(),
			drawn_cards.end(),
			[&](std::size_t a, std::size_t b)
			{
				const double ia = card_stats[a].iwd().value_or(0.0);
				const double ib = card_stats[b].iwd().value_or(0.0);
				if (ia != ib)
				{
					return ia > ib;
				}
				return card_index.ids[a] < card_index.ids[b];
			});

		std::cout << "\nCard Telemetry (tracked: " << card_index.ids.size()
			<< ", drawn: " << drawn_cards.size() << "):\n";
		if (!drawn_cards.empty())
		{
			auto print_card_row = [&](std::size_t idx)
			{
				const CardStats& cs = card_stats[idx];
				const manaclub::rules::CardDef* def = catalog.find(card_index.ids[idx]);
				const bool is_land = def != nullptr && def->type == manaclub::rules::CardType::land;
				std::string id_short = card_index.ids[idx];
				if (id_short.size() > 24)
				{
					id_short.resize(24);
				}
				std::cout << "  " << std::left << std::setw(25) << id_short
					<< std::right << std::setw(5) << cs.drawn_games
					<< std::setw(8) << (cs.wrwd().has_value() ? fmt_fixed(*cs.wrwd() * 100.0, 1) + "%" : "-")
					<< std::setw(8) << (cs.wrwp().has_value() ? fmt_fixed(*cs.wrwp() * 100.0, 1) + "%" : "-")
					<< std::setw(9) << (cs.iwd().has_value()
						? std::string(*cs.iwd() >= 0.0 ? "+" : "") + fmt_fixed(*cs.iwd() * 100.0, 1) + "pp"
						: "-")
					<< std::setw(8) << (cs.play_rate().has_value() ? fmt_fixed(*cs.play_rate() * 100.0, 1) + "%" : "-")
					<< "  " << cs.outlier_flag(is_land) << "\n";
			};

			std::cout << "  " << std::left << std::setw(25) << "Card ID"
				<< std::right << std::setw(5) << "Drn"
				<< std::setw(8) << "WRWD"
				<< std::setw(8) << "WRWP"
				<< std::setw(9) << "IWD"
				<< std::setw(8) << "Play%"
				<< "  Flag\n";
			const std::size_t head = std::min<std::size_t>(5, drawn_cards.size());
			for (std::size_t i = 0; i < head; ++i)
			{
				print_card_row(drawn_cards[i]);
			}
			if (drawn_cards.size() > head)
			{
				const std::size_t tail_start = std::max(head, drawn_cards.size() - 5);
				if (tail_start > head)
				{
					std::cout << "  ...\n";
				}
				for (std::size_t i = tail_start; i < drawn_cards.size(); ++i)
				{
					print_card_row(drawn_cards[i]);
				}
			}
		}

		std::cout << "\nOutliers (<25% or >75% win rate): ";
		if (outliers.empty())
		{
			std::cout << "none\n";
		}
		else
		{
			std::cout << outliers.size() << "\n";
			for (const std::size_t idx : outliers)
			{
				const double pct = deck_stats[idx].win_rate() * 100.0;
				std::cout << "  - " << pack.decks[idx].id << " ("
					<< std::fixed << std::setprecision(1) << pct << "%)\n";
			}
		}

		if (gates.enabled)
		{
			std::cout << "CI Gates: " << (gates.passed ? "PASS" : "FAIL") << "\n";
			for (const std::string& msg : gates.violations)
			{
				std::cout << "  - " << msg << "\n";
			}
		}
	}
}

int main(int argc, char** argv)
{
	try
	{
		const CliOptions opts = parse_args(argc, argv);
		const manaclub::world::PackData pack = manaclub::game::load_pack_from_directory(opts.pack_dir);
		const manaclub::rules::CardCatalog catalog(pack.cards);
		const CardIndex card_index = build_card_index(pack);
		const std::size_t n = pack.decks.size();

		std::optional<BaselineReport> baseline_opt;
		if (!opts.baseline_path.empty())
		{
			baseline_opt = read_baseline_report(opts.baseline_path);
			if (baseline_opt->pack_id != pack.id)
			{
				std::cerr << "Warning: baseline pack_id '" << baseline_opt->pack_id
					<< "' differs from current pack_id '" << pack.id << "'.\n";
			}
			const std::string_view cur_tier = manaclub::rules::to_string(opts.tier);
			if (baseline_opt->tier != cur_tier)
			{
				std::cerr << "Warning: baseline tier '" << baseline_opt->tier
					<< "' differs from current tier '" << cur_tier << "'.\n";
			}
		}

		std::vector<std::vector<std::string>> expanded_decks;
		std::vector<DeckProfile> deck_profiles;
		expanded_decks.reserve(n);
		deck_profiles.reserve(n);
		for (const manaclub::world::DeckDef& deck : pack.decks)
		{
			expanded_decks.push_back(manaclub::world::expand_deck(deck));
			deck_profiles.push_back(build_deck_profile(deck, catalog, card_index));
		}

		std::vector<GameJob> jobs;
		if (n >= 2)
		{
			const std::size_t pairs = (n * (n - 1)) / 2;
			jobs.reserve(pairs * static_cast<std::size_t>(opts.games_per_pair));
		}
		std::uint64_t game_counter = 0;
		for (std::size_t i = 0; i < n; ++i)
		{
			for (std::size_t j = i + 1; j < n; ++j)
			{
				for (int g = 0; g < opts.games_per_pair; ++g)
				{
					const bool swap_seats = (g % 2) == 1;
					const std::size_t p0 = swap_seats ? j : i;
					const std::size_t p1 = swap_seats ? i : j;
					const std::size_t job_id = static_cast<std::size_t>(game_counter);
					const std::uint64_t game_seed = mix_seed(opts.seed, game_counter++);
					jobs.push_back(GameJob{ job_id, i, j, p0, p1, game_seed });
				}
			}
		}

		std::vector<std::vector<PairStats>> matrix(n, std::vector<PairStats>(n));
		std::vector<DeckStats> deck_stats(n);
		std::vector<CardStats> card_stats(card_index.ids.size());
		std::int64_t total_games = 0;
		std::uint64_t total_turns = 0;
		std::int64_t total_timeouts = 0;

		if (opts.threads <= 1 || jobs.size() <= 1)
		{
			for (const GameJob& job : jobs)
			{
				const GameOutcome outcome = run_game(
					pack,
					catalog,
					card_index,
					expanded_decks[job.p0],
					expanded_decks[job.p1],
					deck_profiles[job.p0].unique_card_indices,
					deck_profiles[job.p1].unique_card_indices,
					job.seed,
					opts.tier);
				merge_job_outcome(
					job,
					outcome,
					matrix,
					deck_stats,
					card_stats,
					total_games,
					total_turns,
					total_timeouts);
			}
		}
		else
		{
			const std::size_t total_jobs = jobs.size();
			for (std::size_t window_start = 0; window_start < total_jobs; window_start += k_job_window_size)
			{
				const std::size_t window_count = std::min(k_job_window_size, total_jobs - window_start);
				const std::size_t worker_count = std::min(
					static_cast<std::size_t>(opts.threads),
					window_count);

				std::atomic<std::size_t> next_local{ 0 };
				std::vector<std::vector<WorkerJobResult>> worker_results(worker_count);
				std::vector<std::exception_ptr> worker_errors(worker_count);
				std::vector<std::thread> workers;
				workers.reserve(worker_count);

				for (std::size_t w = 0; w < worker_count; ++w)
				{
					workers.emplace_back([&, w]()
					{
						try
						{
							auto& local_out = worker_results[w];
							const std::size_t reserve_hint = (window_count + worker_count - 1) / worker_count;
							local_out.reserve(reserve_hint);
							while (true)
							{
								const std::size_t local_idx =
									next_local.fetch_add(1, std::memory_order_relaxed);
								if (local_idx >= window_count)
								{
									break;
								}
								const GameJob& job = jobs[window_start + local_idx];
								GameOutcome outcome = run_game(
									pack,
									catalog,
									card_index,
									expanded_decks[job.p0],
									expanded_decks[job.p1],
									deck_profiles[job.p0].unique_card_indices,
									deck_profiles[job.p1].unique_card_indices,
									job.seed,
									opts.tier);
								local_out.push_back(WorkerJobResult{ local_idx, std::move(outcome) });
							}
						}
						catch (...)
						{
							worker_errors[w] = std::current_exception();
						}
					});
				}

				for (std::thread& t : workers)
				{
					t.join();
				}
				for (const std::exception_ptr& err : worker_errors)
				{
					if (err != nullptr)
					{
						std::rethrow_exception(err);
					}
				}

				std::vector<const GameOutcome*> ordered(window_count, nullptr);
				for (const auto& local_out : worker_results)
				{
					for (const WorkerJobResult& res : local_out)
					{
						ordered[res.local_idx] = &res.outcome;
					}
				}

				for (std::size_t local_idx = 0; local_idx < window_count; ++local_idx)
				{
					if (ordered[local_idx] == nullptr)
					{
						throw std::runtime_error(
							"Internal error: missing result for job " +
							std::to_string(window_start + local_idx));
					}
					merge_job_outcome(
						jobs[window_start + local_idx],
						*ordered[local_idx],
						matrix,
						deck_stats,
						card_stats,
						total_games,
						total_turns,
						total_timeouts);
				}
			}
		}

		const double avg_turns = total_games > 0
			? static_cast<double>(total_turns) / static_cast<double>(total_games)
			: 0.0;

		std::optional<BaselineDiff> diff_opt;
		if (baseline_opt.has_value())
		{
			diff_opt = compute_baseline_diff(
				pack,
				card_index,
				matrix,
				total_timeouts,
				avg_turns,
				*baseline_opt);
		}

		const GateEvaluation gates = evaluate_gates(opts, pack, deck_stats, total_timeouts);
		const BaselineReport* baseline_ptr = baseline_opt.has_value() ? &(*baseline_opt) : nullptr;
		const BaselineDiff* diff_ptr = diff_opt.has_value() ? &(*diff_opt) : nullptr;

		std::string json_text;
		if (opts.json_output || !opts.out_path.empty())
		{
			json_text = build_json_report(
				pack,
				catalog,
				card_index,
				opts,
				deck_profiles,
				matrix,
				deck_stats,
				card_stats,
				total_games,
				total_turns,
				total_timeouts,
				baseline_ptr,
				diff_ptr,
				gates);
		}

		if (!opts.out_path.empty())
		{
			labrador::write_json_file(opts.out_path.c_str(), json_text);
		}

		if (!opts.html_path.empty())
		{
			const std::string html_text = build_html_report(
				pack,
				catalog,
				card_index,
				opts,
				deck_profiles,
				matrix,
				deck_stats,
				card_stats,
				total_games,
				total_turns,
				total_timeouts,
				baseline_ptr,
				diff_ptr,
				gates);
			write_text_file_atomic(opts.html_path, html_text);
		}

		if (opts.json_output)
		{
			std::cout << json_text;
		}
		else
		{
			write_text_report(
				pack,
				catalog,
				card_index,
				opts,
				matrix,
				deck_stats,
				card_stats,
				total_games,
				total_turns,
				total_timeouts,
				baseline_ptr,
				diff_ptr,
				gates);
		}

		if (gates.enabled && !gates.passed)
		{
			for (const std::string& msg : gates.violations)
			{
				std::cerr << "CI gate failed: " << msg << "\n";
			}
			return 2;
		}
		return 0;
	}
	catch (const std::exception& err)
	{
		std::cerr << "ManaClubBalanceTool error: " << err.what() << "\n";
		return 1;
	}
}
