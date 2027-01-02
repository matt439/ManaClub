#include "tests/fuzz_common.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

#if !defined(MANACLUB_DEMO_PACK_DIR)
#error "MANACLUB_DEMO_PACK_DIR must be defined when compiling fuzz_match_replay.cpp."
#endif

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
	if (data == nullptr || size == 0u)
	{
		return 0;
	}
	static const manaclub::world::PackData pack =
		manaclub::game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	static const manaclub::rules::CardCatalog catalog(pack.cards);
	const std::string_view payload(reinterpret_cast<const char*>(data), size);
	manaclub::fuzz::fuzz_match_command_replay(payload, pack, catalog);
	return 0;
}
