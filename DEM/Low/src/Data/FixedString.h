#pragma once
#include <algorithm>
#include <cstddef>
#include <string_view>

namespace Data
{

template<size_t N>
struct CFixedString
{
	char Data[N] {};

	constexpr CFixedString() = default;
	constexpr CFixedString(const char (&Str)[N]) { std::copy_n(Str, N, Data); }

	constexpr std::string_view View() const { return { Data, N - 1 }; }
};

}
