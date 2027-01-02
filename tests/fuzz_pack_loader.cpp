#include "tests/fuzz_common.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
	if (data == nullptr || size == 0u)
	{
		return 0;
	}
	static const manaclub::fuzz::TempPackDir fuzz_pack_dir("libfuzzer_pack_loader");
	const std::string_view payload(reinterpret_cast<const char*>(data), size);
	manaclub::fuzz::fuzz_pack_loader(payload, fuzz_pack_dir);
	return 0;
}
