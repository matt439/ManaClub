#include "tests/fuzz_common.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

#if !defined(MANACLUB_DEMO_PACK_DIR)
#error "MANACLUB_DEMO_PACK_DIR must be defined when compiling fuzz_deck_code.cpp."
#endif

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
	if (data == nullptr || size == 0u)
	{
		return 0;
	}
	static const manaclub::world::PackData pack =
		manaclub::game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	static const manaclub::world::CampaignSave default_save =
		manaclub::world::make_default_save(pack);
	const std::string_view payload(reinterpret_cast<const char*>(data), size);
	manaclub::fuzz::check_deck_code_no_throw(payload, default_save, pack);
	return 0;
}
