#pragma once

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <system_error>

namespace manaclub::game
{
// Stack-allocated, NUL-terminated, zero-allocation text buffer with safe
// truncation and std::to_chars integer formatting.
template <std::size_t Capacity = 64u>
class FixedText
{
	static_assert(Capacity >= 2u, "FixedText requires room for at least 1 character plus NUL.");

public:
	static constexpr std::size_t buffer_size = Capacity;
	static constexpr std::size_t max_length = Capacity - 1u;

	constexpr FixedText() noexcept = default;

	explicit constexpr FixedText(std::string_view initial) noexcept
	{
		(void)this->append(initial);
	}

	static FixedText from_int(std::int64_t value) noexcept
	{
		FixedText out;
		(void)out.append_int(value);
		return out;
	}

	static FixedText from_uint(std::uint64_t value) noexcept
	{
		FixedText out;
		(void)out.append_uint(value);
		return out;
	}

	constexpr void clear() noexcept
	{
		this->size_ = 0u;
		this->buf_[0] = '\0';
	}

	constexpr bool empty() const noexcept
	{
		return this->size_ == 0u;
	}

	constexpr std::size_t size() const noexcept
	{
		return this->size_;
	}

	constexpr std::size_t capacity() const noexcept
	{
		return max_length;
	}

	constexpr const char* c_str() const noexcept
	{
		return this->buf_.data();
	}

	constexpr const char* data() const noexcept
	{
		return this->buf_.data();
	}

	constexpr std::string_view view() const noexcept
	{
		return std::string_view(this->buf_.data(), this->size_);
	}

	constexpr operator std::string_view() const noexcept
	{
		return this->view();
	}

	constexpr bool append(char ch) noexcept
	{
		if (this->size_ >= max_length)
		{
			return false;
		}
		this->buf_[this->size_++] = ch;
		this->buf_[this->size_] = '\0';
		return true;
	}

	constexpr bool append(std::string_view text) noexcept
	{
		const std::size_t remaining = max_length - this->size_;
		const std::size_t to_copy = (text.size() < remaining) ? text.size() : remaining;
		for (std::size_t i = 0u; i < to_copy; ++i)
		{
			this->buf_[this->size_ + i] = text[i];
		}
		this->size_ += to_copy;
		this->buf_[this->size_] = '\0';
		return to_copy == text.size();
	}

	bool append_int(std::int64_t value) noexcept
	{
		char* first = this->buf_.data() + this->size_;
		char* last = this->buf_.data() + max_length;
		const std::to_chars_result res = std::to_chars(first, last, value);
		if (res.ec != std::errc{})
		{
			this->buf_[this->size_] = '\0';
			return false;
		}
		this->size_ = static_cast<std::size_t>(res.ptr - this->buf_.data());
		this->buf_[this->size_] = '\0';
		return true;
	}

	bool append_uint(std::uint64_t value) noexcept
	{
		char* first = this->buf_.data() + this->size_;
		char* last = this->buf_.data() + max_length;
		const std::to_chars_result res = std::to_chars(first, last, value);
		if (res.ec != std::errc{})
		{
			this->buf_[this->size_] = '\0';
			return false;
		}
		this->size_ = static_cast<std::size_t>(res.ptr - this->buf_.data());
		this->buf_[this->size_] = '\0';
		return true;
	}

	constexpr FixedText& operator+=(char ch) noexcept
	{
		(void)this->append(ch);
		return *this;
	}

	constexpr FixedText& operator+=(std::string_view text) noexcept
	{
		(void)this->append(text);
		return *this;
	}

private:
	std::array<char, Capacity> buf_{};
	std::size_t size_ = 0u;
};
} // namespace manaclub::game
