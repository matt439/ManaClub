#pragma once

#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>

namespace manaclub::rules
{
using CompactSortLessFn = bool (*)(const void* a, const void* b, const void* ctx);
using CompactSortSwapFn = void (*)(void* a, void* b);

void compact_sort_raw(void* base, std::size_t count, std::size_t elem_size,
					  CompactSortLessFn less_fn, CompactSortSwapFn swap_fn, const void* ctx);

void compact_stable_sort_raw(void* base, std::size_t count, std::size_t elem_size,
							 CompactSortLessFn less_fn, CompactSortSwapFn swap_fn, const void* ctx);

namespace compact_sort_detail
{
	template <typename Value> void swap_erased(void* a, void* b)
	{
		using std::swap;
		swap(*static_cast<Value*>(a), *static_cast<Value*>(b));
	}

	template <typename Value, typename Less>
	bool less_erased(const void* a, const void* b, const void* ctx)
	{
		return (*static_cast<const Less*>(ctx))(*static_cast<const Value*>(a),
												*static_cast<const Value*>(b));
	}
} // namespace compact_sort_detail

template <std::contiguous_iterator It, typename Less>
void compact_sort(It first, It last, Less&& less)
{
	const auto diff = last - first;
	if (diff <= 1)
	{
		return;
	}
	using Value = std::remove_cv_t<std::iter_value_t<It>>;
	if constexpr (std::is_function_v<std::remove_reference_t<Less>>)
	{
		using FnPtr = std::decay_t<Less>;
		FnPtr fn_ptr = &less;
		compact_sort_raw(static_cast<void*>(std::to_address(first)), static_cast<std::size_t>(diff),
						 sizeof(Value), &compact_sort_detail::less_erased<Value, FnPtr>,
						 &compact_sort_detail::swap_erased<Value>,
						 static_cast<const void*>(&fn_ptr));
	}
	else
	{
		using LessFn = std::remove_cvref_t<Less>;
		compact_sort_raw(static_cast<void*>(std::to_address(first)), static_cast<std::size_t>(diff),
						 sizeof(Value), &compact_sort_detail::less_erased<Value, LessFn>,
						 &compact_sort_detail::swap_erased<Value>,
						 static_cast<const void*>(std::addressof(less)));
	}
}

template <std::contiguous_iterator It> void compact_sort(It first, It last)
{
	compact_sort(first, last, std::less<>{});
}

template <std::contiguous_iterator It, typename Less>
void compact_stable_sort(It first, It last, Less&& less)
{
	const auto diff = last - first;
	if (diff <= 1)
	{
		return;
	}
	using Value = std::remove_cv_t<std::iter_value_t<It>>;
	if constexpr (std::is_function_v<std::remove_reference_t<Less>>)
	{
		using FnPtr = std::decay_t<Less>;
		FnPtr fn_ptr = &less;
		compact_stable_sort_raw(static_cast<void*>(std::to_address(first)),
								static_cast<std::size_t>(diff), sizeof(Value),
								&compact_sort_detail::less_erased<Value, FnPtr>,
								&compact_sort_detail::swap_erased<Value>,
								static_cast<const void*>(&fn_ptr));
	}
	else
	{
		using LessFn = std::remove_cvref_t<Less>;
		compact_stable_sort_raw(static_cast<void*>(std::to_address(first)),
								static_cast<std::size_t>(diff), sizeof(Value),
								&compact_sort_detail::less_erased<Value, LessFn>,
								&compact_sort_detail::swap_erased<Value>,
								static_cast<const void*>(std::addressof(less)));
	}
}

template <std::contiguous_iterator It> void compact_stable_sort(It first, It last)
{
	compact_stable_sort(first, last, std::less<>{});
}
} // namespace manaclub::rules
