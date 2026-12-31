#include "engine/assets/json.h"
#include "game/pack_loader.h"
#include "rules/ai.h"
#include "rules/catalog.h"
#include "rules/match.h"
#include "world/pack.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	struct CliOptions
	{
		std::string pack_dir;
		int games_per_pair = 4;
		std::uint64_t seed = 1;
		manaclub::rules::AiDifficulty tier = manaclub::rules::AiDifficulty::veteran;
		bool json_output = false;
	};

	struct PairStats
	{
		int wins_i = 0;
		int wins_j = 0;
		int draws = 0;
		int timeouts = 0;
		int total_games = 0;
		std::uint64_t total_turns = 0;
	};

	struct DeckStats
	{
		int wins = 0;
		int losses = 0;
		int draws = 0;
		int timeouts = 0;
		int games = 0;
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

	void print_usage(const char* argv0)
	{
		std::cerr
			<< "Usage: " << argv0
			<< " --pack <dir> [--games N] [--seed S] [--tier rookie|veteran|master] [--json]\n";
	}

	std::uint64_t parse_u64(std::string_view text, const char* flag)
	{
		if (text.empty())
		{
			throw std::runtime_error(std::string("Missing value for ") + flag);
		}
		std::string buf(text);
		char* end = nullptr;
		const unsigned long long val = std::strtoull(buf.c_str(), &end, 10);
		if (end == buf.c_str() || *end != '\0' || buf[0] == '-')
		{
			throw std::runtime_error(
				std::string("Invalid unsigned integer for ") + flag + ": '" + buf + "'");
		}
		return static_cast<std::uint64_t>(val);
	}

	int parse_positive_int(std::string_view text, const char* flag)
	{
		const std::uint64_t val = parse_u64(text, flag);
		if (val == 0 || val > 1000000ULL)
		{
			throw std::runtime_error(
				std::string("Value for ") + flag + " must be in [1, 1000000].");
		}
		return static_cast<int>(val);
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
				opts.games_per_pair = parse_positive_int(require_next("--games"), "--games");
			}
			else if (arg == "--seed")
			{
				opts.seed = parse_u64(require_next("--seed"), "--seed");
			}
			else if (arg == "--tier")
			{
				const std::string_view tier_text = require_next("--tier");
				opts.tier = manaclub::rules::parse_ai_difficulty(tier_text);
			}
			else if (arg == "--json")
			{
				opts.json_output = true;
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
			return match.pending_scry->player;
		}
		if (manaclub::rules::needs_forced_discard(match))
		{
			return match.pending_discard->player;
		}
		if (manaclub::rules::needs_forced_sacrifice(match))
		{
			return match.pending_sacrifice->player;
		}
		if (manaclub::rules::needs_land_fetch(match))
		{
			return match.pending_land_fetch->player;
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

	struct GameOutcome
	{
		int winner = -1; // 0, 1, or -1 for draw/timeout
		bool timed_out = false;
		int turns = 1;
	};

	GameOutcome run_game(
		const manaclub::world::PackData& pack,
		const manaclub::rules::CardCatalog& catalog,
		const std::vector<std::string>& deck_0,
		const std::vector<std::string>& deck_1,
		std::uint64_t seed,
		manaclub::rules::AiDifficulty tier)
	{
		constexpr int max_steps = 4000;
		manaclub::rules::MatchState match = manaclub::rules::create_match_with_mulligan(
			deck_0,
			deck_1,
			seed,
			0,
			pack.max_creature_slots,
			pack.max_support_slots);

		int steps = 0;
		while (!manaclub::rules::match_over(match) && steps < max_steps)
		{
			const int actor = resolve_actor(match);
			if (!manaclub::rules::step_ai(match, catalog, actor, nullptr, tier))
			{
				break;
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
		return out;
	}

	bool is_outlier(const DeckStats& s) noexcept
	{
		if (s.games <= 0)
		{
			return false;
		}
		const double wr = s.win_rate();
		return wr < 0.25 || wr > 0.75;
	}

	void write_json_report(
		const manaclub::world::PackData& pack,
		const CliOptions& opts,
		const std::vector<std::vector<PairStats>>& matrix,
		const std::vector<DeckStats>& deck_stats,
		int total_games,
		std::uint64_t total_turns,
		int total_timeouts)
	{
		const std::size_t n = pack.decks.size();
		labrador::JsonWriter w(true);
		w.begin_object();
		w.key("pack_id");
		w.string(pack.id);
		w.key("tier");
		w.string(manaclub::rules::to_string(opts.tier));
		w.key("seed");
		w.integer(static_cast<std::int64_t>(opts.seed));
		w.key("games_per_pair");
		w.integer(static_cast<std::int64_t>(opts.games_per_pair));
		w.key("total_games");
		w.integer(static_cast<std::int64_t>(total_games));
		w.key("total_timeouts");
		w.integer(static_cast<std::int64_t>(total_timeouts));
		w.key("avg_turns");
		w.number(total_games > 0
			? static_cast<double>(total_turns) / static_cast<double>(total_games)
			: 0.0);

		w.key("decks");
		w.begin_array();
		for (std::size_t i = 0; i < n; ++i)
		{
			const DeckStats& ds = deck_stats[i];
			w.begin_object();
			w.key("id");
			w.string(pack.decks[i].id);
			w.key("name");
			w.string(pack.decks[i].name);
			w.key("wins");
			w.integer(static_cast<std::int64_t>(ds.wins));
			w.key("losses");
			w.integer(static_cast<std::int64_t>(ds.losses));
			w.key("draws");
			w.integer(static_cast<std::int64_t>(ds.draws));
			w.key("timeouts");
			w.integer(static_cast<std::int64_t>(ds.timeouts));
			w.key("games");
			w.integer(static_cast<std::int64_t>(ds.games));
			w.key("win_rate");
			w.number(ds.win_rate());
			w.key("avg_turns");
			w.number(ds.avg_turns());
			w.key("outlier");
			w.boolean(is_outlier(ds));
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
				const int wins = (i < j) ? ps.wins_i : ps.wins_j;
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
				w.string(deck_stats[i].win_rate() < 0.25 ? "low" : "high");
				w.end_object();
			}
		}
		w.end_array();

		w.end_object();
		std::cout << w.finish() << '\n';
	}

	void write_text_report(
		const manaclub::world::PackData& pack,
		const CliOptions& opts,
		const std::vector<std::vector<PairStats>>& matrix,
		const std::vector<DeckStats>& deck_stats,
		int total_games,
		std::uint64_t total_turns,
		int total_timeouts)
	{
		const std::size_t n = pack.decks.size();
		std::cout << "ManaClub Balance Simulation\n";
		std::cout << "Pack: " << pack.id << " (" << pack.display_name << ")\n";
		std::cout << "Decks: " << n
			<< " | Games/pair: " << opts.games_per_pair
			<< " | Total games: " << total_games
			<< " | Tier: " << manaclub::rules::to_string(opts.tier)
			<< " | Seed: " << opts.seed << "\n";
		if (total_games > 0)
		{
			std::cout << std::fixed << std::setprecision(2)
				<< "Average turns/game: "
				<< (static_cast<double>(total_turns) / static_cast<double>(total_games))
				<< " | Timeouts: " << total_timeouts << "\n\n";
		}

		// Per-deck summary
		std::cout << "Per-Deck Summary:\n";
		std::cout << std::left << std::setw(4) << "#"
			<< std::setw(26) << "Deck ID"
			<< std::right << std::setw(12) << "W-L-D"
			<< std::setw(9) << "Win%"
			<< std::setw(9) << "AvgTrn"
			<< "  Status\n";
		std::cout << std::string(70, '-') << "\n";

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
				<< std::setw(8) << (ds.win_rate() * 100.0) << "%"
				<< std::setw(9) << ds.avg_turns();
			if (is_outlier(ds))
			{
				outliers.push_back(i);
				std::cout << "  OUTLIER (" << (ds.win_rate() < 0.25 ? "LOW" : "HIGH") << ")";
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
				const int wins = (i < j) ? ps.wins_i : ps.wins_j;
				const int pct = ps.total_games > 0
					? static_cast<int>((wins * 100 + ps.total_games / 2) / ps.total_games)
					: 0;
				std::cout << std::right << std::setw(4) << pct << "%";
			}
			std::cout << "\n";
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
	}
}

int main(int argc, char** argv)
{
	try
	{
		const CliOptions opts = parse_args(argc, argv);
		const manaclub::world::PackData pack = manaclub::game::load_pack_from_directory(opts.pack_dir);
		const manaclub::rules::CardCatalog catalog(pack.cards);
		const std::size_t n = pack.decks.size();

		std::vector<std::vector<std::string>> expanded_decks;
		expanded_decks.reserve(n);
		for (const manaclub::world::DeckDef& deck : pack.decks)
		{
			expanded_decks.push_back(manaclub::world::expand_deck(deck));
		}

		std::vector<std::vector<PairStats>> matrix(n, std::vector<PairStats>(n));
		std::vector<DeckStats> deck_stats(n);
		int total_games = 0;
		std::uint64_t total_turns = 0;
		int total_timeouts = 0;

		std::uint64_t game_counter = 0;
		for (std::size_t i = 0; i < n; ++i)
		{
			for (std::size_t j = i + 1; j < n; ++j)
			{
				PairStats& ps = matrix[i][j];
				for (int g = 0; g < opts.games_per_pair; ++g)
				{
					const bool swap_seats = (g % 2) == 1;
					const std::size_t p0 = swap_seats ? j : i;
					const std::size_t p1 = swap_seats ? i : j;
					const std::uint64_t game_seed = mix_seed(opts.seed, game_counter++);
					const GameOutcome outcome = run_game(
						pack,
						catalog,
						expanded_decks[p0],
						expanded_decks[p1],
						game_seed,
						opts.tier);

					++ps.total_games;
					ps.total_turns += static_cast<std::uint64_t>(outcome.turns);
					++total_games;
					total_turns += static_cast<std::uint64_t>(outcome.turns);
					++deck_stats[i].games;
					++deck_stats[j].games;
					deck_stats[i].total_turns += static_cast<std::uint64_t>(outcome.turns);
					deck_stats[j].total_turns += static_cast<std::uint64_t>(outcome.turns);

					if (outcome.timed_out)
					{
						++ps.timeouts;
						++deck_stats[i].timeouts;
						++deck_stats[j].timeouts;
						++total_timeouts;
					}

					if (outcome.winner < 0)
					{
						++ps.draws;
						++deck_stats[i].draws;
						++deck_stats[j].draws;
					}
					else
					{
						const std::size_t winner_deck = (outcome.winner == 0) ? p0 : p1;
						if (winner_deck == i)
						{
							++ps.wins_i;
							++deck_stats[i].wins;
							++deck_stats[j].losses;
						}
						else
						{
							++ps.wins_j;
							++deck_stats[j].wins;
							++deck_stats[i].losses;
						}
					}
				}
			}
		}

		if (opts.json_output)
		{
			write_json_report(pack, opts, matrix, deck_stats, total_games, total_turns, total_timeouts);
		}
		else
		{
			write_text_report(pack, opts, matrix, deck_stats, total_games, total_turns, total_timeouts);
		}
		return 0;
	}
	catch (const std::exception& err)
	{
		std::cerr << "ManaClubBalanceTool error: " << err.what() << "\n";
		return 1;
	}
}
