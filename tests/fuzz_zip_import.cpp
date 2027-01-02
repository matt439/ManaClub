#include "tests/fuzz_common.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
#if defined(MANACLUB_FUZZ_ZIP_IMPORT)
	if (data == nullptr || size == 0u)
	{
		return 0;
	}
	static const manaclub::fuzz::TempPackDir fuzz_zip_dir("libfuzzer_zip");
	const std::string_view payload(reinterpret_cast<const char*>(data), size);
	manaclub::fuzz::fuzz_zip_import(payload, fuzz_zip_dir.path() / "packs");
#else
	(void)data;
	(void)size;
#endif
	return 0;
}
