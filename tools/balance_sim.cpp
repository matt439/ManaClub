#include "engine/assets/json.h"
#include "game/pack_loader.h"
#include "rules/ai.h"
#include "rules/card.h"
#include "rules/catalog.h"
#include "rules/mana.h"
#include "rules/match.h"
#include "world/limited.h"
#include "world/modifiers.h"
#include "world/pack.h"
#include "world/puzzle.h"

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
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
	constexpr int k_max_steps_per_game = 4000;
	constexpr int k_max_games_per_pair = 1000000;
	constexpr int k_max_threads = 1024;
	constexpr int k_max_pods = 10000;
	constexpr std::size_t k_default_puzzle_max_nodes = 10000;
	constexpr std::size_t k_max_puzzle_max_nodes = 10000000;
	constexpr int k_max_puzzle_opp_steps = 128;
	constexpr std::size_t k_job_window_size = 8192;
	constexpr double k_deck_outlier_low = 0.25;
	constexpr double k_deck_outlier_high = 0.75;
	constexpr double k_limited_color_dev_threshold = 0.06;
	constexpr double k_limited_rarity_dev_threshold = 0.05;
	constexpr std::int64_t k_limited_color_min_sample = 100;
	constexpr std::int64_t k_limited_archetype_min_sample = 10;
	constexpr std::int64_t k_card_min_sample = 10;
	constexpr double k_card_iwd_outlier_threshold = 0.12;
	constexpr double k_card_stranded_play_rate_threshold = 0.20;
	constexpr std::size_t k_mana_curve_bins = 7; // 0, 1, 2, 3, 4, 5, 6+

	enum class ToolMode : std::uint8_t
	{
		constructed,
		limited,
		puzzles,
	};

	enum class LimitedModeFormat : std::uint8_t
	{
		draft,
		sealed,
		both,
	};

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
		ToolMode mode = ToolMode::constructed;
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
		LimitedModeFormat limited_format = LimitedModeFormat::both;
		int pods = 4;
		bool modifiers_requested = false;
		std::vector<manaclub::rules::DuelModifier> modifiers;
		std::size_t puzzle_max_nodes = k_default_puzzle_max_nodes;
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
			<< " --pack <dir> [--mode constructed|limited|puzzles]"
			<< " [--games N] [--seed S] [--tier rookie|veteran|master]"
			<< " [--threads N] [--json] [--out <path>] [--html <path>]"
			<< " [--baseline <prev.json>] [--max-timeouts N] [--fail-on-outlier]"
			<< " [--min-win-rate <pct>] [--max-win-rate <pct>]"
			<< " [--modifiers <comma-list|all>]"
			<< " [--limited-format draft|sealed|both] [--pods N]"
			<< " [--puzzle-max-nodes N]\n";
	}

	ToolMode parse_tool_mode(std::string_view text)
	{
		if (text == "constructed") return ToolMode::constructed;
		if (text == "limited") return ToolMode::limited;
		if (text == "puzzles") return ToolMode::puzzles;
		throw std::runtime_error(
			"Invalid value for --mode: '" + std::string(text) +
			"' (expected constructed, limited, or puzzles).");
	}

	LimitedModeFormat parse_limited_mode_format(std::string_view text)
	{
		if (text == "draft") return LimitedModeFormat::draft;
		if (text == "sealed") return LimitedModeFormat::sealed;
		if (text == "both") return LimitedModeFormat::both;
		throw std::runtime_error(
			"Invalid value for --limited-format: '" + std::string(text) +
			"' (expected draft, sealed, or both).");
	}

	std::string_view to_string(LimitedModeFormat fmt) noexcept
	{
		switch (fmt)
		{
		case LimitedModeFormat::draft: return "draft";
		case LimitedModeFormat::sealed: return "sealed";
		case LimitedModeFormat::both: return "both";
		}
		return "both";
	}

	std::vector<manaclub::rules::DuelModifier> parse_modifiers_list(std::string_view text)
	{
		if (text.empty())
		{
			throw std::runtime_error("Option --modifiers requires a comma-separated list or 'all'.");
		}
		const auto& all = manaclub::world::all_modifiers();
		std::vector<manaclub::rules::DuelModifier> out;
		if (text == "all")
		{
			for (const manaclub::world::ModifierInfo& info : all)
			{
				if (info.modifier != manaclub::rules::DuelModifier::none)
				{
					out.push_back(info.modifier);
				}
			}
			return out;
		}

		std::set<manaclub::rules::DuelModifier> seen;
		std::size_t pos = 0;
		while (pos <= text.size())
		{
			const std::size_t comma = text.find(',', pos);
			const std::string_view raw = (comma == std::string_view::npos)
				? text.substr(pos)
				: text.substr(pos, comma - pos);
			std::size_t start = 0;
			std::size_t end = raw.size();
			while (start < end && std::isspace(static_cast<unsigned char>(raw[start]))) ++start;
			while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1]))) --end;
			const std::string_view token = raw.substr(start, end - start);
			if (token.empty())
			{
				throw std::runtime_error(
					"Empty modifier entry in --modifiers: '" + std::string(text) + "'.");
			}
			bool matched = false;
			for (const manaclub::world::ModifierInfo& info : all)
			{
				if (info.id == token)
				{
					if (seen.insert(info.modifier).second)
					{
						out.push_back(info.modifier);
					}
					matched = true;
					break;
				}
			}
			if (!matched)
			{
				throw std::runtime_error(
					"Unknown modifier '" + std::string(token) + "' in --modifiers.");
			}
			if (comma == std::string_view::npos)
			{
				break;
			}
			pos = comma + 1;
		}
		return out;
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
#if defined(_WIN32) && defined(_DEBUG)
		// Cap auto-detected workers in Windows Debug builds to avoid MSVC Debug CRT heap-lock thrashing.
		return static_cast<int>(std::min<unsigned int>(hw, 4u));
#else
		return static_cast<int>(std::min<unsigned int>(hw, static_cast<unsigned int>(k_max_threads)));
