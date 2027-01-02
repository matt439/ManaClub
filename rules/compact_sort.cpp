#include "rules/compact_sort.h"

#include <limits>

namespace manaclub::rules
{
namespace
{
	void* elem_ptr(std::byte* base, std::size_t elem_size, std::size_t idx) noexcept
	{
		return base + (idx * elem_size);
	}

	void reverse_range(std::byte* base, std::size_t elem_size, std::size_t lo, std::size_t hi,
					   CompactSortSwapFn swap_fn)
	{
		while (lo < hi)
		{
			--hi;
			if (lo != hi)
			{
				swap_fn(elem_ptr(base, elem_size, lo), elem_ptr(base, elem_size, hi));
			}
			++lo;
		}
	}

	void rotate_range(std::byte* base, std::size_t elem_size, std::size_t lo, std::size_t mid,
					  std::size_t hi, CompactSortSwapFn swap_fn)
	{
		if (lo == mid || mid == hi)
		{
			return;
		}
		reverse_range(base, elem_size, lo, mid, swap_fn);
		reverse_range(base, elem_size, mid, hi, swap_fn);
		reverse_range(base, elem_size, lo, hi, swap_fn);
	}

	void insertion_sort_range(std::byte* base, std::size_t elem_size, std::size_t lo,
							  std::size_t start, std::size_t hi, CompactSortLessFn less_fn,
							  CompactSortSwapFn swap_fn, const void* ctx)
	{
		for (std::size_t i = start; i < hi; ++i)
		{
			for (std::size_t j = i; j > lo; --j)
			{
				void* cur = elem_ptr(base, elem_size, j);
				void* prev = elem_ptr(base, elem_size, j - 1);
				if (!less_fn(cur, prev, ctx))
				{
					break;
				}
				swap_fn(prev, cur);
			}
		}
	}

	void inplace_merge_range(std::byte* base, std::size_t elem_size, std::size_t lo,
							 std::size_t mid, std::size_t hi, CompactSortLessFn less_fn,
							 CompactSortSwapFn swap_fn, const void* ctx)
	{
		if (lo >= mid || mid >= hi)
		{
			return;
		}
		if ((hi - lo) <= 16)
		{
			insertion_sort_range(base, elem_size, lo, mid, hi, less_fn, swap_fn, ctx);
			return;
		}
		const std::size_t left_len = mid - lo;
		const std::size_t right_len = hi - mid;
		std::size_t first_cut = 0;
		std::size_t second_cut = 0;
		if (left_len > right_len)
		{
			first_cut = lo + (left_len / 2);
			std::size_t l = mid;
			std::size_t r = hi;
			while (l < r)
			{
				const std::size_t m = l + ((r - l) / 2);
				if (less_fn(elem_ptr(base, elem_size, m), elem_ptr(base, elem_size, first_cut),
							ctx))
				{
					l = m + 1;
				}
				else
				{
					r = m;
				}
			}
			second_cut = l;
		}
		else
		{
			second_cut = mid + (right_len / 2);
			std::size_t l = lo;
			std::size_t r = mid;
			while (l < r)
			{
				const std::size_t m = l + ((r - l) / 2);
				if (less_fn(elem_ptr(base, elem_size, second_cut), elem_ptr(base, elem_size, m),
							ctx))
				{
					r = m;
				}
				else
				{
					l = m + 1;
				}
			}
			first_cut = l;
		}
		rotate_range(base, elem_size, first_cut, mid, second_cut, swap_fn);
		const std::size_t new_mid = first_cut + (second_cut - mid);
		inplace_merge_range(base, elem_size, lo, first_cut, new_mid, less_fn, swap_fn, ctx);
		inplace_merge_range(base, elem_size, new_mid, second_cut, hi, less_fn, swap_fn, ctx);
	}

	void stable_sort_range(std::byte* base, std::size_t elem_size, std::size_t lo, std::size_t hi,
						   CompactSortLessFn less_fn, CompactSortSwapFn swap_fn, const void* ctx)
	{
		if ((hi - lo) <= 16)
		{
			insertion_sort_range(base, elem_size, lo, lo + 1, hi, less_fn, swap_fn, ctx);
			return;
		}
		const std::size_t mid = lo + ((hi - lo) / 2);
		stable_sort_range(base, elem_size, lo, mid, less_fn, swap_fn, ctx);
		stable_sort_range(base, elem_size, mid, hi, less_fn, swap_fn, ctx);
		inplace_merge_range(base, elem_size, lo, mid, hi, less_fn, swap_fn, ctx);
	}

	void sift_down(std::byte* base, std::size_t elem_size, std::size_t root, std::size_t end,
				   CompactSortLessFn less_fn, CompactSortSwapFn swap_fn, const void* ctx)
	{
		while (end > 1 && root <= (end - 2) / 2)
		{
			std::size_t child = (root * 2) + 1;
			if ((child + 1) < end && less_fn(elem_ptr(base, elem_size, child),
											 elem_ptr(base, elem_size, child + 1), ctx))
			{
				++child;
			}
			if (!less_fn(elem_ptr(base, elem_size, root), elem_ptr(base, elem_size, child), ctx))
			{
				return;
			}
			swap_fn(elem_ptr(base, elem_size, root), elem_ptr(base, elem_size, child));
			root = child;
		}
	}
} // namespace

void compact_sort_raw(void* base, std::size_t count, std::size_t elem_size,
					  CompactSortLessFn less_fn, CompactSortSwapFn swap_fn, const void* ctx)
{
	if (count <= 1 || base == nullptr || elem_size == 0 || less_fn == nullptr || swap_fn == nullptr)
	{
		return;
	}
	if (count > (std::numeric_limits<std::size_t>::max() / elem_size))
	{
		return;
	}
	auto* bytes = static_cast<std::byte*>(base);
	for (std::size_t i = count / 2; i > 0; --i)
	{
		sift_down(bytes, elem_size, i - 1, count, less_fn, swap_fn, ctx);
	}
	for (std::size_t end = count; end > 1; --end)
	{
		swap_fn(bytes, elem_ptr(bytes, elem_size, end - 1));
		sift_down(bytes, elem_size, 0, end - 1, less_fn, swap_fn, ctx);
	}
}

void compact_stable_sort_raw(void* base, std::size_t count, std::size_t elem_size,
							 CompactSortLessFn less_fn, CompactSortSwapFn swap_fn, const void* ctx)
{
	if (count <= 1 || base == nullptr || elem_size == 0 || less_fn == nullptr || swap_fn == nullptr)
	{
		return;
	}
	if (count > (std::numeric_limits<std::size_t>::max() / elem_size))
	{
		return;
	}
	auto* bytes = static_cast<std::byte*>(base);
	stable_sort_range(bytes, elem_size, 0, count, less_fn, swap_fn, ctx);
}
} // namespace manaclub::rules
