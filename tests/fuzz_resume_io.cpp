#include "tests/fuzz_common.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

#if !defined(MANACLUB_DEMO_PACK_DIR)
#error "MANACLUB_DEMO_PACK_DIR must be defined when compiling fuzz_resume_io.cpp."
#endif

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
	if (data == nullptr || size == 0u)
	{
		return 0;
	}
	static const manaclub::world::PackData pack =
		manaclub::game::load_pack_from_directory(MANACLUB_DEMO_PACK_DIR);
	const std::string_view payload(reinterpret_cast<const char*>(data), size);
	(void)manaclub::fuzz::try_parse_and_validate_resume(payload, pack);
	return 0;
}