#endif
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
			else if (arg == "--mode")
			{
				opts.mode = parse_tool_mode(require_next("--mode"));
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
			else if (arg == "--limited-format")
			{
				opts.limited_format = parse_limited_mode_format(require_next("--limited-format"));
			}
			else if (arg == "--pods")
			{
				opts.pods = parse_positive_int(require_next("--pods"), "--pods", k_max_pods);
			}
			else if (arg == "--modifiers")
			{
				opts.modifiers_requested = true;
				opts.modifiers = parse_modifiers_list(require_next("--modifiers"));
			}
			else if (arg == "--puzzle-max-nodes")
			{
				const std::uint64_t val = parse_u64(
					require_next("--puzzle-max-nodes"), "--puzzle-max-nodes");
				if (val == 0 || val > static_cast<std::uint64_t>(k_max_puzzle_max_nodes))
				{
					throw std::runtime_error(
						"Value for --puzzle-max-nodes must be in [1, " +
						std::to_string(k_max_puzzle_max_nodes) + "].");
				}
				opts.puzzle_max_nodes = static_cast<std::size_t>(val);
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
		if (opts.modifiers_requested && opts.mode != ToolMode::constructed)
		{
			throw std::runtime_error("--modifiers is only supported in --mode constructed.");
		}
		if (!opts.baseline_path.empty() && opts.mode != ToolMode::constructed)
		{
			throw std::runtime_error("--baseline is only supported in --mode constructed.");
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
		if (const std::optional<int> choice_player = match.pending_choice_player();
			choice_player.has_value())
		{
			return *choice_player;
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
		if (manaclub::rules::needs_blocker_order(match))
		{
			return match.active_player;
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
		manaclub::rules::AiDifficulty tier,
		manaclub::rules::DuelModifier modifier = manaclub::rules::DuelModifier::none)
	{
		manaclub::rules::MatchState match = manaclub::rules::create_match_with_mulligan(
			deck_0,
			deck_1,
			seed,
			0,
			pack.max_creature_slots,
			pack.max_support_slots,
			modifier);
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
		constexpr std::array<std::string_view, 15> k_root_keys{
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
			"modifiers",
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
		// Reusable shared CSS & head for constructed, limited, and puzzle HTML reports.
		void emit_shared_html_head(std::ostringstream& h, std::string_view title)
		{
			h << "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n"
				<< "<meta charset=\"utf-8\">\n"
				<< "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
				<< "<title>" << escape_html(title) << "</title>\n"
				<< "<style>\n"
				<< ":root{--bg:#0f141b;--panel:#171e28;--panel2:#1d2633;--border:#2b3648;"
				<< "--text:#e6edf5;--muted:#98a7bd;--teal:#36c2a0;--red:#f07178;--amber:#f2b84b;"
				<< "--blue:#68a7f5;--pill:#232e3e;}\n"
				<< "*{box-sizing:border-box}\n"
				<< "body{margin:0;padding:24px;background:var(--bg);color:var(--text);"
				<< "font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;line-height:1.4}\n"
				<< "h1{margin:0 0 6px;font-size:22px}h2{margin:28px 0 10px;font-size:17px}h3{margin:18px 0 8px;font-size:14px}\n"
				<< ".sub{color:var(--muted);font-size:13px;margin-bottom:18px}\n"
				<< ".kpis{display:grid;grid-template-columns:repeat(auto-fit,minmax(145px,1fr));gap:10px;margin-bottom:20px}\n"
				<< ".kpi{background:var(--panel);border:1px solid var(--border);border-radius:8px;padding:12px 14px}\n"
				<< ".kpi .lbl{font-size:11px;text-transform:uppercase;letter-spacing:.05em;color:var(--muted)}\n"
				<< ".kpi .val{font-size:20px;font-weight:700;font-variant-numeric:tabular-nums;margin-top:4px}\n"
				<< ".kpi .dlt{font-size:12px;margin-top:2px;font-variant-numeric:tabular-nums}\n"
				<< ".panel{background:var(--panel);border:1px solid var(--border);border-radius:8px;padding:14px;overflow-x:auto;margin-bottom:14px}\n"
				<< "table{border-collapse:collapse;width:100%;font-size:13px;font-variant-numeric:tabular-nums}\n"
				<< "th,td{padding:7px 9px;border-bottom:1px solid var(--border);text-align:left;white-space:nowrap}\n"
				<< "th{background:var(--panel2);color:var(--muted);font-size:11px;text-transform:uppercase;"
				<< "letter-spacing:.04em;position:sticky;top:0;z-index:1}\n"
				<< "th.sortable{cursor:pointer;user-select:none}\n"
				<< "th.sortable:hover{color:var(--text)}\n"
				<< "td.num,th.num{text-align:right}\n"
				<< "td.ctr,th.ctr{text-align:center}\n"
				<< "td.wrap{white-space:normal;max-width:460px;word-break:break-word}\n"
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
				<< "code{font-size:12px}\n"
				<< "</style>\n</head>\n<body>\n";
		}

		// --- Shared Parallel Job Batch Runner ---
		template <typename OutcomeFn>
		std::vector<GameOutcome> run_jobs_parallel(
			std::size_t total_jobs,
			int threads,
			OutcomeFn&& run_one)
		{
			std::vector<GameOutcome> results(total_jobs);
			if (total_jobs == 0)
			{
				return results;
			}
			if (threads <= 1 || total_jobs <= 1)
			{
				for (std::size_t idx = 0; idx < total_jobs; ++idx)
				{
					results[idx] = run_one(idx);
				}
				return results;
			}

			for (std::size_t window_start = 0; window_start < total_jobs; window_start += k_job_window_size)
			{
				const std::size_t window_count = std::min(k_job_window_size, total_jobs - window_start);
				const std::size_t worker_count = std::min(
					static_cast<std::size_t>(threads),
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
								GameOutcome outcome = run_one(window_start + local_idx);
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

				for (auto& local_out : worker_results)
				{
					for (WorkerJobResult& res : local_out)
					{
						results[window_start + res.local_idx] = std::move(res.outcome);
					}
				}
			}
			return results;
		}

		// =========================================================================
		// Modifier Matrix Mode (--modifiers <comma-list|all> in constructed mode)
		// =========================================================================
		struct ModifierExcludedDeck
		{
			std::string id;
			std::string reason;
		};

		struct ModifierDeckResult
		{
			std::string id;
			std::string name;
			DeckStats stats;
			double baseline_win_rate = 0.0;
			bool has_baseline = false;
			bool outlier = false;
			bool jumped_from_balanced = false;
			std::string flag = "ok";
		};

		struct ModifierAlert
		{
			std::string deck_id;
			double win_rate = 0.0;
			double baseline_win_rate = 0.0;
			bool jumped_from_balanced = false;
			std::string flag;
			std::string message;
		};

		struct ModifierMatrixEntry
		{
			manaclub::rules::DuelModifier modifier = manaclub::rules::DuelModifier::none;
			std::string id;
			std::string label;
			std::vector<std::string> eligible_deck_ids;
			std::vector<ModifierExcludedDeck> excluded_decks;
			std::int64_t total_games = 0;
			std::uint64_t total_turns = 0;
			std::int64_t total_timeouts = 0;
			std::vector<ModifierDeckResult> decks;
			std::vector<ModifierAlert> alerts;

			double avg_turns() const noexcept
			{
				if (this->total_games <= 0)
				{
					return 0.0;
				}
				return static_cast<double>(this->total_turns) /
					static_cast<double>(this->total_games);
			}
		};

		std::vector<ModifierMatrixEntry> run_modifier_matrix(
			const manaclub::world::PackData& pack,
			const manaclub::rules::CardCatalog& catalog,
			const CardIndex& card_index,
			const CliOptions& opts,
			const std::vector<std::vector<std::string>>& expanded_decks,
			const std::vector<DeckProfile>& deck_profiles,
			const std::vector<DeckStats>& base_deck_stats,
			std::int64_t base_total_games,
			std::uint64_t base_total_turns,
			std::int64_t base_total_timeouts)
		{
			std::vector<ModifierMatrixEntry> entries;
			entries.reserve(opts.modifiers.size());

			for (const manaclub::rules::DuelModifier mod : opts.modifiers)
			{
				const manaclub::world::ModifierInfo& info = manaclub::world::modifier_info(mod);
				ModifierMatrixEntry entry;
				entry.modifier = mod;
				entry.id = info.id;
				entry.label = info.label;

				if (mod == manaclub::rules::DuelModifier::none)
				{
					entry.total_games = base_total_games;
					entry.total_turns = base_total_turns;
					entry.total_timeouts = base_total_timeouts;
					for (std::size_t i = 0; i < pack.decks.size(); ++i)
					{
						entry.eligible_deck_ids.push_back(pack.decks[i].id);
						ModifierDeckResult dr;
						dr.id = pack.decks[i].id;
						dr.name = pack.decks[i].name;
						dr.stats = base_deck_stats[i];
						dr.baseline_win_rate = base_deck_stats[i].win_rate();
						dr.has_baseline = base_deck_stats[i].games > 0;
						dr.outlier = is_outlier(dr.stats);
						dr.flag = dr.outlier
							? (dr.stats.win_rate() > k_deck_outlier_high ? "outlier_high" : "outlier_low")
							: "ok";
						entry.decks.push_back(std::move(dr));
					}
					entries.push_back(std::move(entry));
					continue;
				}

				std::vector<std::size_t> eligible;
				for (std::size_t i = 0; i < pack.decks.size(); ++i)
				{
					const manaclub::world::ModifierLegalityResult leg =
						manaclub::world::validate_deck_for_modifier(pack.decks[i].entries, pack, mod);
					if (leg.legal)
					{
						eligible.push_back(i);
						entry.eligible_deck_ids.push_back(pack.decks[i].id);
					}
					else
					{
						entry.excluded_decks.push_back(ModifierExcludedDeck{
							pack.decks[i].id,
							leg.error
						});
					}
				}

				const std::size_t m = eligible.size();
				if (m < 2)
				{
					entries.push_back(std::move(entry));
					continue;
				}

				std::vector<GameJob> mod_jobs;
				mod_jobs.reserve((m * (m - 1) / 2) * static_cast<std::size_t>(opts.games_per_pair));
				const std::uint64_t mod_seed =
					mix_seed(opts.seed, 0x4D4F4400ULL + static_cast<std::uint64_t>(mod));
				std::uint64_t game_counter = 0;
				for (std::size_t a = 0; a < m; ++a)
				{
					for (std::size_t b = a + 1; b < m; ++b)
					{
						for (int g = 0; g < opts.games_per_pair; ++g)
						{
							const bool swap_seats =
								(((a ^ b) ^ static_cast<std::size_t>(g)) & std::size_t{ 1 }) != 0;
							const std::size_t p0 = swap_seats ? b : a;
							const std::size_t p1 = swap_seats ? a : b;
							const std::size_t job_id = static_cast<std::size_t>(game_counter);
							mod_jobs.push_back(GameJob{
								job_id, a, b, p0, p1, mix_seed(mod_seed, game_counter++)
							});
						}
					}
				}

				const std::vector<GameOutcome> outcomes = run_jobs_parallel(
					mod_jobs.size(),
					opts.threads,
					[&](std::size_t job_idx)
					{
						const GameJob& job = mod_jobs[job_idx];
						const std::size_t orig0 = eligible[job.p0];
						const std::size_t orig1 = eligible[job.p1];
						return run_game(
							pack,
							catalog,
							card_index,
							expanded_decks[orig0],
							expanded_decks[orig1],
							deck_profiles[orig0].unique_card_indices,
							deck_profiles[orig1].unique_card_indices,
							job.seed,
							opts.tier,
							mod);
					});

				std::vector<std::vector<PairStats>> mod_matrix(m, std::vector<PairStats>(m));
				std::vector<DeckStats> mod_deck_stats(m);
				std::vector<CardStats> mod_card_stats(card_index.ids.size());
				for (std::size_t job_idx = 0; job_idx < mod_jobs.size(); ++job_idx)
				{
					merge_job_outcome(
						mod_jobs[job_idx],
						outcomes[job_idx],
						mod_matrix,
						mod_deck_stats,
						mod_card_stats,
						entry.total_games,
						entry.total_turns,
						entry.total_timeouts);
				}

				for (std::size_t a = 0; a < m; ++a)
				{
					const std::size_t orig_idx = eligible[a];
					ModifierDeckResult dr;
					dr.id = pack.decks[orig_idx].id;
					dr.name = pack.decks[orig_idx].name;
					dr.stats = mod_deck_stats[a];
					dr.has_baseline = base_deck_stats[orig_idx].games > 0;
					dr.baseline_win_rate = base_deck_stats[orig_idx].win_rate();
					dr.outlier = is_outlier(dr.stats);
					const bool base_balanced =
						dr.has_baseline &&
						dr.baseline_win_rate >= k_deck_outlier_low &&
						dr.baseline_win_rate <= k_deck_outlier_high;
					dr.jumped_from_balanced = base_balanced && dr.outlier;

					if (dr.outlier)
					{
						const bool high = dr.stats.win_rate() > k_deck_outlier_high;
						if (dr.jumped_from_balanced)
						{
							dr.flag = high ? "jumped_high" : "dropped_low";
						}
						else
						{
							dr.flag = high ? "outlier_high" : "outlier_low";
						}
						std::ostringstream oss;
						oss << "[" << entry.id << "] " << dr.id << " "
							<< (dr.jumped_from_balanced
								? (high ? "jumped from balanced to " : "dropped from balanced to ")
								: "is outlier at ")
							<< std::fixed << std::setprecision(1) << (dr.stats.win_rate() * 100.0) << "%";
						if (dr.has_baseline)
						{
							oss << " (standard " << (dr.baseline_win_rate * 100.0) << "%)";
						}
						entry.alerts.push_back(ModifierAlert{
							dr.id,
							dr.stats.win_rate(),
							dr.baseline_win_rate,
							dr.jumped_from_balanced,
							dr.flag,
							oss.str()
						});
					}
					entry.decks.push_back(std::move(dr));
				}

				entries.push_back(std::move(entry));
			}
			return entries;
		}

		// =========================================================================
		// Limited Mode (--mode limited [--limited-format draft|sealed|both] [--pods N])
		// =========================================================================
		struct LimitedCardStats
		{
			std::int64_t draft_seen = 0;
			std::int64_t draft_picked = 0;
			std::int64_t draft_pick_order_sum = 0;
			std::int64_t pool_copies = 0;
			std::int64_t maindeck_copies = 0;
			CardStats game_stats;

			std::optional<double> draft_pick_rate() const noexcept
			{
				if (this->draft_seen <= 0) return std::nullopt;
				return static_cast<double>(this->draft_picked) /
					static_cast<double>(this->draft_seen);
			}

			std::optional<double> avg_pick_order() const noexcept
			{
				if (this->draft_picked <= 0) return std::nullopt;
				return static_cast<double>(this->draft_pick_order_sum) /
					static_cast<double>(this->draft_picked);
			}

			std::optional<double> maindeck_inclusion() const noexcept
			{
				if (this->pool_copies <= 0) return std::nullopt;
				return static_cast<double>(this->maindeck_copies) /
					static_cast<double>(this->pool_copies);
			}
		};

		struct LimitedArchetypeStats
		{
			std::string archetype;
			std::int64_t decks = 0;
			DeckStats stats;

			bool is_outlier() const noexcept
			{
				if (this->stats.games < k_limited_archetype_min_sample)
				{
					return false;
				}
				const double wr = this->stats.win_rate();
				return wr < k_deck_outlier_low || wr > k_deck_outlier_high;
			}
		};

		struct BoosterBalanceStats
		{
			std::string format;
			std::int64_t packs_generated = 0;
			std::int64_t total_cards = 0;
			std::int64_t token_count = 0;
			std::array<std::int64_t, manaclub::rules::mana_color_count> monocolor_counts{};
			std::int64_t multicolor_count = 0;
			std::int64_t colorless_count = 0;
			std::int64_t common_count = 0;
			std::int64_t uncommon_count = 0;
			std::int64_t rare_count = 0;
			std::vector<std::string> flags;

			std::int64_t monocolor_total() const noexcept
			{
				std::int64_t total = 0;
				for (const std::int64_t v : this->monocolor_counts) total += v;
				return total;
			}
		};

		struct LimitedGameJob
		{
			std::size_t deck_0 = 0;
			std::size_t deck_1 = 0;
			std::uint64_t seed = 0;
		};

		struct LimitedDeckInstance
		{
			std::string format;
			std::string archetype;
			std::vector<std::string> cards;
			std::vector<std::size_t> unique_card_indices;
		};

		struct LimitedReport
		{
			std::string format;
			int pods = 0;
			std::int64_t total_decks = 0;
			std::int64_t total_games = 0;
			std::uint64_t total_turns = 0;
			std::int64_t total_timeouts = 0;
			std::int64_t short_decks = 0;
			std::vector<BoosterBalanceStats> booster_balance;
			std::vector<LimitedArchetypeStats> archetypes;
			std::vector<LimitedCardStats> card_stats;

			double avg_turns() const noexcept
			{
				if (this->total_games <= 0) return 0.0;
				return static_cast<double>(this->total_turns) /
					static_cast<double>(this->total_games);
			}
		};

		std::string compute_deck_archetype_code(
			const std::vector<manaclub::world::DeckEntry>& entries,
			const manaclub::rules::CardCatalog& catalog)
		{
			std::array<std::int64_t, manaclub::rules::mana_color_count> pips{};
			std::array<std::int64_t, manaclub::rules::mana_color_count> lands{};
			for (const manaclub::world::DeckEntry& e : entries)
			{
				if (e.count <= 0) continue;
				const manaclub::rules::CardDef* def = catalog.find(e.card_id);
				if (def == nullptr) continue;
				if (def->type == manaclub::rules::CardType::land)
				{
					const auto produced = manaclub::rules::card_mana_colors(*def);
					for (const manaclub::rules::ManaColor c : produced)
					{
						lands[manaclub::rules::color_index(c)] += e.count;
					}
				}
				else
				{
					bool has_pip = false;
					for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
					{
						if (def->cost.colored[c] > 0)
						{
							pips[c] += static_cast<std::int64_t>(def->cost.colored[c]) * e.count;
							has_pip = true;
						}
					}
					if (!has_pip && def->color.has_value())
					{
						pips[manaclub::rules::color_index(*def->color)] += e.count;
					}
				}
			}

			bool any_pip = false;
			for (const std::int64_t v : pips)
			{
				if (v > 0) { any_pip = true; break; }
			}
			const auto& metric = any_pip ? pips : lands;

			std::array<std::size_t, manaclub::rules::mana_color_count> ranked{ 0, 1, 2, 3, 4 };
			std::stable_sort(
				ranked.begin(),
				ranked.end(),
				[&](std::size_t a, std::size_t b)
				{
					return metric[a] > metric[b];
				});

			std::vector<std::size_t> chosen;
			if (metric[ranked[0]] > 0) chosen.push_back(ranked[0]);
			if (metric[ranked[1]] > 0) chosen.push_back(ranked[1]);
			if (chosen.empty())
			{
				return "C";
			}
			std::sort(chosen.begin(), chosen.end());
			std::string code;
			for (const std::size_t c : chosen)
			{
				code += k_color_keys[c];
			}
			return code;
		}

		void record_booster_card(
			BoosterBalanceStats& stats,
			const manaclub::rules::CardDef* def) noexcept
		{
			++stats.total_cards;
			if (def == nullptr)
			{
				++stats.colorless_count;
				return;
			}
			if (def->is_token)
			{
				++stats.token_count;
			}
			switch (def->rarity)
			{
			case manaclub::rules::CardRarity::common: ++stats.common_count; break;
			case manaclub::rules::CardRarity::uncommon: ++stats.uncommon_count; break;
			case manaclub::rules::CardRarity::rare: ++stats.rare_count; break;
			}
			const std::string code = card_color_code(*def);
			if (code == "M")
			{
				++stats.multicolor_count;
			}
			else if (code == "C")
			{
				++stats.colorless_count;
			}
			else if (code.size() == 1)
			{
				for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
				{
					if (code[0] == k_color_keys[c][0])
					{
						++stats.monocolor_counts[c];
						break;
					}
				}
			}
		}

		void evaluate_booster_flags(BoosterBalanceStats& stats)
		{
			if (stats.token_count > 0)
			{
				stats.flags.push_back(
					"token_leaked:" + std::to_string(stats.token_count));
			}

			const std::int64_t mono_total = stats.monocolor_total();
			if (mono_total >= k_limited_color_min_sample)
			{
				for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
				{
					const double share =
						static_cast<double>(stats.monocolor_counts[c]) /
						static_cast<double>(mono_total);
					if (share < 0.20 - k_limited_color_dev_threshold)
					{
						std::ostringstream oss;
						oss << "color_underrepresented:" << k_color_keys[c]
							<< "(" << std::fixed << std::setprecision(1) << (share * 100.0) << "%)";
						stats.flags.push_back(oss.str());
					}
					else if (share > 0.20 + k_limited_color_dev_threshold)
					{
						std::ostringstream oss;
						oss << "color_overrepresented:" << k_color_keys[c]
							<< "(" << std::fixed << std::setprecision(1) << (share * 100.0) << "%)";
						stats.flags.push_back(oss.str());
					}
				}
			}

			if (stats.total_cards >= 30)
			{
				const bool is_sealed = (stats.format == "sealed");
				const double exp_c = is_sealed ? (24.0 / 36.0) : 0.60;
				const double exp_u = is_sealed ? (9.0 / 36.0) : 0.30;
				const double exp_r = is_sealed ? (3.0 / 36.0) : 0.10;
				auto check_rarity = [&](const char* name, std::int64_t count, double expected)
				{
					const double actual =
						static_cast<double>(count) / static_cast<double>(stats.total_cards);
					if (std::fabs(actual - expected) >= k_limited_rarity_dev_threshold)
					{
						std::ostringstream oss;
						oss << "rarity_skew:" << name << "("
							<< std::fixed << std::setprecision(1) << (actual * 100.0)
							<< "% vs " << (expected * 100.0) << "%)";
						stats.flags.push_back(oss.str());
					}
				};
				check_rarity("common", stats.common_count, exp_c);
				check_rarity("uncommon", stats.uncommon_count, exp_u);
				check_rarity("rare", stats.rare_count, exp_r);
			}
		}

		LimitedReport run_limited_mode(
			const manaclub::world::PackData& pack,
			const manaclub::rules::CardCatalog& catalog,
			const CardIndex& card_index,
			const CliOptions& opts)
		{
			LimitedReport rep;
			rep.format = std::string(to_string(opts.limited_format));
			rep.pods = opts.pods;
			rep.card_stats.resize(card_index.ids.size());

			const bool run_draft =
				opts.limited_format == LimitedModeFormat::draft ||
				opts.limited_format == LimitedModeFormat::both;
			const bool run_sealed =
				opts.limited_format == LimitedModeFormat::sealed ||
				opts.limited_format == LimitedModeFormat::both;

			std::vector<LimitedDeckInstance> deck_instances;
			std::vector<LimitedGameJob> jobs;
			std::uint64_t game_counter = 0;

			auto register_seat_deck = [&](
				std::string_view fmt,
				const std::vector<std::string>& pool,
				const std::vector<manaclub::world::DeckEntry>& deck_entries) -> std::size_t
			{
				for (const std::string& cid : pool)
				{
					if (const std::optional<std::size_t> idx = card_index.find(cid))
					{
						++rep.card_stats[*idx].pool_copies;
					}
				}

				std::map<std::string, int> pool_counts;
				for (const std::string& cid : pool) ++pool_counts[cid];

				std::set<std::size_t> unique_set;
				std::vector<std::string> expanded;
				for (const manaclub::world::DeckEntry& e : deck_entries)
				{
					if (e.count <= 0) continue;
					expanded.insert(expanded.end(), static_cast<std::size_t>(e.count), e.card_id);
					if (const std::optional<std::size_t> idx = card_index.find(e.card_id))
					{
						unique_set.insert(*idx);
						const manaclub::rules::CardDef* def = catalog.find(e.card_id);
						if (def != nullptr && !manaclub::world::is_basic_land(*def))
						{
							const auto pit = pool_counts.find(e.card_id);
							if (pit != pool_counts.end() && pit->second > 0)
							{
								const int used = std::min(e.count, pit->second);
								rep.card_stats[*idx].maindeck_copies += used;
								pit->second -= used;
							}
						}
					}
				}
				if (static_cast<int>(expanded.size()) < pack.min_deck_size)
				{
					++rep.short_decks;
				}
				const std::size_t di = deck_instances.size();
				LimitedDeckInstance inst;
				inst.format = std::string(fmt);
				inst.archetype = compute_deck_archetype_code(deck_entries, catalog);
				inst.cards = std::move(expanded);
				inst.unique_card_indices.assign(unique_set.begin(), unique_set.end());
				deck_instances.push_back(std::move(inst));
				++rep.total_decks;
				return di;
			};

			auto enqueue_pod_matches = [&](const std::vector<std::size_t>& seat_decks, std::uint64_t pod_seed)
			{
				for (std::size_t a = 0; a < seat_decks.size(); ++a)
				{
					for (std::size_t b = a + 1; b < seat_decks.size(); ++b)
					{
						for (int g = 0; g < opts.games_per_pair; ++g)
						{
							const bool swap =
								(((a ^ b) ^ static_cast<std::size_t>(g)) & std::size_t{ 1 }) != 0;
							jobs.push_back(LimitedGameJob{
								swap ? seat_decks[b] : seat_decks[a],
								swap ? seat_decks[a] : seat_decks[b],
								mix_seed(pod_seed, game_counter++)
							});
						}
					}
				}
			};

			if (run_draft)
			{
				BoosterBalanceStats draft_bal;
				draft_bal.format = "draft";

				for (int p = 0; p < opts.pods; ++p)
				{
					const std::uint64_t pod_seed =
						mix_seed(opts.seed, 0xD8AF7000ULL + static_cast<std::uint64_t>(p));
					manaclub::world::LimitedRunState run =
						manaclub::world::start_draft_run(pack, pod_seed);

					int guard = 0;
					while (run.stage == manaclub::world::LimitedStage::drafting && guard < 200)
					{
						const int cur_pack = run.pack_index;
						const int cur_pick = run.pick_index;
						if (cur_pick == 0)
						{
							for (std::size_t s = 0; s < manaclub::world::limited_seat_count; ++s)
							{
								if (run.current_packs[s].empty()) continue;
								++draft_bal.packs_generated;
								for (const std::string& cid : run.current_packs[s])
								{
									record_booster_card(draft_bal, catalog.find(cid));
								}
							}
						}

						std::array<std::size_t, manaclub::world::limited_seat_count> prev_pool_sizes{};
						for (std::size_t s = 0; s < manaclub::world::limited_seat_count; ++s)
						{
							prev_pool_sizes[s] = run.seat_pools[s].size();
							for (const std::string& cid : run.current_packs[s])
							{
								if (const std::optional<std::size_t> idx = card_index.find(cid))
								{
									++rep.card_stats[*idx].draft_seen;
								}
							}
						}

						if (run.current_packs[0].empty())
						{
							break;
						}
						const std::uint64_t seat0_seed = mix_seed(
							pod_seed,
							static_cast<std::uint64_t>(cur_pack * 1000 + cur_pick * 16));
						const std::size_t seat0_pick = manaclub::world::choose_ai_draft_pick(
							pack,
							run.current_packs[0],
							run.seat_pools[0],
							seat0_seed);
						if (!manaclub::world::make_draft_pick(run, pack, seat0_pick))
						{
							break;
						}

						const std::int64_t pick_order = static_cast<std::int64_t>(cur_pick + 1);
						for (std::size_t s = 0; s < manaclub::world::limited_seat_count; ++s)
						{
							if (run.seat_pools[s].size() > prev_pool_sizes[s])
							{
								const std::string& picked_id = run.seat_pools[s].back();
								if (const std::optional<std::size_t> idx = card_index.find(picked_id))
								{
									++rep.card_stats[*idx].draft_picked;
									rep.card_stats[*idx].draft_pick_order_sum += pick_order;
								}
							}
						}
						++guard;
					}

					std::vector<std::size_t> seat_decks;
					seat_decks.reserve(manaclub::world::limited_seat_count);
					for (std::size_t s = 0; s < manaclub::world::limited_seat_count; ++s)
					{
						if (run.seat_pools[s].empty()) continue;
						const std::vector<manaclub::world::DeckEntry> built =
							manaclub::world::build_ai_limited_deck(pack, run.seat_pools[s]);
						if (!built.empty())
						{
							seat_decks.push_back(register_seat_deck("draft", run.seat_pools[s], built));
						}
					}
					enqueue_pod_matches(seat_decks, pod_seed);
				}

				evaluate_booster_flags(draft_bal);
				rep.booster_balance.push_back(std::move(draft_bal));
			}

			if (run_sealed)
			{
				BoosterBalanceStats sealed_bal;
				sealed_bal.format = "sealed";

				for (int p = 0; p < opts.pods; ++p)
				{
					const std::uint64_t pod_seed =
						mix_seed(opts.seed, 0x5EA1ED00ULL + static_cast<std::uint64_t>(p));
					std::vector<std::size_t> seat_decks;
					seat_decks.reserve(manaclub::world::limited_seat_count);

					for (std::size_t s = 0; s < manaclub::world::limited_seat_count; ++s)
					{
						const std::uint64_t seat_seed = mix_seed(pod_seed, s);
						const manaclub::world::LimitedRunState run =
							manaclub::world::start_sealed_run(pack, seat_seed);
						if (!run.player_pool.empty())
						{
							sealed_bal.packs_generated += 3;
							for (const std::string& cid : run.player_pool)
							{
								record_booster_card(sealed_bal, catalog.find(cid));
							}
							const std::vector<manaclub::world::DeckEntry> built =
								manaclub::world::build_ai_limited_deck(pack, run.player_pool);
							if (!built.empty())
							{
								seat_decks.push_back(register_seat_deck("sealed", run.player_pool, built));
							}
						}
					}
					enqueue_pod_matches(seat_decks, pod_seed);
				}

				evaluate_booster_flags(sealed_bal);
				rep.booster_balance.push_back(std::move(sealed_bal));
			}

			std::map<std::string, LimitedArchetypeStats> arch_map;
			for (const LimitedDeckInstance& di : deck_instances)
			{
				auto& as = arch_map[di.archetype];
				as.archetype = di.archetype;
				++as.decks;
			}

			const std::vector<GameOutcome> outcomes = run_jobs_parallel(
				jobs.size(),
				opts.threads,
				[&](std::size_t job_idx)
				{
					const LimitedGameJob& job = jobs[job_idx];
					const LimitedDeckInstance& d0 = deck_instances[job.deck_0];
					const LimitedDeckInstance& d1 = deck_instances[job.deck_1];
					return run_game(
						pack,
						catalog,
						card_index,
						d0.cards,
						d1.cards,
						d0.unique_card_indices,
						d1.unique_card_indices,
						job.seed,
						opts.tier);
				});

			for (std::size_t job_idx = 0; job_idx < jobs.size(); ++job_idx)
			{
				const LimitedGameJob& job = jobs[job_idx];
				const GameOutcome& outcome = outcomes[job_idx];
				const LimitedDeckInstance& d0 = deck_instances[job.deck_0];
				const LimitedDeckInstance& d1 = deck_instances[job.deck_1];
				LimitedArchetypeStats& a0 = arch_map[d0.archetype];
				LimitedArchetypeStats& a1 = arch_map[d1.archetype];

				++rep.total_games;
				rep.total_turns += static_cast<std::uint64_t>(outcome.turns);
				++a0.stats.games;
				++a1.stats.games;
				a0.stats.total_turns += static_cast<std::uint64_t>(outcome.turns);
				a1.stats.total_turns += static_cast<std::uint64_t>(outcome.turns);
				if (outcome.timed_out)
				{
					++rep.total_timeouts;
					++a0.stats.timeouts;
					++a1.stats.timeouts;
				}
				if (outcome.winner < 0)
				{
					++a0.stats.draws;
					++a1.stats.draws;
				}
				else if (outcome.winner == 0)
				{
					++a0.stats.wins;
					++a1.stats.losses;
				}
				else
				{
					++a1.stats.wins;
					++a0.stats.losses;
				}

				for (int s = 0; s < 2; ++s)
				{
					const bool seat_won = (outcome.winner == s);
					for (const GameCardTelemetry& entry : outcome.seat_cards[static_cast<std::size_t>(s)])
					{
						CardStats& cs = rep.card_stats[static_cast<std::size_t>(entry.card_index)].game_stats;
						const std::uint8_t f = entry.flags;
						if ((f & k_card_flag_in_deck) != 0u) { ++cs.games_in_deck; if (seat_won) ++cs.wins_in_deck; }
						if ((f & k_card_flag_opening_hand) != 0u) { ++cs.in_opening_hand; if (seat_won) ++cs.wins_opening_hand; }
						if ((f & k_card_flag_drawn) != 0u) { ++cs.drawn_games; if (seat_won) ++cs.wins_when_drawn; }
						if ((f & k_card_flag_played) != 0u) { ++cs.played_games; if (seat_won) ++cs.wins_when_played; }
						if ((f & k_card_flag_played_from_hand) != 0u) { ++cs.played_from_hand_games; }
						if ((f & k_card_flag_cycled) != 0u) { ++cs.cycled_games; }
						if ((f & k_card_flag_flashback) != 0u) { ++cs.flashback_games; }
						if ((f & k_card_flag_mulliganed) != 0u) { ++cs.mulliganed_away; }
					}
				}
			}

			for (auto& [_, as] : arch_map)
			{
				rep.archetypes.push_back(std::move(as));
			}
			std::sort(
				rep.archetypes.begin(),
				rep.archetypes.end(),
				[](const LimitedArchetypeStats& a, const LimitedArchetypeStats& b)
				{
					if (a.stats.win_rate() != b.stats.win_rate())
					{
						return a.stats.win_rate() > b.stats.win_rate();
					}
					return a.archetype < b.archetype;
				});
			return rep;
		}

		GateEvaluation evaluate_limited_gates(const CliOptions& opts, const LimitedReport& rep)
		{
			GateEvaluation eval;
			eval.enabled =
				opts.fail_on_outlier ||
				opts.max_timeouts.has_value() ||
				opts.min_win_rate_pct.has_value() ||
				opts.max_win_rate_pct.has_value();
			if (!eval.enabled) return eval;

			if (opts.max_timeouts.has_value() && rep.total_timeouts > *opts.max_timeouts)
			{
				eval.violations.push_back(
					"Limited timeouts " + std::to_string(rep.total_timeouts) +
					" exceeded --max-timeouts " + std::to_string(*opts.max_timeouts));
			}
			for (const LimitedArchetypeStats& as : rep.archetypes)
			{
				if (as.stats.games < k_limited_archetype_min_sample) continue;
				const double pct = as.stats.win_rate() * 100.0;
				if (opts.fail_on_outlier && as.is_outlier())
				{
					std::ostringstream oss;
					oss << "Archetype '" << as.archetype << "' is an outlier at "
						<< std::fixed << std::setprecision(1) << pct << "% win rate (<25% or >75%)";
					eval.violations.push_back(oss.str());
				}
				if (opts.min_win_rate_pct.has_value() && pct < *opts.min_win_rate_pct)
				{
					std::ostringstream oss;
					oss << "Archetype '" << as.archetype << "' win rate "
						<< std::fixed << std::setprecision(1) << pct << "% is below --min-win-rate "
						<< *opts.min_win_rate_pct << "%";
					eval.violations.push_back(oss.str());
				}
				if (opts.max_win_rate_pct.has_value() && pct > *opts.max_win_rate_pct)
				{
					std::ostringstream oss;
					oss << "Archetype '" << as.archetype << "' win rate "
						<< std::fixed << std::setprecision(1) << pct << "% exceeds --max-win-rate "
						<< *opts.max_win_rate_pct << "%";
					eval.violations.push_back(oss.str());
				}
			}
			if (opts.fail_on_outlier)
			{
				for (const BoosterBalanceStats& bb : rep.booster_balance)
				{
					if (bb.token_count > 0)
					{
						eval.violations.push_back(
							"Booster format '" + bb.format + "' leaked " +
							std::to_string(bb.token_count) + " token(s)");
					}
				}
			}
			eval.passed = eval.violations.empty();
			return eval;
		}

		std::string build_limited_json_report(
			const manaclub::world::PackData& pack,
			const manaclub::rules::CardCatalog& catalog,
			const CardIndex& card_index,
			const CliOptions& opts,
			const LimitedReport& rep,
			const GateEvaluation& gates)
		{
			labrador::JsonWriter w(true);
			w.begin_object();
			w.key("mode"); w.string("limited");
			w.key("pack_id"); w.string(pack.id);
			w.key("format"); w.string(rep.format);
			w.key("pods"); w.integer(static_cast<std::int64_t>(rep.pods));
			w.key("games_per_pair"); w.integer(static_cast<std::int64_t>(opts.games_per_pair));
			w.key("tier"); w.string(manaclub::rules::to_string(opts.tier));
			w.key("seed"); w.uinteger(opts.seed);
			w.key("threads"); w.integer(static_cast<std::int64_t>(opts.threads));
			w.key("total_decks"); w.integer(rep.total_decks);
			w.key("short_decks"); w.integer(rep.short_decks);
			w.key("total_games"); w.integer(rep.total_games);
			w.key("total_timeouts"); w.integer(rep.total_timeouts);
			w.key("avg_turns"); w.number(rep.avg_turns());

			w.key("booster_balance");
			w.begin_array();
			for (const BoosterBalanceStats& bb : rep.booster_balance)
			{
				w.begin_object();
				w.key("format"); w.string(bb.format);
				w.key("packs_generated"); w.integer(bb.packs_generated);
				w.key("total_cards"); w.integer(bb.total_cards);
				w.key("token_count"); w.integer(bb.token_count);
				w.key("colors");
				w.begin_object();
				for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
				{
					w.key(k_color_keys[c]); w.integer(bb.monocolor_counts[c]);
				}
				w.key("M"); w.integer(bb.multicolor_count);
				w.key("C"); w.integer(bb.colorless_count);
				w.end_object();
				w.key("rarities");
				w.begin_object();
				w.key("common"); w.integer(bb.common_count);
				w.key("uncommon"); w.integer(bb.uncommon_count);
				w.key("rare"); w.integer(bb.rare_count);
				w.end_object();
				w.key("flags");
				w.begin_array();
				for (const std::string& flag : bb.flags) w.string(flag);
				w.end_array();
				w.end_object();
			}
			w.end_array();

			w.key("archetypes");
			w.begin_array();
			for (const LimitedArchetypeStats& as : rep.archetypes)
			{
				w.begin_object();
				w.key("archetype"); w.string(as.archetype);
				w.key("decks"); w.integer(as.decks);
				w.key("wins"); w.integer(as.stats.wins);
				w.key("losses"); w.integer(as.stats.losses);
				w.key("draws"); w.integer(as.stats.draws);
				w.key("timeouts"); w.integer(as.stats.timeouts);
				w.key("games"); w.integer(as.stats.games);
				w.key("win_rate"); w.number(as.stats.win_rate());
				w.key("avg_turns"); w.number(as.stats.avg_turns());
				w.key("outlier"); w.boolean(as.is_outlier());
				w.end_object();
			}
			w.end_array();

			w.key("cards");
			w.begin_array();
			for (std::size_t idx = 0; idx < card_index.ids.size(); ++idx)
			{
				const LimitedCardStats& lcs = rep.card_stats[idx];
				if (lcs.draft_seen == 0 && lcs.pool_copies == 0 && lcs.game_stats.games_in_deck == 0)
				{
					continue;
				}
				const std::string& cid = card_index.ids[idx];
				const manaclub::rules::CardDef* def = catalog.find(cid);
				w.begin_object();
				w.key("id"); w.string(cid);
				w.key("name"); w.string(def != nullptr ? def->name : cid);
				w.key("type"); w.string(def != nullptr ? manaclub::rules::to_string(def->type) : std::string_view("unknown"));
				w.key("color"); w.string(def != nullptr ? card_color_code(*def) : std::string("C"));
				w.key("rarity"); w.string(def != nullptr ? manaclub::rules::to_string(def->rarity) : std::string_view("unknown"));
				w.key("draft_seen"); w.integer(lcs.draft_seen);
				w.key("draft_picked"); w.integer(lcs.draft_picked);
				if (const auto v = lcs.draft_pick_rate()) { w.key("draft_pick_rate"); w.number(*v); }
				if (const auto v = lcs.avg_pick_order()) { w.key("avg_pick_order"); w.number(*v); }
				w.key("pool_copies"); w.integer(lcs.pool_copies);
				w.key("maindeck_copies"); w.integer(lcs.maindeck_copies);
				if (const auto v = lcs.maindeck_inclusion()) { w.key("maindeck_inclusion"); w.number(*v); }
				w.key("drawn_games"); w.integer(lcs.game_stats.drawn_games);
				w.key("played_games"); w.integer(lcs.game_stats.played_games);
				if (const auto v = lcs.game_stats.wrwd()) { w.key("wrwd"); w.number(*v); }
				if (const auto v = lcs.game_stats.wrwp()) { w.key("wrwp"); w.number(*v); }
				if (const auto v = lcs.game_stats.iwd()) { w.key("iwd"); w.number(*v); }
				if (const auto v = lcs.game_stats.play_rate()) { w.key("play_rate"); w.number(*v); }
				w.end_object();
			}
			w.end_array();

			w.key("gates");
			w.begin_object();
			w.key("enabled"); w.boolean(gates.enabled);
			w.key("passed"); w.boolean(gates.passed);
			w.key("violations");
			w.begin_array();
			for (const std::string& msg : gates.violations) w.string(msg);
			w.end_array();
			w.end_object();

			w.end_object();
			return w.finish() + "\n";
		}

		std::string build_limited_html_report(
			const manaclub::world::PackData& pack,
			const manaclub::rules::CardCatalog& catalog,
			const CardIndex& card_index,
			const CliOptions& opts,
			const LimitedReport& rep,
			const GateEvaluation& gates)
		{
			std::ostringstream h;
			emit_shared_html_head(h, "ManaClub Limited Balance Report - " + pack.id);
			h << "<h1>ManaClub Limited Balance Report &mdash; " << escape_html(pack.display_name)
				<< " <span class=\"mut\">(" << escape_html(pack.id) << ")</span></h1>\n"
				<< "<div class=\"sub\">Format: <strong>" << escape_html(rep.format)
				<< "</strong> &middot; Pods: <strong>" << rep.pods
				<< "</strong> &middot; Games/pair: <strong>" << opts.games_per_pair
				<< "</strong> &middot; Tier: <strong>" << escape_html(manaclub::rules::to_string(opts.tier))
				<< "</strong> &middot; Seed: <strong>" << opts.seed << "</strong></div>\n";

			h << "<div class=\"kpis\">\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Decks Built</div><div class=\"val\">" << rep.total_decks << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Total Games</div><div class=\"val\">" << rep.total_games << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Avg Turns</div><div class=\"val\">" << fmt_fixed(rep.avg_turns(), 2) << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Timeouts</div><div class=\"val\">" << rep.total_timeouts << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Archetypes</div><div class=\"val\">" << rep.archetypes.size() << "</div></div>\n";
			if (gates.enabled)
			{
				h << "<div class=\"kpi " << (gates.passed ? "gate-pass" : "gate-fail")
					<< "\"><div class=\"lbl\">CI Gate</div><div class=\"val\">"
					<< (gates.passed ? "PASS" : "FAIL") << "</div></div>\n";
			}
			h << "</div>\n";

			h << "<h2>Booster Color &amp; Rarity Balance</h2>\n<div class=\"panel\"><table><thead><tr>"
				<< "<th>Format</th><th class=\"num\">Packs</th><th class=\"num\">Cards</th>"
				<< "<th class=\"num\">W</th><th class=\"num\">U</th><th class=\"num\">B</th>"
				<< "<th class=\"num\">R</th><th class=\"num\">G</th><th class=\"num\">M</th><th class=\"num\">C</th>"
				<< "<th class=\"num\">Common</th><th class=\"num\">Uncommon</th><th class=\"num\">Rare</th>"
				<< "<th>Flags</th></tr></thead><tbody>\n";
			for (const BoosterBalanceStats& bb : rep.booster_balance)
			{
				h << "<tr><td><strong>" << escape_html(bb.format) << "</strong></td>"
					<< "<td class=\"num\">" << bb.packs_generated << "</td>"
					<< "<td class=\"num\">" << bb.total_cards << "</td>";
				for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
				{
					h << "<td class=\"num\">" << bb.monocolor_counts[c] << "</td>";
				}
				h << "<td class=\"num\">" << bb.multicolor_count << "</td>"
					<< "<td class=\"num\">" << bb.colorless_count << "</td>"
					<< "<td class=\"num\">" << bb.common_count << "</td>"
					<< "<td class=\"num\">" << bb.uncommon_count << "</td>"
					<< "<td class=\"num\">" << bb.rare_count << "</td><td>";
				if (bb.flags.empty())
				{
					h << "<span class=\"badge b-ok\">BALANCED</span>";
				}
				else
				{
					for (const std::string& f : bb.flags)
					{
						h << "<span class=\"badge b-low\">" << escape_html(f) << "</span>";
					}
				}
				h << "</td></tr>\n";
			}
			h << "</tbody></table></div>\n";

			h << "<h2>2-Color Archetype Win Rates</h2>\n<div class=\"panel\"><table><thead><tr>"
				<< "<th>Archetype</th><th class=\"num\">Decks</th><th class=\"num\">W-L-D</th>"
				<< "<th class=\"num\">Win%</th><th class=\"num\">TO</th><th class=\"num\">Avg Trn</th><th>Status</th>"
				<< "</tr></thead><tbody>\n";
			for (const LimitedArchetypeStats& as : rep.archetypes)
			{
				const std::string wld = std::to_string(as.stats.wins) + "-" +
					std::to_string(as.stats.losses) + "-" + std::to_string(as.stats.draws);
				h << "<tr><td><strong>" << escape_html(as.archetype) << "</strong></td>"
					<< "<td class=\"num\">" << as.decks << "</td>"
					<< "<td class=\"num\">" << wld << "</td>"
					<< "<td class=\"num\">" << fmt_pct(as.stats.games > 0 ? std::optional<double>(as.stats.win_rate()) : std::nullopt, 1) << "</td>"
					<< "<td class=\"num\">" << as.stats.timeouts << "</td>"
					<< "<td class=\"num\">" << fmt_fixed(as.stats.avg_turns(), 2) << "</td><td>";
				if (as.stats.games < k_limited_archetype_min_sample)
				{
					h << "<span class=\"badge b-small\">LOW N</span>";
				}
				else if (as.is_outlier())
				{
					h << "<span class=\"badge " << (as.stats.win_rate() > k_deck_outlier_high ? "b-high" : "b-low")
						<< "\">" << (as.stats.win_rate() > k_deck_outlier_high ? "HIGH" : "LOW") << "</span>";
				}
				else
				{
					h << "<span class=\"badge b-ok\">OK</span>";
				}
				h << "</td></tr>\n";
			}
			h << "</tbody></table></div>\n";

			h << "<h2>Card Draft &amp; Maindeck Metrics</h2>\n<div class=\"panel\"><table><thead><tr>"
				<< "<th>Card ID</th><th>Name</th><th>Color</th><th>Rarity</th>"
				<< "<th class=\"num\">Seen</th><th class=\"num\">Picked</th><th class=\"num\">Pick%</th>"
				<< "<th class=\"num\">ATA</th><th class=\"num\">Pool</th><th class=\"num\">MD</th>"
				<< "<th class=\"num\">MD%</th><th class=\"num\">WRWD</th><th class=\"num\">IWD</th>"
				<< "</tr></thead><tbody>\n";
			for (std::size_t idx = 0; idx < card_index.ids.size(); ++idx)
			{
				const LimitedCardStats& lcs = rep.card_stats[idx];
				if (lcs.draft_seen == 0 && lcs.pool_copies == 0) continue;
				const std::string& cid = card_index.ids[idx];
				const manaclub::rules::CardDef* def = catalog.find(cid);
				const std::string color = def != nullptr ? card_color_code(*def) : std::string("C");
				h << "<tr><td><code>" << escape_html(cid) << "</code></td>"
					<< "<td>" << escape_html(def != nullptr ? def->name : cid) << "</td>"
					<< "<td><span class=\"pip pip-" << escape_html(color) << "\">" << escape_html(color) << "</span></td>"
					<< "<td>" << escape_html(def != nullptr ? manaclub::rules::to_string(def->rarity) : std::string_view("unknown")) << "</td>"
					<< "<td class=\"num\">" << lcs.draft_seen << "</td>"
					<< "<td class=\"num\">" << lcs.draft_picked << "</td>"
					<< "<td class=\"num\">" << fmt_pct(lcs.draft_pick_rate(), 1) << "</td>"
					<< "<td class=\"num\">" << (lcs.avg_pick_order().has_value() ? fmt_fixed(*lcs.avg_pick_order(), 2) : "&mdash;") << "</td>"
					<< "<td class=\"num\">" << lcs.pool_copies << "</td>"
					<< "<td class=\"num\">" << lcs.maindeck_copies << "</td>"
					<< "<td class=\"num\">" << fmt_pct(lcs.maindeck_inclusion(), 1) << "</td>"
					<< "<td class=\"num\">" << fmt_pct(lcs.game_stats.wrwd(), 1) << "</td>"
					<< "<td class=\"num\">" << fmt_signed_pp(lcs.game_stats.iwd(), 1) << "</td></tr>\n";
			}
			h << "</tbody></table></div>\n</body>\n</html>\n";
			return h.str();
		}

		void write_limited_text_report(
			const manaclub::world::PackData& pack,
			const CardIndex& card_index,
			const CliOptions& opts,
			const LimitedReport& rep,
			const GateEvaluation& gates)
		{
			std::cout << "ManaClub Limited Balance Simulation\n";
			std::cout << "Pack: " << pack.id << " (" << pack.display_name << ")\n";
			std::cout << "Format: " << rep.format
				<< " | Pods: " << rep.pods
				<< " | Decks: " << rep.total_decks
				<< " | Games: " << rep.total_games
				<< " | Tier: " << manaclub::rules::to_string(opts.tier)
				<< " | Seed: " << opts.seed
				<< " | Threads: " << opts.threads << "\n";
			std::cout << std::fixed << std::setprecision(2)
				<< "Average turns/game: " << rep.avg_turns()
				<< " | Timeouts: " << rep.total_timeouts
				<< " | Short decks: " << rep.short_decks << "\n\n";

			std::cout << "Booster Balance:\n";
			for (const BoosterBalanceStats& bb : rep.booster_balance)
			{
				std::cout << "  [" << bb.format << "] packs=" << bb.packs_generated
					<< " cards=" << bb.total_cards
					<< " W=" << bb.monocolor_counts[0]
					<< " U=" << bb.monocolor_counts[1]
					<< " B=" << bb.monocolor_counts[2]
					<< " R=" << bb.monocolor_counts[3]
					<< " G=" << bb.monocolor_counts[4]
					<< " M=" << bb.multicolor_count
					<< " C=" << bb.colorless_count
					<< " | C/U/R=" << bb.common_count << "/" << bb.uncommon_count << "/" << bb.rare_count;
				if (bb.flags.empty())
				{
					std::cout << " | OK\n";
				}
				else
				{
					std::cout << " | FLAGS:";
					for (const std::string& f : bb.flags) std::cout << " " << f;
					std::cout << "\n";
				}
			}

			std::cout << "\n2-Color Archetypes:\n";
			for (const LimitedArchetypeStats& as : rep.archetypes)
			{
				std::cout << "  " << std::left << std::setw(6) << as.archetype
					<< std::right << std::setw(4) << as.decks << "d  "
					<< std::setw(10) << (std::to_string(as.stats.wins) + "-" + std::to_string(as.stats.losses) + "-" + std::to_string(as.stats.draws))
					<< std::fixed << std::setprecision(1)
					<< std::setw(7) << (as.stats.win_rate() * 100.0) << "%"
					<< (as.is_outlier() ? "  OUTLIER" : "") << "\n";
			}

			std::vector<std::size_t> order;
			for (std::size_t idx = 0; idx < card_index.ids.size(); ++idx)
			{
				if (rep.card_stats[idx].draft_picked > 0 || rep.card_stats[idx].pool_copies > 0)
				{
					order.push_back(idx);
				}
			}
			std::sort(
				order.begin(),
				order.end(),
				[&](std::size_t a, std::size_t b)
				{
					const double pa = rep.card_stats[a].draft_pick_rate().value_or(0.0);
					const double pb = rep.card_stats[b].draft_pick_rate().value_or(0.0);
					if (pa != pb) return pa > pb;
					return card_index.ids[a] < card_index.ids[b];
				});

			std::cout << "\nTop Limited Cards (tracked: " << order.size() << "):\n";
			std::cout << "  " << std::left << std::setw(25) << "Card ID"
				<< std::right << std::setw(7) << "Pick%"
				<< std::setw(6) << "ATA"
				<< std::setw(7) << "MD%"
				<< std::setw(8) << "WRWD" << "\n";
			const std::size_t limit = std::min<std::size_t>(10, order.size());
			for (std::size_t i = 0; i < limit; ++i)
			{
				const std::size_t idx = order[i];
				const LimitedCardStats& lcs = rep.card_stats[idx];
				std::string id_short = card_index.ids[idx];
				if (id_short.size() > 24) id_short.resize(24);
				std::cout << "  " << std::left << std::setw(25) << id_short
					<< std::right
					<< std::setw(7) << (lcs.draft_pick_rate().has_value() ? fmt_fixed(*lcs.draft_pick_rate() * 100.0, 1) + "%" : "-")
					<< std::setw(6) << (lcs.avg_pick_order().has_value() ? fmt_fixed(*lcs.avg_pick_order(), 2) : "-")
					<< std::setw(7) << (lcs.maindeck_inclusion().has_value() ? fmt_fixed(*lcs.maindeck_inclusion() * 100.0, 1) + "%" : "-")
					<< std::setw(8) << (lcs.game_stats.wrwd().has_value() ? fmt_fixed(*lcs.game_stats.wrwd() * 100.0, 1) + "%" : "-")
					<< "\n";
			}

			if (gates.enabled)
			{
				std::cout << "\nCI Gates: " << (gates.passed ? "PASS" : "FAIL") << "\n";
				for (const std::string& msg : gates.violations)
				{
					std::cout << "  - " << msg << "\n";
				}
			}
		}

		// =========================================================================
		// Automated Puzzle Solver (--mode puzzles [--puzzle-max-nodes N])
		// =========================================================================
		enum class PuzzleSolveStatus : std::uint8_t
		{
			solved,
			unsolvable,
			timeout,
		};

		std::string_view to_string(PuzzleSolveStatus status) noexcept
		{
			switch (status)
			{
			case PuzzleSolveStatus::solved: return "SOLVED";
			case PuzzleSolveStatus::unsolvable: return "UNSOLVABLE";
			case PuzzleSolveStatus::timeout: return "TIMEOUT";
			}
			return "UNSOLVABLE";
		}

		struct PuzzleSolveResult
		{
			std::string id;
			std::string title;
			std::string difficulty;
			std::string goal;
			int turn_limit = 1;
			std::string opponent_ai_tier;
			int par_actions = 0;
			PuzzleSolveStatus status = PuzzleSolveStatus::unsolvable;
			std::size_t nodes_explored = 0;
			std::vector<std::string> witness;
			bool ambiguous = false;
			std::vector<std::string> alt_witness;
		};

		struct StateHash
		{
			std::uint64_t a = 0;
			std::uint64_t b = 0;
			bool operator==(const StateHash& other) const = default;
		};

		struct StateHashFn
		{
			std::size_t operator()(const StateHash& h) const noexcept
			{
				return static_cast<std::size_t>(h.a ^ (h.b * 0x9e3779b97f4a7c15ULL));
			}
		};

		struct HashBuilder
		{
			std::uint64_t a = 0xcbf29ce484222325ULL;
			std::uint64_t b = 0x9e3779b97f4a7c15ULL;

			void mix_u64(std::uint64_t v) noexcept
			{
				a ^= v;
				a *= 0x100000001b3ULL;
				b = mix_seed(b, v + 0x517cc1b727220a95ULL);
			}

			void mix_i64(std::int64_t v) noexcept
			{
				mix_u64(static_cast<std::uint64_t>(v));
			}

			void mix_str(std::string_view s) noexcept
			{
				mix_u64(static_cast<std::uint64_t>(s.size()));
				for (const char ch : s)
				{
					mix_u64(static_cast<unsigned char>(ch));
				}
			}

			StateHash finish() const noexcept { return StateHash{ a, b }; }
		};

		bool contains_perm_id(const std::vector<int>& ids, int perm_id) noexcept
		{
			return std::find(ids.begin(), ids.end(), perm_id) != ids.end();
		}

		void append_permanent_base_sig(
			std::ostringstream& oss,
			const manaclub::rules::MatchState& state,
			const manaclub::rules::Permanent& p)
		{
			oss << p.controller << ":" << p.card_id
				<< ":t" << (p.tapped ? 1 : 0)
				<< ":s" << (p.summoning_sick ? 1 : 0)
				<< ":k" << (p.is_token ? 1 : 0)
				<< ":d" << p.damage
				<< ":p" << p.plus_one_counters
				<< ":m" << p.minus_one_counters
				<< ":tp" << p.temp_power
				<< ":tt" << p.temp_toughness
				<< ":tk" << p.temp_keywords.bits
				<< ":dt" << (p.dealt_deathtouch_damage ? 1 : 0)
				<< ":sl" << p.saga_lore_counters
				<< ":sf" << (p.saga_final_chapter_queued ? 1 : 0)
				<< ":sh" << p.shield_counters
				<< ":kc" << p.keyword_counters.bits
				<< ":st" << p.stun_counters
				<< ":ch" << p.charge_counters
				<< ":se" << (p.sacrifice_at_end_step ? 1 : 0)
				<< ":am" << p.activated_mask_this_turn;
			if (!p.replacements.empty())
			{
				oss << ":rp[";
				for (std::size_t i = 0; i < p.replacements.size(); ++i)
				{
					if (i > 0) oss << ",";
					const manaclub::rules::ReplacementDef& r = p.replacements[i];
					oss << static_cast<unsigned>(r.kind)
						<< ":" << r.amount
						<< ":" << (r.controller_only ? 1 : 0)
						<< ":" << (r.self_only ? 1 : 0);
				}
				oss << "]";
			}
			if (contains_perm_id(state.combat.attackers, p.instance_id)) oss << ":ca1";
			if (contains_perm_id(state.combat.blocked_attackers, p.instance_id)) oss << ":cb1";
			if (contains_perm_id(state.combat.dealt_first_strike, p.instance_id)) oss << ":cfs1";
			if (contains_perm_id(state.combat.unordered_attackers, p.instance_id)) oss << ":cu1";
		}

		void append_hosted_attachment_sigs(
			std::ostringstream& oss,
			const manaclub::rules::MatchState& state,
			int host_perm_id,
			const char* label)
		{
			std::vector<std::string> hosted;
			for (const manaclub::rules::Permanent& att : state.battlefield)
			{
				if (att.attached_to == host_perm_id && att.instance_id != host_perm_id)
				{
					std::ostringstream aoss;
					append_permanent_base_sig(aoss, state, att);
					hosted.push_back(aoss.str());
				}
			}
			if (!hosted.empty())
			{
				std::sort(hosted.begin(), hosted.end());
				oss << ":" << label << "[";
				for (std::size_t i = 0; i < hosted.size(); ++i)
				{
					if (i > 0) oss << ",";
					oss << hosted[i];
				}
				oss << "]";
			}
		}

		std::string permanent_symmetry_sig(
			const manaclub::rules::MatchState& state,
			const manaclub::rules::Permanent& p)
		{
			std::ostringstream oss;
			append_permanent_base_sig(oss, state, p);
			append_hosted_attachment_sigs(oss, state, p.instance_id, "hosted");
			return oss.str();
		}

		std::string permanent_sig(
			const manaclub::rules::MatchState& state,
			const manaclub::rules::Permanent& p,
			bool include_host = true)
		{
			std::ostringstream oss;
			append_permanent_base_sig(oss, state, p);
			if (include_host)
			{
				if (p.attached_to > 0)
				{
					if (p.attached_to == p.instance_id)
					{
						oss << ":att[self]";
					}
					else if (const manaclub::rules::Permanent* host =
							manaclub::rules::find_permanent(state, p.attached_to))
					{
						oss << ":att[" << permanent_sig(state, *host, false);
						append_hosted_attachment_sigs(oss, state, host->instance_id, "hatt");
						oss << "]";
					}
					else
					{
						oss << ":att[missing]";
					}
				}
				append_hosted_attachment_sigs(oss, state, p.instance_id, "hosted");

				// Preserve exact damage-assignment order for blockers blocking `p`.
				std::vector<std::string> blocked_by;
				for (const manaclub::rules::BlockAssignment& ba : state.combat.blocks)
				{
					if (ba.attacker_id != p.instance_id) continue;
					if (const manaclub::rules::Permanent* bp =
							manaclub::rules::find_permanent(state, ba.blocker_id))
					{
						blocked_by.push_back(permanent_symmetry_sig(state, *bp));
					}
					else
					{
						blocked_by.push_back("missing");
					}
				}
				if (!blocked_by.empty())
				{
					oss << ":blkdby[";
					for (std::size_t i = 0; i < blocked_by.size(); ++i)
					{
						if (i > 0) oss << ",";
						oss << blocked_by[i];
					}
					oss << "]";
				}

				// Record attackers blocked by `p` along with `p`'s damage-assignment slot.
				std::vector<std::string> blocking;
				for (std::size_t bi = 0; bi < state.combat.blocks.size(); ++bi)
				{
					const manaclub::rules::BlockAssignment& ba = state.combat.blocks[bi];
					if (ba.blocker_id != p.instance_id) continue;
					std::size_t slot_pos = 0;
					std::size_t slot_total = 0;
					for (std::size_t j = 0; j < state.combat.blocks.size(); ++j)
					{
						if (state.combat.blocks[j].attacker_id == ba.attacker_id)
						{
							if (j < bi) ++slot_pos;
							++slot_total;
						}
					}
					std::ostringstream aoss;
					aoss << slot_pos << "/" << slot_total << "@";
					if (const manaclub::rules::Permanent* ap =
							manaclub::rules::find_permanent(state, ba.attacker_id))
					{
						aoss << permanent_symmetry_sig(state, *ap);
					}
					else
					{
						aoss << "missing";
					}
					blocking.push_back(aoss.str());
				}
				if (!blocking.empty())
				{
					std::sort(blocking.begin(), blocking.end());
					oss << ":blkg[";
					for (std::size_t i = 0; i < blocking.size(); ++i)
					{
						if (i > 0) oss << ",";
						oss << blocking[i];
					}
					oss << "]";
				}
			}
			return oss.str();
		}

		void mix_spell_effect(
			HashBuilder& hb,
			const manaclub::rules::SpellEffect& eff) noexcept
		{
			hb.mix_u64(static_cast<std::uint64_t>(eff.kind));
			hb.mix_i64(eff.amount);
			hb.mix_i64(eff.power_delta);
			hb.mix_i64(eff.toughness_delta);
			hb.mix_u64(static_cast<std::uint64_t>(eff.target));
			hb.mix_str(eff.token_card_id);
			hb.mix_u64(eff.mana_color.has_value() ? 1ULL : 0ULL);
			if (eff.mana_color.has_value())
			{
				hb.mix_u64(static_cast<std::uint64_t>(*eff.mana_color));
			}
			hb.mix_u64(eff.use_x ? 1ULL : 0ULL);
			hb.mix_u64(eff.enters_tapped ? 1ULL : 0ULL);
			hb.mix_u64(eff.haste ? 1ULL : 0ULL);
			hb.mix_u64(eff.sacrifice_at_end_step ? 1ULL : 0ULL);
			hb.mix_u64(eff.grants_keywords.bits);
		}

		void mix_source_permanent(
			HashBuilder& hb,
			const manaclub::rules::MatchState& state,
			int perm_id)
		{
			if (perm_id <= 0)
			{
				hb.mix_str("none");
				return;
			}
			if (const manaclub::rules::Permanent* perm =
					manaclub::rules::find_permanent(state, perm_id))
			{
				hb.mix_str(permanent_sig(state, *perm, true));
			}
			else
			{
				hb.mix_str("missing");
			}
		}

		std::string target_sig(
			const manaclub::rules::MatchState& state,
			const manaclub::rules::Target& t,
			int controller_hint = -1,
			int depth = 0)
		{
			constexpr int k_max_target_sig_depth = 8;
			if (t.kind == manaclub::rules::TargetKind::none) return "none";
			if (t.kind == manaclub::rules::TargetKind::player) return "p" + std::to_string(t.id);
			if (t.kind == manaclub::rules::TargetKind::permanent)
			{
				if (const manaclub::rules::Permanent* p =
						manaclub::rules::find_permanent(state, t.id))
				{
					return "perm:" + permanent_sig(state, *p, true);
				}
				return "perm:missing";
			}
			if (t.kind == manaclub::rules::TargetKind::stack_item)
			{
				if (depth >= k_max_target_sig_depth)
				{
					return "stk:depth_cap";
				}
				for (std::size_t idx = 0; idx < state.stack.size(); ++idx)
				{
					const manaclub::rules::StackItem& si = state.stack[idx];
					if (si.stack_id == t.id)
					{
						return "stk:" + std::to_string(idx) + ":" +
							std::to_string(si.controller) + ":" +
							std::to_string(static_cast<unsigned>(si.kind)) + ":" +
							std::to_string(si.ability_index) + ":" + si.card_id +
							":m" + std::to_string(si.chosen_mode) +
							":x" + std::to_string(si.chosen_x) +
							":fb" + (si.from_flashback ? "1" : "0") +
							":sc" + std::to_string(si.saga_chapter) +
							":tc[" + si.target_card_id + "]" +
							":t1[" + target_sig(state, si.target, si.controller, depth + 1) + "]" +
							":t2[" + target_sig(state, si.secondary_target, si.controller, depth + 1) + "]";
					}
				}
				return "stk:missing";
			}
			if (controller_hint == 0 || controller_hint == 1)
			{
				if (const auto gy_idx =
						manaclub::rules::find_graveyard_target_index(state, controller_hint, t.id))
				{
					const auto& gy = state.players[static_cast<std::size_t>(controller_hint)].graveyard;
					return "gy:" + std::to_string(controller_hint) + ":" + gy[*gy_idx];
				}
			}
			for (int player_idx = 0; player_idx < 2; ++player_idx)
			{
				if (player_idx == controller_hint) continue;
				if (const auto gy_idx =
						manaclub::rules::find_graveyard_target_index(state, player_idx, t.id))
				{
					const auto& gy = state.players[static_cast<std::size_t>(player_idx)].graveyard;
					return "gy:" + std::to_string(player_idx) + ":" + gy[*gy_idx];
				}
			}
			return "gy:missing";
		}

		template <typename PendingT>
		void mix_pending_continuation(
			HashBuilder& hb,
			const manaclub::rules::MatchState& state,
			const PendingT& pending)
		{
			hb.mix_u64(static_cast<std::uint64_t>(pending.after_effects.size()));
			for (const manaclub::rules::SpellEffect& eff : pending.after_effects)
			{
				mix_spell_effect(hb, eff);
			}
			hb.mix_str(target_sig(state, pending.after_target, pending.player));
			hb.mix_str(target_sig(state, pending.after_secondary_target, pending.player));
			mix_source_permanent(hb, state, pending.after_source_permanent_id);
			hb.mix_str(pending.after_source_label);
			hb.mix_str(pending.after_target_card_id);
		}

		StateHash hash_match_state(const manaclub::rules::MatchState& state)
		{
			HashBuilder hb;
			hb.mix_u64(static_cast<std::uint64_t>(state.phase));
			hb.mix_i64(state.active_player);
			hb.mix_i64(state.priority_player);
			hb.mix_i64(state.consecutive_passes);
			hb.mix_i64(state.turn_number);
			hb.mix_i64(state.winner.has_value() ? *state.winner : -2);
			hb.mix_u64(state.is_draw ? 1ULL : 0ULL);
			hb.mix_i64(state.triggers_queued_this_turn);

			for (const manaclub::rules::PlayerState& ps : state.players)
			{
				hb.mix_i64(ps.life);
				hb.mix_i64(ps.lands_played_this_turn);
				hb.mix_u64(ps.lost_by_empty_draw ? 1ULL : 0ULL);
				hb.mix_i64(ps.mana_pool.colorless);
				for (std::size_t c = 0; c < manaclub::rules::mana_color_count; ++c)
				{
					hb.mix_i64(ps.mana_pool.colored[c]);
				}
				// Sort unordered zones (hand/graveyard/exile) for transposition deduplication.
				std::vector<std::string> sorted_hand = ps.hand;
				std::sort(sorted_hand.begin(), sorted_hand.end());
				hb.mix_u64(static_cast<std::uint64_t>(sorted_hand.size()));
				for (const std::string& cid : sorted_hand) hb.mix_str(cid);

				std::vector<std::string> sorted_gy = ps.graveyard;
				std::sort(sorted_gy.begin(), sorted_gy.end());
				hb.mix_u64(static_cast<std::uint64_t>(sorted_gy.size()));
				for (const std::string& cid : sorted_gy) hb.mix_str(cid);

				std::vector<std::string> sorted_ex = ps.exile;
				std::sort(sorted_ex.begin(), sorted_ex.end());
				hb.mix_u64(static_cast<std::uint64_t>(sorted_ex.size()));
				for (const std::string& cid : sorted_ex) hb.mix_str(cid);

				// Preserve exact library order!
				hb.mix_u64(static_cast<std::uint64_t>(ps.library.size()));
				for (const std::string& cid : ps.library) hb.mix_str(cid);
			}

			std::vector<std::string> bf_sigs;
			bf_sigs.reserve(state.battlefield.size());
			for (const manaclub::rules::Permanent& p : state.battlefield)
			{
				bf_sigs.push_back(permanent_sig(state, p, true));
			}
			std::sort(bf_sigs.begin(), bf_sigs.end());
			hb.mix_u64(static_cast<std::uint64_t>(bf_sigs.size()));
			for (const std::string& s : bf_sigs) hb.mix_str(s);

			hb.mix_u64(static_cast<std::uint64_t>(state.stack.size()));
			for (const manaclub::rules::StackItem& si : state.stack)
			{
				hb.mix_u64(static_cast<std::uint64_t>(si.kind));
				hb.mix_i64(si.controller);
				hb.mix_str(si.card_id);
				hb.mix_u64(static_cast<std::uint64_t>(si.trigger_event));
				mix_spell_effect(hb, si.trigger_effect);
				mix_source_permanent(hb, state, si.source_permanent_id);
				hb.mix_i64(si.ability_index);
				hb.mix_str(si.target_card_id);
				hb.mix_u64(static_cast<std::uint64_t>(si.extra_effects.size()));
				for (const manaclub::rules::SpellEffect& eff : si.extra_effects)
				{
					mix_spell_effect(hb, eff);
				}
				hb.mix_str(target_sig(state, si.target, si.controller));
				hb.mix_str(target_sig(state, si.secondary_target, si.controller));
				hb.mix_i64(si.chosen_x);
				hb.mix_i64(si.chosen_mode);
				hb.mix_u64(si.from_flashback ? 1ULL : 0ULL);
				hb.mix_i64(si.saga_chapter);
			}

			hb.mix_u64(static_cast<std::uint64_t>(state.pending_triggers.size()));
			for (const manaclub::rules::PendingTrigger& pt : state.pending_triggers)
			{
				hb.mix_i64(pt.controller);
				hb.mix_str(pt.source_card_id);
				mix_source_permanent(hb, state, pt.source_permanent_id);
				hb.mix_u64(static_cast<std::uint64_t>(pt.event));
				mix_spell_effect(hb, pt.effect);
				hb.mix_i64(pt.saga_chapter);
				hb.mix_u64(static_cast<std::uint64_t>(pt.extra_effects.size()));
				for (const manaclub::rules::SpellEffect& eff : pt.extra_effects)
				{
					mix_spell_effect(hb, eff);
				}
			}

			hb.mix_u64(state.has_pending_choice() ? 1ULL : 0ULL);
			if (const auto* scry = state.pending_scry())
			{
				hb.mix_u64(1ULL); hb.mix_i64(scry->player);
				hb.mix_u64(static_cast<std::uint64_t>(scry->cards.size()));
				for (const std::string& cid : scry->cards) hb.mix_str(cid);
				mix_pending_continuation(hb, state, *scry);
			}
			else if (const auto* disc = state.pending_discard())
			{
				hb.mix_u64(2ULL); hb.mix_i64(disc->player); hb.mix_i64(disc->remaining);
				mix_pending_continuation(hb, state, *disc);
			}
			else if (const auto* sac = state.pending_sacrifice())
			{
				hb.mix_u64(3ULL); hb.mix_i64(sac->player); hb.mix_i64(sac->remaining);
				mix_pending_continuation(hb, state, *sac);
			}
			else if (const auto* lf = state.pending_land_fetch())
			{
				hb.mix_u64(4ULL); hb.mix_i64(lf->player);
				hb.mix_u64(static_cast<std::uint64_t>(lf->available_colors.size()));
				for (const auto col : lf->available_colors) hb.mix_u64(static_cast<std::uint64_t>(col));
				mix_pending_continuation(hb, state, *lf);
			}
			else if (const auto* tt = state.pending_trigger_target())
			{
				hb.mix_u64(5ULL); hb.mix_i64(tt->player); hb.mix_u64(static_cast<std::uint64_t>(tt->trigger_index));
			}

			hb.mix_u64(state.combat.attackers_declared ? 1ULL : 0ULL);
			hb.mix_u64(state.combat.blockers_declared ? 1ULL : 0ULL);
			hb.mix_u64(state.combat.blocker_order_declared ? 1ULL : 0ULL);
			hb.mix_u64(state.combat.prevent_combat_damage ? 1ULL : 0ULL);
			auto mix_sorted_perm_ids = [&](const std::vector<int>& perm_ids)
			{
				std::vector<std::string> perm_sigs;
				perm_sigs.reserve(perm_ids.size());
				for (const int perm_id : perm_ids)
				{
					if (const auto* perm = manaclub::rules::find_permanent(state, perm_id))
					{
						perm_sigs.push_back(permanent_sig(state, *perm, true));
					}
					else
					{
						perm_sigs.push_back("missing");
					}
				}
				std::sort(perm_sigs.begin(), perm_sigs.end());
				hb.mix_u64(static_cast<std::uint64_t>(perm_sigs.size()));
				for (const std::string& sig : perm_sigs) hb.mix_str(sig);
			};
			mix_sorted_perm_ids(state.combat.attackers);
			mix_sorted_perm_ids(state.combat.blocked_attackers);
			mix_sorted_perm_ids(state.combat.dealt_first_strike);
			mix_sorted_perm_ids(state.combat.unordered_attackers);

			std::vector<int> blk_atk_ids;
			std::vector<std::vector<int>> blk_groups;
			for (const auto& ba : state.combat.blocks)
			{
				const auto it = std::find(blk_atk_ids.begin(), blk_atk_ids.end(), ba.attacker_id);
				if (it == blk_atk_ids.end())
				{
					blk_atk_ids.push_back(ba.attacker_id);
					blk_groups.push_back({ ba.blocker_id });
				}
				else
				{
					blk_groups[static_cast<std::size_t>(it - blk_atk_ids.begin())].push_back(ba.blocker_id);
				}
			}
			std::vector<std::string> blk_group_sigs;
			blk_group_sigs.reserve(blk_groups.size());
			for (std::size_t gi = 0; gi < blk_groups.size(); ++gi)
			{
				const auto* ap = manaclub::rules::find_permanent(state, blk_atk_ids[gi]);
				std::string gsig = (ap ? permanent_sig(state, *ap, true) : "missing") + "<-[";
				for (std::size_t bi = 0; bi < blk_groups[gi].size(); ++bi)
				{
					if (bi > 0) gsig += ",";
					const auto* bp = manaclub::rules::find_permanent(state, blk_groups[gi][bi]);
					gsig += bp ? permanent_sig(state, *bp, true) : "missing";
				}
				gsig += "]";
				blk_group_sigs.push_back(std::move(gsig));
			}
			std::sort(blk_group_sigs.begin(), blk_group_sigs.end());
			hb.mix_u64(static_cast<std::uint64_t>(blk_group_sigs.size()));
			for (const std::string& s : blk_group_sigs) hb.mix_str(s);

			return hb.finish();
		}

		bool is_puzzle_win(
			const manaclub::rules::MatchState& state,
			const manaclub::world::PuzzleDef& puzzle) noexcept
		{
			if (puzzle.goal == manaclub::rules::PuzzleGoal::survive)
			{
				if (manaclub::rules::match_over(state))
				{
					return state.winner.has_value() && *state.winner == 0;
				}
				return state.turn_number > puzzle.turn_limit &&
					state.players[0].life > 0;
			}
			return manaclub::rules::match_over(state) &&
				state.winner.has_value() &&
				*state.winner == 0 &&
				state.turn_number <= puzzle.turn_limit;
		}

		bool is_puzzle_dead_end(
			const manaclub::rules::MatchState& state,
			const manaclub::world::PuzzleDef& puzzle) noexcept
		{
			if (is_puzzle_win(state, puzzle))
			{
				return false;
			}
			if (manaclub::rules::match_over(state))
			{
				return true;
			}
			if (state.turn_number > puzzle.turn_limit)
			{
				return true;
			}
			return false;
		}

		bool advance_opponent_and_forced(
			manaclub::rules::MatchState& state,
			const manaclub::rules::CardCatalog& catalog,
			const manaclub::world::PuzzleDef& puzzle)
		{
			for (int step = 0; step < k_max_puzzle_opp_steps; ++step)
			{
				if (is_puzzle_win(state, puzzle) || is_puzzle_dead_end(state, puzzle))
				{
					return true;
				}
				const int actor = resolve_actor(state);
				if (actor == 0)
				{
					return true;
				}
				const manaclub::rules::AiDecision dec =
					manaclub::rules::choose_ai_action(state, catalog, 1, puzzle.opponent_ai_tier);
				if (!manaclub::rules::apply_ai_decision(state, catalog, 1, dec))
				{
					return false;
				}
			}
			return false;
		}

		std::string format_target_label(
			const manaclub::rules::MatchState& state,
			const manaclub::rules::Target& t)
		{
			if (t.kind == manaclub::rules::TargetKind::none) return "";
			if (t.kind == manaclub::rules::TargetKind::player) return "p" + std::to_string(t.id);
			if (t.kind == manaclub::rules::TargetKind::permanent)
			{
				if (const auto* p = manaclub::rules::find_permanent(state, t.id))
				{
					return p->card_id + "#" + std::to_string(t.id);
				}
				return "perm#" + std::to_string(t.id);
			}
			if (t.kind == manaclub::rules::TargetKind::stack_item)
			{
				for (const auto& si : state.stack)
				{
					if (si.stack_id == t.id)
					{
						return "stack(" + si.card_id + ")";
					}
				}
				return "stack#" + std::to_string(t.id);
			}
			if (const auto gy_idx = manaclub::rules::find_graveyard_target_index(state, 0, t.id))
			{
				return "gy(" + state.players[0].graveyard[*gy_idx] + ")";
			}
			return "gy#" + std::to_string(t.id);
		}

		std::string format_puzzle_action_label(
			const manaclub::rules::MatchState& state,
			const manaclub::rules::AiDecision& d)
		{
			switch (d.kind)
			{
			case manaclub::rules::AiActionKind::pass:
				return "pass";
			case manaclub::rules::AiActionKind::play_land:
				return "play " + (d.hand_index < state.players[0].hand.size()
					? state.players[0].hand[d.hand_index]
					: std::string("land"));
			case manaclub::rules::AiActionKind::cast_spell:
			case manaclub::rules::AiActionKind::cast_flashback:
			{
				const bool fb = (d.kind == manaclub::rules::AiActionKind::cast_flashback);
				const std::string cid = fb
					? (d.graveyard_index < state.players[0].graveyard.size() ? state.players[0].graveyard[d.graveyard_index] : std::string("spell"))
					: (d.hand_index < state.players[0].hand.size() ? state.players[0].hand[d.hand_index] : std::string("spell"));
				std::string out = (fb ? "flashback " : "cast ") + cid;
				if (d.chosen_mode >= 0) out += "[m" + std::to_string(d.chosen_mode) + "]";
				if (d.chosen_x > 0) out += "[X=" + std::to_string(d.chosen_x) + "]";
				if (d.additional_cost_perm_id > 0)
				{
					if (const auto* p = manaclub::rules::find_permanent(state, d.additional_cost_perm_id))
					{
						out += "[sac:" + p->card_id + "]";
					}
				}
				if (d.additional_cost_hand_index.has_value() &&
					*d.additional_cost_hand_index < state.players[0].hand.size())
				{
					out += "[disc:" + state.players[0].hand[*d.additional_cost_hand_index] + "]";
				}
				if (d.target.kind != manaclub::rules::TargetKind::none)
				{
					out += "->" + format_target_label(state, d.target);
				}
				if (d.secondary_target.kind != manaclub::rules::TargetKind::none)
				{
					out += "," + format_target_label(state, d.secondary_target);
				}
				return out;
			}
			case manaclub::rules::AiActionKind::cycle_card:
				return "cycle " + (d.hand_index < state.players[0].hand.size()
					? state.players[0].hand[d.hand_index]
					: std::string("card"));
			case manaclub::rules::AiActionKind::activate_equip:
			{
				const auto* eq = manaclub::rules::find_permanent(state, d.perm_id);
				return "equip " + (eq ? eq->card_id : std::string("eq")) +
					"->" + format_target_label(state, d.target);
			}
			case manaclub::rules::AiActionKind::activate_ability:
			{
				const auto* perm = manaclub::rules::find_permanent(state, d.perm_id);
				std::string out = "activate " + (perm ? perm->card_id : std::string("perm")) +
					"[" + std::to_string(d.ability_index) + "]";
				if (d.target.kind != manaclub::rules::TargetKind::none)
				{
					out += "->" + format_target_label(state, d.target);
				}
				return out;
			}
			case manaclub::rules::AiActionKind::declare_attackers:
			{
				std::string out = "attack[";
				for (std::size_t i = 0; i < d.attackers.size(); ++i)
				{
					if (i > 0) out += ",";
					if (const auto* p = manaclub::rules::find_permanent(state, d.attackers[i]))
					{
						out += p->card_id;
					}
					else
					{
						out += std::to_string(d.attackers[i]);
					}
				}
				return out + "]";
			}
			case manaclub::rules::AiActionKind::declare_blockers:
			{
				std::string out = "block[";
				for (std::size_t i = 0; i < d.blocks.size(); ++i)
				{
					if (i > 0) out += ",";
					const auto* bp = manaclub::rules::find_permanent(state, d.blocks[i].blocker_id);
					const auto* ap = manaclub::rules::find_permanent(state, d.blocks[i].attacker_id);
					out += (bp ? bp->card_id : std::to_string(d.blocks[i].blocker_id)) + "->" +
						(ap ? ap->card_id : std::to_string(d.blocks[i].attacker_id));
				}
				return out + "]";
			}
			case manaclub::rules::AiActionKind::order_blockers:
				return "order_blockers";
			case manaclub::rules::AiActionKind::choose_trigger_target:
				return "trigger->" + format_target_label(state, d.target);
			case manaclub::rules::AiActionKind::scry_choice:
				return d.scry_put_on_bottom ? "scry_bottom" : "scry_keep";
			case manaclub::rules::AiActionKind::forced_discard:
			case manaclub::rules::AiActionKind::discard_card:
				return "discard " + (d.hand_index < state.players[0].hand.size()
					? state.players[0].hand[d.hand_index]
					: std::string("card"));
			case manaclub::rules::AiActionKind::forced_sacrifice:
			{
				const auto* perm = manaclub::rules::find_permanent(state, d.perm_id);
				return "sacrifice " + (perm ? perm->card_id : std::to_string(d.perm_id));
			}
			case manaclub::rules::AiActionKind::land_fetch:
				return std::string("fetch ") + manaclub::rules::to_char(d.land_fetch_color);
			case manaclub::rules::AiActionKind::mulligan:
				return "mulligan";
			case manaclub::rules::AiActionKind::keep:
				return "keep";
			case manaclub::rules::AiActionKind::bottom_card:
				return "bottom";
			}
			return "pass";
		}

		bool is_auto_tappable_mana_ability(
			const manaclub::rules::CardDef& def,
			const manaclub::rules::ActivatedAbilityDef& ab)
		{
			if (def.type != manaclub::rules::CardType::land ||
				!manaclub::rules::is_pure_mana_ability(ab) ||
				ab.sacrifice_self ||
				!ab.tap ||
				!ab.mana_cost.empty() ||
				ab.charge_cost != 0 ||
				ab.once_per_turn)
			{
				return false;
			}
			const auto effs = manaclub::rules::resolved_effects(ab.effect, ab.effects);
			if (effs.size() != 1)
			{
				return false;
			}
			const manaclub::rules::SpellEffect& eff = effs[0];
			if (eff.kind != manaclub::rules::EffectKind::add_mana ||
				eff.amount != 1 ||
				eff.use_x ||
				!eff.mana_color.has_value())
			{
				return false;
			}
			return manaclub::rules::card_produces_color(def, *eff.mana_color);
		}

		bool effects_require_any_target(
			const manaclub::rules::SpellEffect& single,
			const std::vector<manaclub::rules::SpellEffect>& multi) noexcept
		{
			const auto resolved = manaclub::rules::resolved_effects(single, multi);
			for (const manaclub::rules::SpellEffect& eff : resolved)
			{
				if (manaclub::rules::effect_requires_target(eff))
				{
					return true;
				}
			}
			return false;
		}

		std::vector<int> build_x_candidates(int max_x)
		{
			std::vector<int> xs;
			if (max_x <= 0)
			{
				xs.push_back(0);
				return xs;
			}
			std::set<int> uniq;
			if (max_x <= 5)
			{
				for (int x = max_x; x >= 1; --x)
				{
					if (uniq.insert(x).second) xs.push_back(x);
				}
			}
			else
			{
				for (const int x : { max_x, max_x - 1, max_x - 2, max_x / 2, 1 })
				{
					if (x >= 1 && x <= max_x && uniq.insert(x).second)
					{
						xs.push_back(x);
					}
				}
			}
			return xs;
		}

		std::vector<manaclub::rules::AiDecision> enumerate_player_actions(
			const manaclub::rules::MatchState& state,
			const manaclub::rules::CardCatalog& catalog,
			manaclub::rules::MatchState& scratch)
		{
			std::vector<manaclub::rules::AiDecision> actions;

			auto push_if_legal = [&](manaclub::rules::AiDecision dec)
			{
				manaclub::rules::copy_for_sim(state, scratch);
				scratch.record_commands = false;
				if (manaclub::rules::apply_ai_decision(scratch, catalog, 0, dec))
				{
					actions.push_back(std::move(dec));
				}
			};

			// 1. Forced choices take priority over everything else.
			if (manaclub::rules::needs_scry_choice(state))
			{
				manaclub::rules::AiDecision keep_d;
				keep_d.kind = manaclub::rules::AiActionKind::scry_choice;
				keep_d.scry_put_on_bottom = false;
				actions.push_back(keep_d);

				manaclub::rules::AiDecision bot_d;
				bot_d.kind = manaclub::rules::AiActionKind::scry_choice;
				bot_d.scry_put_on_bottom = true;
				actions.push_back(bot_d);
				return actions;
			}
			if (manaclub::rules::needs_forced_discard(state))
			{
				std::set<std::string> seen;
				for (std::size_t i = 0; i < state.players[0].hand.size(); ++i)
				{
					if (seen.insert(state.players[0].hand[i]).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::forced_discard;
						d.hand_index = i;
						push_if_legal(std::move(d));
					}
				}
				return actions;
			}
			if (manaclub::rules::needs_forced_sacrifice(state, catalog))
			{
				std::set<std::string> seen;
				for (const auto& perm : state.battlefield)
				{
					if (perm.controller != 0) continue;
					const auto* def = catalog.find(perm.card_id);
					if (def == nullptr || def->type != manaclub::rules::CardType::creature) continue;
					if (seen.insert(permanent_sig(state, perm, true)).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::forced_sacrifice;
						d.perm_id = perm.instance_id;
						push_if_legal(std::move(d));
					}
				}
				return actions;
			}
			if (manaclub::rules::needs_land_fetch(state))
			{
				std::set<manaclub::rules::ManaColor> seen;
				for (const auto col : state.pending_land_fetch()->available_colors)
				{
					if (seen.insert(col).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::land_fetch;
						d.land_fetch_color = col;
						push_if_legal(std::move(d));
					}
				}
				return actions;
			}
			if (manaclub::rules::needs_trigger_target(state))
			{
				const auto targets = manaclub::rules::legal_targets_for_pending_trigger(
					state, catalog, state.pending_triggers.front());
				if (targets.empty())
				{
					manaclub::rules::AiDecision d;
					d.kind = manaclub::rules::AiActionKind::choose_trigger_target;
					push_if_legal(std::move(d));
				}
				else
				{
					std::set<std::string> seen;
					for (const auto& t : targets)
					{
						if (seen.insert(target_sig(state, t, 0)).second)
						{
							manaclub::rules::AiDecision d;
							d.kind = manaclub::rules::AiActionKind::choose_trigger_target;
							d.target = t;
							push_if_legal(std::move(d));
						}
					}
				}
				return actions;
			}
			if (manaclub::rules::needs_cleanup_discard(state))
			{
				std::set<std::string> seen;
				for (std::size_t i = 0; i < state.players[0].hand.size(); ++i)
				{
					if (seen.insert(state.players[0].hand[i]).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::discard_card;
						d.hand_index = i;
						push_if_legal(std::move(d));
					}
				}
				return actions;
			}
			if (manaclub::rules::needs_blocker_order(state))
			{
				constexpr std::size_t k_max_blocker_order_actions = 48;
				const bool can_dedup_sym =
					state.stack.empty() && state.pending_triggers.empty();

				struct BlockGroup
				{
					int attacker_id = 0;
					bool unordered = false;
					std::vector<int> blocker_ids;
				};
				std::vector<BlockGroup> groups;
				for (const auto& ba : state.combat.blocks)
				{
					auto git = std::find_if(
						groups.begin(),
						groups.end(),
						[&](const BlockGroup& g) { return g.attacker_id == ba.attacker_id; });
					if (git == groups.end())
					{
						BlockGroup g;
						g.attacker_id = ba.attacker_id;
						g.unordered = contains_perm_id(state.combat.unordered_attackers, ba.attacker_id);
						g.blocker_ids.push_back(ba.blocker_id);
						groups.push_back(std::move(g));
					}
					else
					{
						git->blocker_ids.push_back(ba.blocker_id);
					}
				}

				auto build_order_key = [&](const std::vector<manaclub::rules::BlockAssignment>& blocks)
				{
					std::vector<int> g_atks;
					std::vector<std::string> gkeys;
					for (const auto& ba : blocks)
					{
						const auto it = std::find(g_atks.begin(), g_atks.end(), ba.attacker_id);
						const auto* bp = manaclub::rules::find_permanent(state, ba.blocker_id);
						const std::string bsig = can_dedup_sym
							? (bp ? permanent_symmetry_sig(state, *bp) : "missing")
							: std::to_string(ba.blocker_id);
						if (it == g_atks.end())
						{
							g_atks.push_back(ba.attacker_id);
							const auto* ap = manaclub::rules::find_permanent(state, ba.attacker_id);
							const std::string asig = can_dedup_sym
								? (ap ? permanent_symmetry_sig(state, *ap) : "missing")
								: std::to_string(ba.attacker_id);
							gkeys.push_back(asig + "<-[" + bsig);
						}
						else
						{
							gkeys[static_cast<std::size_t>(it - g_atks.begin())] += "," + bsig;
						}
					}
					for (std::string& gk : gkeys) gk += "]";
					std::sort(gkeys.begin(), gkeys.end());
					return gkeys;
				};

				std::set<std::vector<std::string>> seen_orders;
				auto add_order = [&](std::vector<manaclub::rules::BlockAssignment> ordered)
				{
					if (actions.size() >= k_max_blocker_order_actions) return;
					std::vector<std::string> key = build_order_key(ordered);
					if (!seen_orders.insert(std::move(key)).second) return;
					manaclub::rules::AiDecision dec;
					dec.kind = manaclub::rules::AiActionKind::order_blockers;
					dec.blocks = std::move(ordered);
					push_if_legal(std::move(dec));
				};

				// Try the master AI order first, then enumerate distinct permutations.
				const auto master_ord = manaclub::rules::choose_ai_action(
					state, catalog, 0, manaclub::rules::AiDifficulty::master);
				if (master_ord.kind == manaclub::rules::AiActionKind::order_blockers)
				{
					add_order(master_ord.blocks);
				}

				std::vector<std::vector<std::vector<int>>> group_perms(groups.size());
				for (std::size_t gi = 0; gi < groups.size(); ++gi)
				{
					const BlockGroup& g = groups[gi];
					if (!g.unordered || g.blocker_ids.size() < 2)
					{
						group_perms[gi].push_back(g.blocker_ids);
						continue;
					}
					std::vector<std::pair<std::string, int>> items;
					items.reserve(g.blocker_ids.size());
					for (const int bid : g.blocker_ids)
					{
						const auto* bp = manaclub::rules::find_permanent(state, bid);
						std::string sig = can_dedup_sym
							? (bp ? permanent_symmetry_sig(state, *bp) : "missing")
							: std::to_string(bid);
						items.emplace_back(std::move(sig), bid);
					}
					std::sort(items.begin(), items.end());
					std::vector<bool> used(items.size(), false);
					std::vector<int> cur;
					cur.reserve(items.size());
					std::function<void()> permute = [&]()
					{
						if (group_perms[gi].size() >= k_max_blocker_order_actions) return;
						if (cur.size() == items.size())
						{
							group_perms[gi].push_back(cur);
							return;
						}
						for (std::size_t idx = 0; idx < items.size(); ++idx)
						{
							if (used[idx]) continue;
							if (idx > 0 && !used[idx - 1] && items[idx].first == items[idx - 1].first)
							{
								continue;
							}
							used[idx] = true;
							cur.push_back(items[idx].second);
							permute();
							cur.pop_back();
							used[idx] = false;
							if (group_perms[gi].size() >= k_max_blocker_order_actions) return;
						}
					};
					permute();
				}

				std::vector<manaclub::rules::BlockAssignment> assembled;
				assembled.reserve(state.combat.blocks.size());
				std::function<void(std::size_t)> combine = [&](std::size_t gi)
				{
					if (actions.size() >= k_max_blocker_order_actions) return;
					if (gi == groups.size())
					{
						add_order(assembled);
						return;
					}
					const std::size_t saved_size = assembled.size();
					for (const std::vector<int>& perm : group_perms[gi])
					{
						for (const int bid : perm)
						{
							assembled.push_back(manaclub::rules::BlockAssignment{ bid, groups[gi].attacker_id });
						}
						combine(gi + 1);
						assembled.resize(saved_size);
						if (actions.size() >= k_max_blocker_order_actions) return;
					}
				};
				combine(0);
				return actions;
			}

			// 2. Declare attackers (smart pruned subsets + empty + all-in).
			if (manaclub::rules::needs_attacker_declaration(state))
			{
				struct AtkCand
				{
					int id = 0;
					int damage_potential = 0;
					bool evasive = false;
					bool has_attack_trigger = false;
				};
				std::vector<AtkCand> cands;
				for (const auto& perm : state.battlefield)
				{
					if (!manaclub::rules::can_attack(state, perm, catalog)) continue;
					const auto es = manaclub::rules::effective_stats(state, perm, catalog);
					const auto* def = catalog.find(perm.card_id);
					const int mult = es.keywords.has(manaclub::rules::Keyword::double_strike) ? 2 : 1;
					bool atk_trig = false;
					if (def != nullptr)
					{
						for (const auto& tr : def->triggers)
						{
							if (tr.event == manaclub::rules::TriggerEvent::when_attacks ||
								tr.event == manaclub::rules::TriggerEvent::when_deals_combat_damage)
							{
								atk_trig = true;
								break;
							}
						}
					}
					const bool evasive =
						es.keywords.has(manaclub::rules::Keyword::flying) ||
						es.keywords.has(manaclub::rules::Keyword::menace) ||
						es.keywords.has(manaclub::rules::Keyword::trample);
					cands.push_back(AtkCand{ perm.instance_id, std::max(0, es.power) * mult, evasive, atk_trig });
				}

				std::set<std::vector<int>> seen_sets;
				auto add_set = [&](std::vector<int> ids)
				{
					std::sort(ids.begin(), ids.end());
					if (seen_sets.insert(ids).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::declare_attackers;
						d.attackers = std::move(ids);
						actions.push_back(std::move(d));
					}
				};

				std::vector<int> all_ids;
				std::vector<int> pos_ids;
				std::vector<int> evasive_ids;
				for (const AtkCand& c : cands)
				{
					all_ids.push_back(c.id);
					if (c.damage_potential > 0 || c.has_attack_trigger) pos_ids.push_back(c.id);
					if (c.evasive && (c.damage_potential > 0 || c.has_attack_trigger)) evasive_ids.push_back(c.id);
				}
				add_set(all_ids);
				add_set({});
				if (!pos_ids.empty()) add_set(pos_ids);
				if (!evasive_ids.empty()) add_set(evasive_ids);

				if (cands.size() <= 4)
				{
					// Exact power set up to 16 subsets for small boards.
					const std::size_t masks = std::size_t{ 1 } << cands.size();
					for (std::size_t mask = 0; mask < masks; ++mask)
					{
						std::vector<int> sub;
						for (std::size_t b = 0; b < cands.size(); ++b)
						{
							if ((mask & (std::size_t{ 1 } << b)) != 0) sub.push_back(cands[b].id);
						}
						add_set(std::move(sub));
					}
				}
				else
				{
					std::sort(
						cands.begin(),
						cands.end(),
						[](const AtkCand& a, const AtkCand& b)
						{
							if (a.damage_potential != b.damage_potential) return a.damage_potential > b.damage_potential;
							return a.id < b.id;
						});
					std::vector<int> prefix;
					for (std::size_t i = 0; i < std::min<std::size_t>(4, cands.size()); ++i)
					{
						prefix.push_back(cands[i].id);
						add_set(prefix);
					}
					for (std::size_t i = 0; i < std::min<std::size_t>(6, cands.size()); ++i)
					{
						add_set({ cands[i].id });
						std::vector<int> drop_one;
						for (std::size_t j = 0; j < cands.size(); ++j)
						{
							if (j != i) drop_one.push_back(cands[j].id);
						}
						add_set(std::move(drop_one));
					}
				}
				return actions;
			}

			// 3. Declare blockers (empty, master AI, singles/pairs, and bounded multi-blocker DFS).
			if (manaclub::rules::needs_blocker_declaration(state))
			{
				constexpr std::size_t k_max_blocker_assignments = 128;
				constexpr std::size_t k_max_small_board_attackers = 4;
				constexpr std::size_t k_max_small_board_blockers = 4;
				constexpr std::size_t k_max_large_board_pairs_per_atk = 16;

				const bool can_dedup_sym =
					state.stack.empty() && state.pending_triggers.empty();

				struct AtkInfo
				{
					int id = 0;
					bool menace = false;
				};
				struct BlkInfo
				{
					int id = 0;
					std::uint64_t can_block_mask = 0;
					std::string sym_sig;
					bool same_as_prev = false;
				};

				std::vector<AtkInfo> atks;
				atks.reserve(state.combat.attackers.size());
				for (const int atk_id : state.combat.attackers)
				{
					const auto* atk = manaclub::rules::find_permanent(state, atk_id);
					if (atk == nullptr) continue;
					const auto atk_es = manaclub::rules::effective_stats(state, *atk, catalog);
					atks.push_back(AtkInfo{
						atk_id,
						atk_es.keywords.has(manaclub::rules::Keyword::menace)
					});
				}

				std::vector<BlkInfo> blks;
				for (const auto& perm : state.battlefield)
				{
					if (perm.controller != 0 || perm.tapped) continue;
					std::uint64_t mask = 0;
					bool blocks_any = false;
					for (std::size_t ai = 0; ai < atks.size(); ++ai)
					{
						const auto* atk = manaclub::rules::find_permanent(state, atks[ai].id);
						if (atk != nullptr && manaclub::rules::can_block(state, perm, *atk, catalog))
						{
							blocks_any = true;
							if (ai < 64)
							{
								mask |= (std::uint64_t{ 1 } << ai);
							}
						}
					}
					if (!blocks_any) continue;
					BlkInfo binfo;
					binfo.id = perm.instance_id;
					binfo.can_block_mask = mask;
					binfo.sym_sig = can_dedup_sym
						? permanent_symmetry_sig(state, perm)
						: std::to_string(perm.instance_id);
					blks.push_back(std::move(binfo));
				}

				std::sort(
					blks.begin(),
					blks.end(),
					[](const BlkInfo& lhs, const BlkInfo& rhs)
					{
						if (lhs.sym_sig != rhs.sym_sig) return lhs.sym_sig < rhs.sym_sig;
						if (lhs.can_block_mask != rhs.can_block_mask) return lhs.can_block_mask < rhs.can_block_mask;
						return lhs.id < rhs.id;
					});
				for (std::size_t bi = 1; bi < blks.size(); ++bi)
				{
					blks[bi].same_as_prev =
						can_dedup_sym &&
						blks[bi].sym_sig == blks[bi - 1].sym_sig &&
						blks[bi].can_block_mask == blks[bi - 1].can_block_mask;
				}

				auto build_block_key = [&](const std::vector<manaclub::rules::BlockAssignment>& blocks)
				{
					if (!can_dedup_sym)
					{
						std::vector<std::string> key;
						key.reserve(blocks.size());
						for (const auto& ba : blocks)
						{
							key.push_back(std::to_string(ba.blocker_id) + "->" + std::to_string(ba.attacker_id));
						}
						std::sort(key.begin(), key.end());
						return key;
					}
					std::vector<int> grp_atks;
					std::vector<std::vector<std::string>> grp_blks;
					for (const auto& ba : blocks)
					{
						const auto it = std::find(grp_atks.begin(), grp_atks.end(), ba.attacker_id);
						const auto* bp = manaclub::rules::find_permanent(state, ba.blocker_id);
						std::string bsig = bp ? permanent_symmetry_sig(state, *bp) : "missing";
						if (it == grp_atks.end())
						{
							grp_atks.push_back(ba.attacker_id);
							grp_blks.push_back({ std::move(bsig) });
						}
						else
						{
							grp_blks[static_cast<std::size_t>(it - grp_atks.begin())].push_back(std::move(bsig));
						}
					}
					std::vector<std::string> key;
					key.reserve(grp_atks.size());
					for (std::size_t gi = 0; gi < grp_atks.size(); ++gi)
					{
						const auto* ap = manaclub::rules::find_permanent(state, grp_atks[gi]);
						std::string entry = (ap ? permanent_symmetry_sig(state, *ap) : "missing") + "<-[";
						std::sort(grp_blks[gi].begin(), grp_blks[gi].end());
						for (std::size_t bi = 0; bi < grp_blks[gi].size(); ++bi)
						{
							if (bi > 0) entry += ",";
							entry += grp_blks[gi][bi];
						}
						entry += "]";
						key.push_back(std::move(entry));
					}
					std::sort(key.begin(), key.end());
					return key;
				};

				std::set<std::vector<std::string>> seen_blocks;
				auto add_blocks = [&](std::vector<manaclub::rules::BlockAssignment> blocks)
				{
					if (actions.size() >= k_max_blocker_assignments) return;
					std::vector<std::string> key = build_block_key(blocks);
					if (!seen_blocks.insert(std::move(key)).second) return;
					manaclub::rules::AiDecision dec;
					dec.kind = manaclub::rules::AiActionKind::declare_blockers;
					dec.blocks = std::move(blocks);
					push_if_legal(std::move(dec));
				};

				add_blocks({});
				const auto master_blk = manaclub::rules::choose_ai_action(
					state, catalog, 0, manaclub::rules::AiDifficulty::master);
				if (master_blk.kind == manaclub::rules::AiActionKind::declare_blockers)
				{
					add_blocks(master_blk.blocks);
				}

				const bool small_board =
					atks.size() <= k_max_small_board_attackers &&
					blks.size() <= k_max_small_board_blockers;

				// Emit single blocks (non-menace) and distinct 2-blocker pairs (menace and
				// non-menace) before general multi-attacker backtracking.
				for (std::size_t ai = 0; ai < atks.size() && actions.size() < k_max_blocker_assignments; ++ai)
				{
					const AtkInfo& atk_info = atks[ai];
					const auto* atk = manaclub::rules::find_permanent(state, atk_info.id);
					if (atk == nullptr) continue;
					std::vector<std::size_t> legal_blk_indices;
					for (std::size_t bi = 0; bi < blks.size(); ++bi)
					{
						if (ai < 64)
						{
							if ((blks[bi].can_block_mask & (std::uint64_t{ 1 } << ai)) != 0)
							{
								legal_blk_indices.push_back(bi);
							}
						}
						else if (const auto* bp = manaclub::rules::find_permanent(state, blks[bi].id))
						{
							if (manaclub::rules::can_block(state, *bp, *atk, catalog))
							{
								legal_blk_indices.push_back(bi);
							}
						}
					}

					if (!atk_info.menace)
					{
						std::set<std::string> seen_single_sig;
						for (const std::size_t bi : legal_blk_indices)
						{
							if (seen_single_sig.insert(blks[bi].sym_sig).second)
							{
								add_blocks({ { blks[bi].id, atk_info.id } });
							}
						}
					}

					std::set<std::pair<std::string, std::string>> seen_pair_sig;
					std::size_t emitted_pairs = 0;
					for (std::size_t i = 0;
						i < legal_blk_indices.size() &&
						actions.size() < k_max_blocker_assignments &&
						(small_board || emitted_pairs < k_max_large_board_pairs_per_atk);
						++i)
					{
						for (std::size_t j = i + 1;
							j < legal_blk_indices.size() &&
							actions.size() < k_max_blocker_assignments &&
							(small_board || emitted_pairs < k_max_large_board_pairs_per_atk);
							++j)
						{
							const BlkInfo& b0 = blks[legal_blk_indices[i]];
							const BlkInfo& b1 = blks[legal_blk_indices[j]];
							std::pair<std::string, std::string> pkey =
								(b0.sym_sig <= b1.sym_sig)
									? std::make_pair(b0.sym_sig, b1.sym_sig)
									: std::make_pair(b1.sym_sig, b0.sym_sig);
							if (seen_pair_sig.insert(std::move(pkey)).second)
							{
								add_blocks({ { b0.id, atk_info.id }, { b1.id, atk_info.id } });
								++emitted_pairs;
							}
						}
					}
				}

				if (small_board && !atks.empty() && !blks.empty() && actions.size() < k_max_blocker_assignments)
				{
					std::vector<int> chosen_atk(blks.size(), -1);
					std::vector<int> atk_blk_counts(atks.size(), 0);
					std::function<void(std::size_t)> dfs = [&](std::size_t bi)
					{
						if (actions.size() >= k_max_blocker_assignments) return;
						if (bi == blks.size())
						{
							for (std::size_t ai = 0; ai < atks.size(); ++ai)
							{
								if (atks[ai].menace && atk_blk_counts[ai] == 1)
								{
									return;
								}
							}
							std::vector<manaclub::rules::BlockAssignment> assigned;
							assigned.reserve(blks.size());
							for (std::size_t idx = 0; idx < blks.size(); ++idx)
							{
								if (chosen_atk[idx] >= 0)
								{
									assigned.push_back(manaclub::rules::BlockAssignment{
										blks[idx].id,
										atks[static_cast<std::size_t>(chosen_atk[idx])].id
									});
								}
							}
							add_blocks(std::move(assigned));
							return;
						}

						const int start_choice = blks[bi].same_as_prev ? chosen_atk[bi - 1] : -1;
						for (int choice = start_choice; choice < static_cast<int>(atks.size()); ++choice)
						{
							if (choice >= 0 &&
								(blks[bi].can_block_mask & (std::uint64_t{ 1 } << static_cast<std::size_t>(choice))) == 0)
							{
								continue;
							}
							chosen_atk[bi] = choice;
							if (choice >= 0) ++atk_blk_counts[static_cast<std::size_t>(choice)];
							dfs(bi + 1);
							if (choice >= 0) --atk_blk_counts[static_cast<std::size_t>(choice)];
							if (actions.size() >= k_max_blocker_assignments) return;
						}
					};
					dfs(0);
				}

				return actions;
			}

			// 4. Priority actions.
			const auto& p0 = state.players[0];

			// 4a. Play lands (deduplicated by card_id).
			{
				std::set<std::string> seen_lands;
				for (std::size_t i = 0; i < p0.hand.size(); ++i)
				{
					if (!manaclub::rules::can_play_land(state, catalog, 0, i)) continue;
					if (seen_lands.insert(p0.hand[i]).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::play_land;
						d.hand_index = i;
						push_if_legal(std::move(d));
					}
				}
			}

			// Helper for both cast_spell and cast_flashback.
			auto emit_cast_variants = [&](bool is_flashback, std::size_t zone_idx, const std::string& card_id)
			{
				const manaclub::rules::CardDef* def = catalog.find(card_id);
				if (def == nullptr) return;

				struct AddCostOpt
				{
					int perm_id = 0;
					std::optional<std::size_t> hand_idx;
				};
				std::vector<AddCostOpt> add_costs;
				if (def->additional_cost.kind == manaclub::rules::AdditionalCostKind::sacrifice_creature)
				{
					std::set<std::string> seen_sac;
					for (const auto& perm : state.battlefield)
					{
						if (perm.controller != 0) continue;
						const auto* pdef = catalog.find(perm.card_id);
						if (pdef == nullptr || pdef->type != manaclub::rules::CardType::creature) continue;
						if (seen_sac.insert(permanent_sig(state, perm, true)).second)
						{
							add_costs.push_back(AddCostOpt{ perm.instance_id, std::nullopt });
						}
					}
					if (add_costs.empty()) return;
				}
				else if (def->additional_cost.kind == manaclub::rules::AdditionalCostKind::discard_card)
				{
					std::set<std::string> seen_disc;
					for (std::size_t h = 0; h < p0.hand.size(); ++h)
					{
						if (!is_flashback && h == zone_idx) continue;
						if (seen_disc.insert(p0.hand[h]).second)
						{
							add_costs.push_back(AddCostOpt{ 0, h });
						}
					}
					if (add_costs.empty()) return;
				}
				else
				{
					add_costs.push_back(AddCostOpt{});
				}

				const int mode_count = static_cast<int>(def->modal_options.size());
				const int mode_start = mode_count > 0 ? 0 : -1;
				const int mode_end = mode_count > 0 ? mode_count : 0;

				for (int mode = mode_start; mode < mode_end; ++mode)
				{
					std::vector<manaclub::rules::Target> targets;
					bool needs_target = false;
					if (mode >= 0)
					{
						const auto& opt = def->modal_options[static_cast<std::size_t>(mode)];
						targets = manaclub::rules::legal_targets_for_mode(state, catalog, 0, *def, mode);
						needs_target = effects_require_any_target(opt.effect, opt.effects);
					}
					else
					{
						targets = manaclub::rules::legal_targets_for_card(state, catalog, 0, *def);
						needs_target = def->is_aura || effects_require_any_target(def->effect, def->effects);
					}
					if (targets.empty())
					{
						if (needs_target) continue;
						targets.push_back(manaclub::rules::Target{});
					}

					std::set<std::string> seen_prim;
					for (const auto& prim : targets)
					{
						if (!seen_prim.insert(target_sig(state, prim, 0)).second) continue;

						std::vector<manaclub::rules::Target> secondaries;
						if (mode >= 0)
						{
							if (manaclub::rules::mode_requires_secondary_target(*def, mode))
							{
								secondaries = manaclub::rules::legal_secondary_targets_for_mode(
									state, catalog, 0, *def, mode, prim);
								if (secondaries.empty()) continue;
							}
							else
							{
								secondaries.push_back(manaclub::rules::Target{});
							}
						}
						else if (manaclub::rules::spell_requires_secondary_target(*def))
						{
							secondaries = manaclub::rules::legal_secondary_targets_for_card(
								state, catalog, 0, *def, prim);
							if (secondaries.empty()) continue;
						}
						else
						{
							secondaries.push_back(manaclub::rules::Target{});
						}

						std::set<std::string> seen_sec;
						for (const auto& sec : secondaries)
						{
							if (!seen_sec.insert(target_sig(state, sec, 0)).second) continue;

							const std::vector<int> xs = def->has_x_cost
								? build_x_candidates(manaclub::rules::max_affordable_x(
									state, catalog, 0, zone_idx, prim, is_flashback, sec))
								: std::vector<int>{ 0 };

							for (const int x_val : xs)
							{
								for (const AddCostOpt& ac : add_costs)
								{
									manaclub::rules::AiDecision d;
									d.kind = is_flashback
										? manaclub::rules::AiActionKind::cast_flashback
										: manaclub::rules::AiActionKind::cast_spell;
									if (is_flashback) d.graveyard_index = zone_idx;
									else d.hand_index = zone_idx;
									d.chosen_mode = mode;
									d.chosen_x = x_val;
									d.target = prim;
									d.secondary_target = sec;
									d.additional_cost_perm_id = ac.perm_id;
									d.additional_cost_hand_index = ac.hand_idx;
									push_if_legal(std::move(d));
								}
							}
						}
					}
				}
			};

			// 4b. Cast spells from hand.
			{
				std::set<std::string> seen_cast;
				for (std::size_t i = 0; i < p0.hand.size(); ++i)
				{
					if (!manaclub::rules::can_cast_card(state, catalog, 0, i)) continue;
					if (seen_cast.insert(p0.hand[i]).second)
					{
						emit_cast_variants(false, i, p0.hand[i]);
					}
				}
			}

			// 4c. Cast flashback from graveyard.
			{
				std::set<std::string> seen_fb;
				for (std::size_t i = 0; i < p0.graveyard.size(); ++i)
				{
					if (!manaclub::rules::can_cast_flashback(state, catalog, 0, i)) continue;
					if (seen_fb.insert(p0.graveyard[i]).second)
					{
						emit_cast_variants(true, i, p0.graveyard[i]);
					}
				}
			}

			// 4d. Activate Equip.
			{
				std::set<std::string> seen_equip;
				for (const auto& eq : state.battlefield)
				{
					if (eq.controller != 0) continue;
					const auto* eq_def = catalog.find(eq.card_id);
					if (eq_def == nullptr || !eq_def->is_equipment) continue;
					for (const auto& host : state.battlefield)
					{
						if (host.controller != 0 || eq.attached_to == host.instance_id) continue;
						if (!manaclub::rules::can_activate_equip(state, catalog, 0, eq.instance_id, host.instance_id))
						{
							continue;
						}
						const std::string key =
							permanent_sig(state, eq, true) + "->" + permanent_sig(state, host, true);
						if (seen_equip.insert(key).second)
						{
							manaclub::rules::AiDecision d;
							d.kind = manaclub::rules::AiActionKind::activate_equip;
							d.perm_id = eq.instance_id;
							d.target = manaclub::rules::Target{ manaclub::rules::TargetKind::permanent, host.instance_id };
							push_if_legal(std::move(d));
						}
					}
				}
			}

			// 4e. Activate abilities (skip only land tap mana abilities handled 1-for-1 by auto-tap).
			{
				for (const auto& perm : state.battlefield)
				{
					if (perm.controller != 0) continue;
					const auto* def = catalog.find(perm.card_id);
					if (def == nullptr) continue;
					for (std::size_t ab_idx = 0; ab_idx < def->activated_abilities.size(); ++ab_idx)
					{
						const auto& ab = def->activated_abilities[ab_idx];
						if (is_auto_tappable_mana_ability(*def, ab))
						{
							continue;
						}
						if (!manaclub::rules::can_activate_ability(state, catalog, 0, perm.instance_id, ab_idx))
						{
							continue;
						}
						auto targets = manaclub::rules::legal_targets_for_ability(
							state, catalog, 0, perm.instance_id, ab_idx);
						if (targets.empty())
						{
							if (effects_require_any_target(ab.effect, ab.effects)) continue;
							targets.push_back(manaclub::rules::Target{});
						}
						std::set<std::string> seen_tgt;
						for (const auto& t : targets)
						{
							if (seen_tgt.insert(target_sig(state, t, 0)).second)
							{
								manaclub::rules::AiDecision d;
								d.kind = manaclub::rules::AiActionKind::activate_ability;
								d.perm_id = perm.instance_id;
								d.ability_index = ab_idx;
								d.target = t;
								push_if_legal(std::move(d));
							}
						}
					}
				}
			}

			// 4f. Cycle cards (deduplicated by card_id).
			{
				std::set<std::string> seen_cyc;
				for (std::size_t i = 0; i < p0.hand.size(); ++i)
				{
					if (!manaclub::rules::can_cycle_card(state, catalog, 0, i)) continue;
					if (seen_cyc.insert(p0.hand[i]).second)
					{
						manaclub::rules::AiDecision d;
						d.kind = manaclub::rules::AiActionKind::cycle_card;
						d.hand_index = i;
						push_if_legal(std::move(d));
					}
				}
			}

			// 4g. Always allow pass_priority.
			manaclub::rules::AiDecision pass_d;
			pass_d.kind = manaclub::rules::AiActionKind::pass;
			actions.push_back(std::move(pass_d));

			return actions;
		}

		int score_puzzle_state(
			const manaclub::rules::MatchState& state,
			const manaclub::rules::CardCatalog& catalog,
			const manaclub::world::PuzzleDef& puzzle,
			int start_opp_life,
			std::size_t start_opp_lib,
			int depth) noexcept
		{
			if (is_puzzle_win(state, puzzle))
			{
				return 1000000 - depth * 10;
			}

			int score = 0;
			if (puzzle.goal == manaclub::rules::PuzzleGoal::survive)
			{
				score += state.players[0].life * 150;
				score += (state.turn_number - 1) * 200;
				if (state.combat.prevent_combat_damage)
				{
					score += 500;
				}
				for (const auto& si : state.stack)
				{
					if (si.controller == 1 &&
						si.target.kind == manaclub::rules::TargetKind::player &&
						si.target.id == 0)
					{
						score -= 300;
					}
				}
				int opp_threat = 0;
				for (const auto& perm : state.battlefield)
				{
					const auto es = manaclub::rules::effective_stats(state, perm, catalog);
					const auto* def = catalog.find(perm.card_id);
					if (def == nullptr || def->type != manaclub::rules::CardType::creature) continue;
					if (perm.controller == 1)
					{
						const int mult = es.keywords.has(manaclub::rules::Keyword::double_strike) ? 2 : 1;
						const int eff_p = std::max(0, es.power) * mult;
						if (!state.combat.prevent_combat_damage && !perm.tapped)
						{
							opp_threat += eff_p;
						}
						score -= eff_p * 40;
					}
					else
					{
						score += perm.shield_counters * 60;
						if (!perm.tapped) score += 40;
						if (es.keywords.has(manaclub::rules::Keyword::indestructible)) score += 30;
					}
				}
				score -= opp_threat * 80;
				score += static_cast<int>(state.players[0].hand.size()) * 15;
				score -= depth * 6;
				return score;
			}

			// Lethal goal heuristic.
			const int opp_life_drop = start_opp_life - state.players[1].life;
			const int opp_milled = static_cast<int>(start_opp_lib) - static_cast<int>(state.players[1].library.size());
			score += opp_life_drop * 120;
			score += opp_milled * 90;
			if (state.players[1].library.empty())
			{
				score += 15000;
			}

			int my_atk_power = 0;
			int opp_blockers = 0;
			int opp_blocker_tough = 0;
			for (const auto& perm : state.battlefield)
			{
				if (perm.controller == 0)
				{
					if (perm.saga_lore_counters > 0) score += 120;
					score += perm.plus_one_counters * 15;
					score += perm.shield_counters * 10;
					const auto* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == manaclub::rules::CardType::creature)
					{
						const auto es = manaclub::rules::effective_stats(state, perm, catalog);
						const int mult = es.keywords.has(manaclub::rules::Keyword::double_strike) ? 2 : 1;
						if (manaclub::rules::can_attack(state, perm, catalog) ||
							std::find(state.combat.attackers.begin(), state.combat.attackers.end(), perm.instance_id) != state.combat.attackers.end())
						{
							my_atk_power += std::max(0, es.power) * mult;
							if (es.keywords.has(manaclub::rules::Keyword::flying) ||
								es.keywords.has(manaclub::rules::Keyword::trample) ||
								es.keywords.has(manaclub::rules::Keyword::menace))
							{
								my_atk_power += 1;
							}
						}
					}
				}
				else
				{
					const auto* def = catalog.find(perm.card_id);
					if (def != nullptr && def->type == manaclub::rules::CardType::creature)
					{
						const auto es = manaclub::rules::effective_stats(state, perm, catalog);
						if (!perm.tapped && !es.keywords.has(manaclub::rules::Keyword::cant_block))
						{
							++opp_blockers;
							opp_blocker_tough += std::max(0, es.toughness);
						}
					}
				}
			}
			score += my_atk_power * 25;
			score -= opp_blockers * 30;
			score -= opp_blocker_tough * 6;
			score += std::min(state.players[0].life, 20) * 5;
			score += static_cast<int>(state.players[0].hand.size()) * 20;
			if (!state.stack.empty() && state.stack.back().controller == 0)
			{
				score += 80;
			}
			score -= (state.turn_number - 1) * 40;
			score += manaclub::rules::evaluate_board(state, catalog, 0) / 8;
			score -= depth * 8;
			return score;
		}

		std::vector<std::string> collapse_witness_passes(const std::vector<std::string>& raw)
		{
			std::vector<std::string> out;
			std::size_t i = 0;
			while (i < raw.size())
			{
				if (raw[i] == "pass")
				{
					std::size_t j = i + 1;
					while (j < raw.size() && raw[j] == "pass") ++j;
					const std::size_t count = j - i;
					out.push_back(count > 1 ? ("pass x" + std::to_string(count)) : "pass");
					i = j;
				}
				else
				{
					out.push_back(raw[i]);
					++i;
				}
			}
			return out;
		}

		PuzzleSolveResult solve_single_puzzle(
			const manaclub::world::PackData& pack,
			const manaclub::world::PuzzleDef& puzzle,
			const manaclub::rules::CardCatalog& catalog,
			std::size_t max_nodes,
			std::uint64_t seed)
		{
			PuzzleSolveResult res;
			res.id = puzzle.id;
			res.title = puzzle.title;
			res.difficulty = std::string(manaclub::world::to_string(puzzle.difficulty));
			res.goal = std::string(manaclub::rules::to_string(puzzle.goal));
			res.turn_limit = puzzle.turn_limit;
			res.opponent_ai_tier = std::string(manaclub::rules::to_string(puzzle.opponent_ai_tier));
			res.par_actions = puzzle.par_actions;

			manaclub::rules::PuzzleSpec spec = manaclub::world::to_rules_puzzle_spec(puzzle);
			spec.seed = seed;
			spec.max_creature_slots = std::max(1, pack.max_creature_slots);
			spec.max_support_slots = std::max(1, pack.max_support_slots);
			manaclub::rules::MatchState root =
				manaclub::rules::create_puzzle_match(spec, catalog);
			root.record_log = false;
			root.record_commands = false;

			if (!advance_opponent_and_forced(root, catalog, puzzle))
			{
				res.status = PuzzleSolveStatus::unsolvable;
				return res;
			}
			if (is_puzzle_win(root, puzzle))
			{
				res.status = PuzzleSolveStatus::solved;
				res.nodes_explored = 1;
				return res;
			}
			if (is_puzzle_dead_end(root, puzzle))
			{
				res.status = PuzzleSolveStatus::unsolvable;
				res.nodes_explored = 1;
				return res;
			}

			const int start_opp_life = root.players[1].life;
			const std::size_t start_opp_lib = root.players[1].library.size();
			const int clamped_turns = std::max(0, std::min(puzzle.turn_limit, 1024));
			const int max_depth = std::max(48, clamped_turns * 32);

			struct SearchNode
			{
				manaclub::rules::MatchState state;
				int score = 0;
				int depth = 0;
				int parent = -1;
				int root_branch = -1;
				std::string action_label;
			};

			struct QueueEntry
			{
				int score = 0;
				int depth = 0;
				std::size_t node_id = 0;
			};
			struct QueueCmp
			{
				bool operator()(const QueueEntry& lhs, const QueueEntry& rhs) const noexcept
				{
					if (lhs.score != rhs.score) return lhs.score < rhs.score;
					if (lhs.depth != rhs.depth) return lhs.depth > rhs.depth;
					return lhs.node_id > rhs.node_id;
				}
			};

			auto reconstruct_witness = [](const std::vector<SearchNode>& nodes, std::size_t goal_idx)
			{
				std::vector<std::string> raw;
				int cur = static_cast<int>(goal_idx);
				while (cur >= 0 && nodes[static_cast<std::size_t>(cur)].parent >= 0)
				{
					raw.push_back(nodes[static_cast<std::size_t>(cur)].action_label);
					cur = nodes[static_cast<std::size_t>(cur)].parent;
				}
				std::reverse(raw.begin(), raw.end());
				return collapse_witness_passes(raw);
			};

			auto run_search = [&](
				std::size_t budget,
				int banned_root_branch,
				std::size_t& out_explored,
				int& out_win_branch,
				std::vector<std::string>& out_witness,
				bool& out_exhausted) -> bool
			{
				std::vector<SearchNode> nodes;
				nodes.reserve(std::min<std::size_t>(budget, 4096));
				std::priority_queue<QueueEntry, std::vector<QueueEntry>, QueueCmp> pq;
				std::unordered_map<StateHash, int, StateHashFn> visited;
				manaclub::rules::MatchState scratch;

				SearchNode root_node;
				root_node.state = root;
				root_node.score = score_puzzle_state(root, catalog, puzzle, start_opp_life, start_opp_lib, 0);
				root_node.depth = 0;
				root_node.parent = -1;
				root_node.root_branch = -1;
				nodes.push_back(std::move(root_node));
				visited.emplace(hash_match_state(nodes[0].state), 0);
				pq.push(QueueEntry{ nodes[0].score, 0, 0 });

				out_explored = 0;
				out_win_branch = -1;
				out_exhausted = false;
				bool hit_depth_limit = false;

				while (!pq.empty() && out_explored < budget)
				{
					const QueueEntry qe = pq.top();
					pq.pop();
					++out_explored;

					const std::size_t cur_idx = qe.node_id;
					const int cur_depth = nodes[cur_idx].depth;
					if (cur_depth >= max_depth)
					{
						hit_depth_limit = true;
						continue;
					}

					// Copy state locally before mutating `nodes` vector via push_back.
					manaclub::rules::MatchState cur_state = nodes[cur_idx].state;
					const int cur_root_branch = nodes[cur_idx].root_branch;
					const auto legal = enumerate_player_actions(cur_state, catalog, scratch);

					for (std::size_t ai = 0; ai < legal.size(); ++ai)
					{
						const int next_branch = (cur_depth == 0) ? static_cast<int>(ai) : cur_root_branch;
						if (cur_depth == 0 && banned_root_branch >= 0 && next_branch == banned_root_branch)
						{
							continue;
						}

						manaclub::rules::MatchState next_state;
						manaclub::rules::copy_for_sim(cur_state, next_state);
						next_state.record_commands = false;
						if (!manaclub::rules::apply_ai_decision(next_state, catalog, 0, legal[ai]))
						{
							continue;
						}
						if (!advance_opponent_and_forced(next_state, catalog, puzzle))
						{
							continue;
						}

						const std::string label = format_puzzle_action_label(cur_state, legal[ai]);
						if (is_puzzle_win(next_state, puzzle))
						{
							const std::size_t win_idx = nodes.size();
							nodes.push_back(SearchNode{
								std::move(next_state),
								1000000,
								cur_depth + 1,
								static_cast<int>(cur_idx),
								next_branch,
								label
							});
							out_win_branch = next_branch;
							out_witness = reconstruct_witness(nodes, win_idx);
							return true;
						}
						if (is_puzzle_dead_end(next_state, puzzle))
						{
							continue;
						}

						const StateHash h = hash_match_state(next_state);
						const int next_depth = cur_depth + 1;
						const auto vit = visited.find(h);
						if (vit != visited.end() && vit->second <= next_depth)
						{
							continue;
						}
						visited[h] = next_depth;

						const int next_score = score_puzzle_state(
							next_state, catalog, puzzle, start_opp_life, start_opp_lib, next_depth);
						const std::size_t new_idx = nodes.size();
						nodes.push_back(SearchNode{
							std::move(next_state),
							next_score,
							next_depth,
							static_cast<int>(cur_idx),
							next_branch,
							label
						});
						pq.push(QueueEntry{ next_score, next_depth, new_idx });
					}
				}
				out_exhausted = pq.empty() && !hit_depth_limit;
				return false;
			};

			std::size_t explored_1 = 0;
			int win_branch = -1;
			std::vector<std::string> witness_1;
			bool exhausted_1 = false;
			const bool solved = run_search(max_nodes, -1, explored_1, win_branch, witness_1, exhausted_1);
			res.nodes_explored = explored_1;
			if (!solved)
			{
				res.status = exhausted_1 ? PuzzleSolveStatus::unsolvable : PuzzleSolveStatus::timeout;
				return res;
			}

			res.status = PuzzleSolveStatus::solved;
			res.witness = std::move(witness_1);

			// Bounded multi-solution ambiguity probe: ban the winning opening action and
			// check if a distinct opening line also reaches a win within a small budget.
			if (win_branch >= 0 && explored_1 < max_nodes)
			{
				const std::size_t probe_budget =
					std::min<std::size_t>(max_nodes - explored_1, std::max<std::size_t>(200, max_nodes / 8));
				std::size_t explored_2 = 0;
				int alt_branch = -1;
				std::vector<std::string> witness_2;
				bool exhausted_2 = false;
				if (run_search(probe_budget, win_branch, explored_2, alt_branch, witness_2, exhausted_2))
				{
					res.ambiguous = true;
					res.alt_witness = std::move(witness_2);
				}
			}
			return res;
		}

		std::string join_witness(const std::vector<std::string>& witness)
		{
			std::string out;
			for (std::size_t i = 0; i < witness.size(); ++i)
			{
				if (i > 0) out += " -> ";
				out += witness[i];
			}
			return out;
		}

		std::string build_puzzles_json_report(
			const manaclub::world::PackData& pack,
			const CliOptions& opts,
			const std::vector<PuzzleSolveResult>& results)
		{
			std::size_t solved = 0;
			std::size_t unsolvable = 0;
			std::size_t timed_out = 0;
			std::size_t ambiguous = 0;
			for (const PuzzleSolveResult& r : results)
			{
				if (r.status == PuzzleSolveStatus::solved) ++solved;
				else if (r.status == PuzzleSolveStatus::unsolvable) ++unsolvable;
				else ++timed_out;
				if (r.ambiguous) ++ambiguous;
			}
			const bool passed = (unsolvable == 0 && timed_out == 0);

			labrador::JsonWriter w(true);
			w.begin_object();
			w.key("mode"); w.string("puzzles");
			w.key("pack_id"); w.string(pack.id);
			w.key("seed"); w.uinteger(opts.seed);
			w.key("puzzle_max_nodes"); w.uinteger(static_cast<std::uint64_t>(opts.puzzle_max_nodes));
			w.key("total_puzzles"); w.integer(static_cast<std::int64_t>(results.size()));
			w.key("solved_count"); w.integer(static_cast<std::int64_t>(solved));
			w.key("unsolvable_count"); w.integer(static_cast<std::int64_t>(unsolvable));
			w.key("timeout_count"); w.integer(static_cast<std::int64_t>(timed_out));
			w.key("ambiguous_count"); w.integer(static_cast<std::int64_t>(ambiguous));
			w.key("passed"); w.boolean(passed);

			w.key("puzzles");
			w.begin_array();
			for (const PuzzleSolveResult& r : results)
			{
				w.begin_object();
				w.key("id"); w.string(r.id);
				w.key("title"); w.string(r.title);
				w.key("difficulty"); w.string(r.difficulty);
				w.key("goal"); w.string(r.goal);
				w.key("turn_limit"); w.integer(r.turn_limit);
				w.key("opponent_ai_tier"); w.string(r.opponent_ai_tier);
				w.key("par_actions"); w.integer(r.par_actions);
				w.key("status"); w.string(to_string(r.status));
				w.key("nodes_explored"); w.uinteger(static_cast<std::uint64_t>(r.nodes_explored));
				w.key("actions_count"); w.integer(static_cast<std::int64_t>(r.witness.size()));
				w.key("ambiguous"); w.boolean(r.ambiguous);
				w.key("witness");
				w.begin_array();
				for (const std::string& step : r.witness) w.string(step);
				w.end_array();
				if (r.ambiguous)
				{
					w.key("alt_witness");
					w.begin_array();
					for (const std::string& step : r.alt_witness) w.string(step);
					w.end_array();
				}
				w.end_object();
			}
			w.end_array();
			w.end_object();
			return w.finish() + "\n";
		}

		std::string build_puzzles_html_report(
			const manaclub::world::PackData& pack,
			const CliOptions& opts,
			const std::vector<PuzzleSolveResult>& results)
		{
			std::size_t solved = 0;
			std::size_t unsolvable = 0;
			std::size_t timed_out = 0;
			std::size_t ambiguous = 0;
			for (const PuzzleSolveResult& r : results)
			{
				if (r.status == PuzzleSolveStatus::solved) ++solved;
				else if (r.status == PuzzleSolveStatus::unsolvable) ++unsolvable;
				else ++timed_out;
				if (r.ambiguous) ++ambiguous;
			}
			const bool passed = (unsolvable == 0 && timed_out == 0);

			std::ostringstream h;
			emit_shared_html_head(h, "ManaClub Puzzle Solver Report - " + pack.id);
			h << "<h1>ManaClub Puzzle Solver Report &mdash; " << escape_html(pack.display_name)
				<< " <span class=\"mut\">(" << escape_html(pack.id) << ")</span></h1>\n"
				<< "<div class=\"sub\">Max nodes/puzzle: <strong>" << opts.puzzle_max_nodes << "</strong></div>\n"
				<< "<div class=\"kpis\">\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Total Puzzles</div><div class=\"val\">" << results.size() << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Solved</div><div class=\"val pos\">" << solved << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Unsolvable</div><div class=\"val" << (unsolvable > 0 ? " neg" : "") << "\">" << unsolvable << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Timeout</div><div class=\"val" << (timed_out > 0 ? " neg" : "") << "\">" << timed_out << "</div></div>\n"
				<< "<div class=\"kpi\"><div class=\"lbl\">Multi-Solution</div><div class=\"val\">" << ambiguous << "</div></div>\n"
				<< "<div class=\"kpi " << (passed ? "gate-pass" : "gate-fail") << "\"><div class=\"lbl\">CI Gate</div><div class=\"val\">"
				<< (passed ? "PASS" : "FAIL") << "</div></div>\n</div>\n";

			h << "<div class=\"panel\"><table><thead><tr>"
				<< "<th>Puzzle ID</th><th>Goal</th><th>Diff</th><th class=\"num\">Turns</th>"
				<< "<th>AI</th><th>Status</th><th class=\"num\">Nodes</th><th class=\"num\">Par</th>"
				<< "<th>Witness Line</th></tr></thead><tbody>\n";
			for (const PuzzleSolveResult& r : results)
			{
				const char* badge_cls = (r.status == PuzzleSolveStatus::solved) ? "b-ok" : "b-high";
				h << "<tr><td><code>" << escape_html(r.id) << "</code><br><span class=\"mut\">"
					<< escape_html(r.title) << "</span></td>"
					<< "<td>" << escape_html(r.goal) << "</td>"
					<< "<td>" << escape_html(r.difficulty) << "</td>"
					<< "<td class=\"num\">" << r.turn_limit << "</td>"
					<< "<td>" << escape_html(r.opponent_ai_tier) << "</td>"
					<< "<td><span class=\"badge " << badge_cls << "\">" << escape_html(to_string(r.status)) << "</span>";
				if (r.ambiguous)
				{
					h << "<span class=\"badge b-low\" title=\"Alternative: "
						<< escape_html(join_witness(r.alt_witness)) << "\">MULTI-SOL</span>";
				}
				h << "</td><td class=\"num\">" << r.nodes_explored << "</td>"
					<< "<td class=\"num\">" << r.par_actions << "</td>"
					<< "<td class=\"wrap\"><code>" << escape_html(join_witness(r.witness)) << "</code></td></tr>\n";
			}
			h << "</tbody></table></div>\n</body>\n</html>\n";
			return h.str();
		}

		void write_puzzles_text_report(
			const manaclub::world::PackData& pack,
			const CliOptions& opts,
			const std::vector<PuzzleSolveResult>& results)
		{
			std::size_t solved = 0;
			std::size_t unsolvable = 0;
			std::size_t timed_out = 0;
			std::size_t ambiguous = 0;
			for (const PuzzleSolveResult& r : results)
			{
				if (r.status == PuzzleSolveStatus::solved) ++solved;
				else if (r.status == PuzzleSolveStatus::unsolvable) ++unsolvable;
				else ++timed_out;
				if (r.ambiguous) ++ambiguous;
			}

			std::cout << "ManaClub Automated Puzzle Solver\n";
			std::cout << "Pack: " << pack.id << " (" << pack.display_name << ")\n";
			std::cout << "Puzzles: " << results.size()
				<< " | Solved: " << solved
				<< " | Unsolvable: " << unsolvable
				<< " | Timeout: " << timed_out
				<< " | Multi-solution warnings: " << ambiguous
				<< " | Max nodes: " << opts.puzzle_max_nodes << "\n\n";

			for (const PuzzleSolveResult& r : results)
			{
				std::cout << "[" << std::left << std::setw(10) << to_string(r.status) << "] "
					<< std::setw(28) << r.id
					<< " (" << r.goal << ", " << r.difficulty << ", nodes=" << r.nodes_explored << ")";
				if (r.ambiguous)
				{
					std::cout << " [WARN: multiple winning lines]";
				}
				std::cout << "\n";
				if (!r.witness.empty())
				{
					std::cout << "    witness: " << join_witness(r.witness) << "\n";
				}
				if (r.ambiguous && !r.alt_witness.empty())
				{
					std::cout << "    alt:     " << join_witness(r.alt_witness) << "\n";
				}
			}
			std::cout << "\nPuzzle CI Gate: " << ((unsolvable == 0 && timed_out == 0) ? "PASS" : "FAIL") << "\n";
		}

		// Extend constructed gates with optional modifier matrix violations.
		void apply_modifier_gates(
			const CliOptions& opts,
			const std::vector<ModifierMatrixEntry>& mod_entries,
			GateEvaluation& eval)
		{
			if (mod_entries.empty()) return;
			const bool active =
				opts.fail_on_outlier ||
				opts.max_timeouts.has_value() ||
				opts.min_win_rate_pct.has_value() ||
				opts.max_win_rate_pct.has_value();
			if (!active) return;
			eval.enabled = true;
			for (const ModifierMatrixEntry& entry : mod_entries)
			{
				if (entry.modifier == manaclub::rules::DuelModifier::none) continue;
				if (opts.max_timeouts.has_value() && entry.total_timeouts > *opts.max_timeouts)
				{
					eval.violations.push_back(
						"Modifier '" + entry.id + "' timeouts " +
						std::to_string(entry.total_timeouts) +
						" exceeded --max-timeouts " + std::to_string(*opts.max_timeouts));
				}
				for (const ModifierDeckResult& dr : entry.decks)
				{
					if (dr.stats.games <= 0) continue;
					const double pct = dr.stats.win_rate() * 100.0;
					if (opts.fail_on_outlier && dr.outlier)
					{
						std::ostringstream oss;
						oss << "Modifier '" << entry.id << "' deck '" << dr.id
							<< "' is an outlier at " << std::fixed << std::setprecision(1)
							<< pct << "% win rate (<25% or >75%)";
						eval.violations.push_back(oss.str());
					}
					if (opts.min_win_rate_pct.has_value() && pct < *opts.min_win_rate_pct)
					{
						std::ostringstream oss;
						oss << "Modifier '" << entry.id << "' deck '" << dr.id
							<< "' win rate " << std::fixed << std::setprecision(1)
							<< pct << "% is below --min-win-rate " << *opts.min_win_rate_pct << "%";
						eval.violations.push_back(oss.str());
					}
					if (opts.max_win_rate_pct.has_value() && pct > *opts.max_win_rate_pct)
					{
						std::ostringstream oss;
						oss << "Modifier '" << entry.id << "' deck '" << dr.id
							<< "' win rate " << std::fixed << std::setprecision(1)
							<< pct << "% exceeds --max-win-rate " << *opts.max_win_rate_pct << "%";
						eval.violations.push_back(oss.str());
					}
				}
			}
			eval.passed = eval.violations.empty();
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

		if (opts.mode == ToolMode::limited)
		{
			const LimitedReport rep = run_limited_mode(pack, catalog, card_index, opts);
			const GateEvaluation gates = evaluate_limited_gates(opts, rep);
			std::string json_text;
			if (opts.json_output || !opts.out_path.empty())
			{
				json_text = build_limited_json_report(pack, catalog, card_index, opts, rep, gates);
			}
			if (!opts.out_path.empty())
			{
				labrador::write_json_file(opts.out_path.c_str(), json_text);
			}
			if (!opts.html_path.empty())
			{
				write_text_file_atomic(
					opts.html_path,
					build_limited_html_report(pack, catalog, card_index, opts, rep, gates));
			}
			if (opts.json_output)
			{
				std::cout << json_text;
			}
			else
			{
				write_limited_text_report(pack, card_index, opts, rep, gates);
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

		if (opts.mode == ToolMode::puzzles)
		{
			std::vector<PuzzleSolveResult> results;
			results.reserve(pack.puzzles.size());
			bool all_solved = true;
			for (const manaclub::world::PuzzleDef& pz : pack.puzzles)
			{
				PuzzleSolveResult r = solve_single_puzzle(
					pack, pz, catalog, opts.puzzle_max_nodes, opts.seed);
				if (r.status != PuzzleSolveStatus::solved)
				{
					all_solved = false;
				}
				results.push_back(std::move(r));
			}

			std::string json_text;
			if (opts.json_output || !opts.out_path.empty())
			{
				json_text = build_puzzles_json_report(pack, opts, results);
			}
			if (!opts.out_path.empty())
			{
				labrador::write_json_file(opts.out_path.c_str(), json_text);
			}
			if (!opts.html_path.empty())
			{
				write_text_file_atomic(
					opts.html_path,
					build_puzzles_html_report(pack, opts, results));
			}
			if (opts.json_output)
			{
				std::cout << json_text;
			}
			else
			{
				write_puzzles_text_report(pack, opts, results);
			}
			return all_solved ? 0 : 2;
		}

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
					const bool swap_seats =
						(((i ^ j) ^ static_cast<std::size_t>(g)) & std::size_t{ 1 }) != 0;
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

		const std::vector<GameOutcome> outcomes = run_jobs_parallel(
			jobs.size(),
			opts.threads,
			[&](std::size_t job_idx)
			{
				const GameJob& job = jobs[job_idx];
				return run_game(
					pack,
					catalog,
					card_index,
					expanded_decks[job.p0],
					expanded_decks[job.p1],
					deck_profiles[job.p0].unique_card_indices,
					deck_profiles[job.p1].unique_card_indices,
					job.seed,
					opts.tier);
			});
		for (std::size_t job_idx = 0; job_idx < jobs.size(); ++job_idx)
		{
			merge_job_outcome(
				jobs[job_idx],
				outcomes[job_idx],
				matrix,
				deck_stats,
				card_stats,
				total_games,
				total_turns,
				total_timeouts);
		}

		std::vector<ModifierMatrixEntry> mod_entries;
		if (opts.modifiers_requested && !opts.modifiers.empty())
		{
			mod_entries = run_modifier_matrix(
				pack,
				catalog,
				card_index,
				opts,
				expanded_decks,
				deck_profiles,
				deck_stats,
				total_games,
				total_turns,
				total_timeouts);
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

		GateEvaluation gates = evaluate_gates(opts, pack, deck_stats, total_timeouts);
		apply_modifier_gates(opts, mod_entries, gates);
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
			if (!mod_entries.empty())
			{
				// Inject structured "modifiers" array right before the closing brace cleanly.
				labrador::JsonWriter mw(true);
				mw.begin_object();
				mw.key("modifiers");
				mw.begin_array();
				for (const ModifierMatrixEntry& entry : mod_entries)
				{
					mw.begin_object();
					mw.key("id"); mw.string(entry.id);
					mw.key("label"); mw.string(entry.label);
					mw.key("eligible_decks");
					mw.begin_array();
					for (const std::string& did : entry.eligible_deck_ids) mw.string(did);
					mw.end_array();
					mw.key("excluded_decks");
					mw.begin_array();
					for (const ModifierExcludedDeck& ex : entry.excluded_decks)
					{
						mw.begin_object();
						mw.key("id"); mw.string(ex.id);
						mw.key("reason"); mw.string(ex.reason);
						mw.end_object();
					}
					mw.end_array();
					mw.key("total_games"); mw.integer(entry.total_games);
					mw.key("total_timeouts"); mw.integer(entry.total_timeouts);
					mw.key("avg_turns"); mw.number(entry.avg_turns());
					mw.key("decks");
					mw.begin_array();
					for (const ModifierDeckResult& dr : entry.decks)
					{
						mw.begin_object();
						mw.key("id"); mw.string(dr.id);
						mw.key("wins"); mw.integer(dr.stats.wins);
						mw.key("losses"); mw.integer(dr.stats.losses);
						mw.key("draws"); mw.integer(dr.stats.draws);
						mw.key("timeouts"); mw.integer(dr.stats.timeouts);
						mw.key("games"); mw.integer(dr.stats.games);
						mw.key("win_rate"); mw.number(dr.stats.win_rate());
						mw.key("avg_turns"); mw.number(dr.stats.avg_turns());
						if (dr.has_baseline)
						{
							mw.key("baseline_win_rate"); mw.number(dr.baseline_win_rate);
							mw.key("win_rate_delta"); mw.number(dr.stats.win_rate() - dr.baseline_win_rate);
						}
						mw.key("outlier"); mw.boolean(dr.outlier);
						mw.key("jumped_from_balanced"); mw.boolean(dr.jumped_from_balanced);
						mw.key("flag"); mw.string(dr.flag);
						mw.end_object();
					}
					mw.end_array();
					mw.key("alerts");
					mw.begin_array();
					for (const ModifierAlert& al : entry.alerts)
					{
						mw.begin_object();
						mw.key("deck_id"); mw.string(al.deck_id);
						mw.key("win_rate"); mw.number(al.win_rate);
						mw.key("baseline_win_rate"); mw.number(al.baseline_win_rate);
						mw.key("jumped_from_balanced"); mw.boolean(al.jumped_from_balanced);
						mw.key("flag"); mw.string(al.flag);
						mw.key("message"); mw.string(al.message);
						mw.end_object();
					}
					mw.end_array();
					mw.end_object();
				}
				mw.end_array();
				mw.end_object();
				const std::string frag = mw.finish();
				const std::size_t open_pos = frag.find("\"modifiers\"");
				const std::size_t close_pos = json_text.rfind('}');
				if (open_pos != std::string::npos && close_pos != std::string::npos && frag.size() > 2)
				{
					std::string mod_kv = frag.substr(open_pos, frag.size() - open_pos - 1);
					json_text.insert(close_pos, ",\n  " + mod_kv + "\n");
				}
			}
		}

		if (!opts.out_path.empty())
		{
			labrador::write_json_file(opts.out_path.c_str(), json_text);
		}

		if (!opts.html_path.empty())
		{
			std::string html_text = build_html_report(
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
			if (!mod_entries.empty())
			{
				std::ostringstream mh;
				mh << "<h2>Duel Modifier Matrix</h2>\n<div class=\"panel\"><table><thead><tr>"
					<< "<th>Modifier</th><th class=\"num\">Eligible</th><th class=\"num\">Excluded</th>"
					<< "<th class=\"num\">Games</th><th class=\"num\">Avg Trn</th><th class=\"num\">TO</th>"
					<< "<th>Alerts</th></tr></thead><tbody>\n";
				for (const ModifierMatrixEntry& entry : mod_entries)
				{
					mh << "<tr><td><strong>" << escape_html(entry.label) << "</strong> <code>"
						<< escape_html(entry.id) << "</code></td>"
						<< "<td class=\"num\">" << entry.eligible_deck_ids.size() << "</td>"
						<< "<td class=\"num\">" << entry.excluded_decks.size() << "</td>"
						<< "<td class=\"num\">" << entry.total_games << "</td>"
						<< "<td class=\"num\">" << fmt_fixed(entry.avg_turns(), 2) << "</td>"
						<< "<td class=\"num\">" << entry.total_timeouts << "</td><td class=\"wrap\">";
					if (entry.total_games == 0)
					{
						mh << "<span class=\"badge b-small\">SKIPPED (&lt;2 DECKS)</span>";
					}
					else if (entry.alerts.empty())
					{
						mh << "<span class=\"badge b-ok\">OK</span>";
					}
					else
					{
						for (const ModifierAlert& al : entry.alerts)
						{
							const char* cls = (al.flag == "jumped_high" || al.flag == "outlier_high")
								? "b-high" : "b-low";
							mh << "<span class=\"badge " << cls << "\">"
								<< escape_html(al.message) << "</span> ";
						}
					}
					mh << "</td></tr>\n";
				}
				mh << "</tbody></table>\n";
				for (const ModifierMatrixEntry& entry : mod_entries)
				{
					mh << "<h3>" << escape_html(entry.label) << " (<code>" << escape_html(entry.id) << "</code>)</h3>";
					if (!entry.excluded_decks.empty())
					{
						mh << "<div class=\"sub\">Excluded (" << entry.excluded_decks.size() << "): ";
						for (std::size_t i = 0; i < entry.excluded_decks.size(); ++i)
						{
							if (i > 0) mh << ", ";
							mh << "<code title=\"" << escape_html(entry.excluded_decks[i].reason) << "\">"
								<< escape_html(entry.excluded_decks[i].id) << "</code>";
						}
						mh << "</div>";
					}
					if (!entry.decks.empty())
					{
						mh << "<table><thead><tr><th>Deck ID</th><th class=\"num\">W-L-D</th>"
							<< "<th class=\"num\">Win%</th><th class=\"num\">Std Win%</th>"
							<< "<th class=\"num\">&Delta;</th><th>Status</th></tr></thead><tbody>\n";
						for (const ModifierDeckResult& dr : entry.decks)
						{
							const std::string wld = std::to_string(dr.stats.wins) + "-" +
								std::to_string(dr.stats.losses) + "-" + std::to_string(dr.stats.draws);
							mh << "<tr><td><code>" << escape_html(dr.id) << "</code></td>"
								<< "<td class=\"num\">" << wld << "</td>"
								<< "<td class=\"num\">" << fmt_pct(dr.stats.games > 0 ? std::optional<double>(dr.stats.win_rate()) : std::nullopt, 1) << "</td>"
								<< "<td class=\"num\">" << fmt_pct(dr.has_baseline ? std::optional<double>(dr.baseline_win_rate) : std::nullopt, 1) << "</td>"
								<< "<td class=\"num\">" << fmt_signed_pp(dr.has_baseline ? std::optional<double>(dr.stats.win_rate() - dr.baseline_win_rate) : std::nullopt, 1) << "</td>"
								<< "<td><span class=\"badge "
								<< (dr.flag == "ok" ? "b-ok" : ((dr.flag == "jumped_high" || dr.flag == "outlier_high") ? "b-high" : "b-low"))
								<< "\">" << escape_html(dr.flag) << "</span></td></tr>\n";
						}
						mh << "</tbody></table>\n";
					}
				}
				mh << "</div>\n";
				const std::size_t script_pos = html_text.find("<script>");
				if (script_pos != std::string::npos)
				{
					html_text.insert(script_pos, mh.str());
				}
			}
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
			if (!mod_entries.empty())
			{
				std::cout << "\nDuel Modifier Matrix:\n";
				for (const ModifierMatrixEntry& entry : mod_entries)
				{
					std::cout << "  [" << entry.id << "] " << entry.label
						<< " | eligible=" << entry.eligible_deck_ids.size()
						<< " excluded=" << entry.excluded_decks.size()
						<< " games=" << entry.total_games
						<< " TO=" << entry.total_timeouts
						<< " avg_turns=" << fmt_fixed(entry.avg_turns(), 2) << "\n";
					if (entry.total_games == 0)
					{
						std::cout << "    (skipped: fewer than 2 eligible decks)\n";
						continue;
					}
					for (const ModifierDeckResult& dr : entry.decks)
					{
						std::cout << "    " << std::left << std::setw(24) << dr.id
							<< std::right << std::setw(10)
							<< (std::to_string(dr.stats.wins) + "-" + std::to_string(dr.stats.losses) + "-" + std::to_string(dr.stats.draws))
							<< std::fixed << std::setprecision(1)
							<< std::setw(7) << (dr.stats.win_rate() * 100.0) << "%";
						if (dr.has_baseline)
						{
							const double dpp = (dr.stats.win_rate() - dr.baseline_win_rate) * 100.0;
							std::cout << " (std " << (dr.baseline_win_rate * 100.0) << "%, "
								<< (dpp >= 0.0 ? "+" : "") << dpp << "pp)";
						}
						if (dr.flag != "ok")
						{
							std::cout << "  ALERT:" << dr.flag;
						}
						std::cout << "\n";
					}
					for (const ModifierAlert& al : entry.alerts)
					{
						std::cout << "    ! " << al.message << "\n";
					}
				}
			}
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
