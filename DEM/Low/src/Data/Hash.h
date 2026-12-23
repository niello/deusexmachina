#pragma once
#include <StdCfg.h>
#include <bit>
#include <concepts>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

// Hash functions, all 64-bit. Value hashes (integers, enums, pointers) are good in both low and high bits.

namespace DEM::Utils
{

struct CProduct128
{
	uint64_t Lo;
	uint64_t Hi;
};

namespace Detail
{

DEM_FORCE_INLINE constexpr CProduct128 Multiply128Portable(uint64_t a, uint64_t b)
{
	const uint64_t aLo = a & 0xffffffffu, aHi = a >> 32, bLo = b & 0xffffffffu, bHi = b >> 32;
	const uint64_t LoLo = aLo * bLo, HiLo = aHi * bLo, LoHi = aLo * bHi, HiHi = aHi * bHi;
	const uint64_t Cross = (LoLo >> 32) + (HiLo & 0xffffffffu) + LoHi;
	return { (Cross << 32) | (LoLo & 0xffffffffu), HiHi + (HiLo >> 32) + (Cross >> 32) };
}

template<size_t Size>
DEM_FORCE_INLINE constexpr uint64_t ReadLittleEndian(const char* p)
{
	if constexpr (std::endian::native == std::endian::little)
	{
		if (!std::is_constant_evaluated())
		{
			std::conditional_t<Size == 8, uint64_t, uint32_t> Value;
			std::memcpy(&Value, p, Size);
			return Value;
		}
	}

	uint64_t Value = 0;
	for (size_t i = 0; i < Size; ++i)
		Value |= static_cast<uint64_t>(static_cast<uint8_t>(p[i])) << (8 * i);
	return Value;
}

DEM_FORCE_INLINE constexpr uint64_t Read64(const char* p) { return ReadLittleEndian<8>(p); }
DEM_FORCE_INLINE constexpr uint64_t Read32(const char* p) { return ReadLittleEndian<4>(p); }
DEM_FORCE_INLINE constexpr uint64_t ReadByte(const char* p) { return static_cast<uint8_t>(*p); }

constexpr uint64_t RapidSecret[8] =
{
	0x2d358dccaa6c78a5ull, 0x8bb84b93962eacc9ull, 0x4b33a62ed433d4a3ull, 0x4d5a2da51de1aa47ull,
	0xa0761d6478bd642full, 0xe7037ed1a0b428dbull, 0x90ed1765281c388cull, 0xaaaaaaaaaaaaaaaaull
};

}

DEM_FORCE_INLINE constexpr CProduct128 Multiply128(uint64_t a, uint64_t b)
{
	if (std::is_constant_evaluated()) return Detail::Multiply128Portable(a, b);

#if defined(_MSC_VER) && defined(_M_X64)
	// A scalar, because MSVC keeps the result on the stack when given the address of its member
	uint64_t Hi;
	const uint64_t Lo = _umul128(a, b, &Hi);
	return { Lo, Hi };
#elif defined(_MSC_VER) && defined(_M_ARM64)
	return { a * b, __umulh(a, b) };
#elif defined(__SIZEOF_INT128__)
	const unsigned __int128 Product = static_cast<unsigned __int128>(a) * b;
	return { static_cast<uint64_t>(Product), static_cast<uint64_t>(Product >> 64) };
#else
	return Detail::Multiply128Portable(a, b);
#endif
}
//---------------------------------------------------------------------

// Low and high halves of the 128-bit product, xored
DEM_FORCE_INLINE constexpr uint64_t FoldedMultiply(uint64_t a, uint64_t b)
{
	const auto Product = Multiply128(a, b);
	return Product.Lo ^ Product.Hi;
}
//---------------------------------------------------------------------

// Port of rapidhash V3, the default variant with seed 0. Gives the same results as rapidhash(pData, Length) from
// https://github.com/Nicoshev/rapidhash on every platform, because input is read as little-endian.
//
// rapidhash: Copyright (C) 2025 Nicolas De Carli. Based on wyhash by Wang Yi.
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
// documentation files (the "Software"), to deal in the Software without restriction, including without limitation
// the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
// permit persons to whom the Software is furnished to do so, subject to the following conditions:
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of
// the Software.
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
// WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
// OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
DEM_FORCE_INLINE constexpr uint64_t Hash(const char* p, size_t Length)
{
	using Detail::Read64, Detail::Read32, Detail::ReadByte;
	const auto& s = Detail::RapidSecret;
	// The seed mix of rapidhash for seed 0
	constexpr uint64_t SeedMix = FoldedMultiply(Detail::RapidSecret[2], Detail::RapidSecret[1]);
	uint64_t Seed = SeedMix;
	uint64_t a = 0, b = 0;
	size_t i = Length;
	if (Length <= 16)
	{
		if (Length >= 4)
		{
			Seed ^= Length;
			if (Length >= 8)
			{
				a = Read64(p);
				b = Read64(p + Length - 8);
			}
			else
			{
				a = Read32(p);
				b = Read32(p + Length - 4);
			}
		}
		else if (Length > 0)
		{
			a = (ReadByte(p) << 45) | ReadByte(p + Length - 1);
			b = ReadByte(p + (Length >> 1));
		}
	}
	else
	{
		if (i > 112)
		{
			uint64_t See1 = Seed, See2 = Seed, See3 = Seed, See4 = Seed, See5 = Seed, See6 = Seed;
			do
			{
				Seed = FoldedMultiply(Read64(p) ^ s[0], Read64(p + 8) ^ Seed);
				See1 = FoldedMultiply(Read64(p + 16) ^ s[1], Read64(p + 24) ^ See1);
				See2 = FoldedMultiply(Read64(p + 32) ^ s[2], Read64(p + 40) ^ See2);
				See3 = FoldedMultiply(Read64(p + 48) ^ s[3], Read64(p + 56) ^ See3);
				See4 = FoldedMultiply(Read64(p + 64) ^ s[4], Read64(p + 72) ^ See4);
				See5 = FoldedMultiply(Read64(p + 80) ^ s[5], Read64(p + 88) ^ See5);
				See6 = FoldedMultiply(Read64(p + 96) ^ s[6], Read64(p + 104) ^ See6);
				p += 112;
				i -= 112;
			}
			while (i > 112);
			Seed ^= See1 ^ See2 ^ See3 ^ See4 ^ See5 ^ See6;
		}
		if (i > 16)
		{
			Seed = FoldedMultiply(Read64(p) ^ s[2], Read64(p + 8) ^ Seed);
			if (i > 32)
			{
				Seed = FoldedMultiply(Read64(p + 16) ^ s[2], Read64(p + 24) ^ Seed);
				if (i > 48)
				{
					Seed = FoldedMultiply(Read64(p + 32) ^ s[1], Read64(p + 40) ^ Seed);
					if (i > 64)
					{
						Seed = FoldedMultiply(Read64(p + 48) ^ s[1], Read64(p + 56) ^ Seed);
						if (i > 80)
						{
							Seed = FoldedMultiply(Read64(p + 64) ^ s[2], Read64(p + 72) ^ Seed);
							if (i > 96)
								Seed = FoldedMultiply(Read64(p + 80) ^ s[1], Read64(p + 88) ^ Seed);
						}
					}
				}
			}
		}
		a = Read64(p + i - 16) ^ i;
		b = Read64(p + i - 8);
	}
	const auto Product = Multiply128(a ^ s[1], b ^ Seed);
	return FoldedMultiply(Product.Lo ^ s[7], Product.Hi ^ s[1] ^ i);
}
//---------------------------------------------------------------------

// FIXME: can't be constexpr until C++26 (static_cast from void* in constant evaluation)
DEM_FORCE_INLINE uint64_t Hash(const void* pData, size_t Length)
{
	return Hash(static_cast<const char*>(pData), Length);
}
//---------------------------------------------------------------------

DEM_FORCE_INLINE constexpr uint64_t Hash(std::string_view Str)
{
	return Hash(Str.data(), Str.size());
}
//---------------------------------------------------------------------

// For string literals, hashes N - 1 chars. Pass a std::string_view for a string in a buffer.
template<size_t N>
DEM_FORCE_INLINE constexpr uint64_t Hash(const char (&Str)[N])
{
	return Hash(Str, N - 1);
}
//---------------------------------------------------------------------

// Zero-extends from the unsigned type of the same width, so the result doesn't depend on signedness
template<typename T> requires (std::is_integral_v<T> && !std::is_same_v<T, bool>) || std::is_enum_v<T>
DEM_FORCE_INLINE constexpr uint64_t Hash(T Value)
{
	constexpr uint64_t GoldenRatio = 0x9E3779B97F4A7C15ull;
	return FoldedMultiply(static_cast<std::make_unsigned_t<T>>(Value), GoldenRatio);
}
//---------------------------------------------------------------------

template<typename T> requires std::is_pointer_v<T>
DEM_FORCE_INLINE uint64_t Hash(T Ptr)
{
	static_assert(!std::is_same_v<std::remove_cv_t<std::remove_pointer_t<T>>, char>,
		"A char pointer is ambiguous: pass std::string_view(p) to hash the contents or static_cast<const void*>(p) to hash the address");
	return Hash(reinterpret_cast<uintptr_t>(Ptr));
}
//---------------------------------------------------------------------

// Order-sensitive. Takes hashes or raw integers. A Value equal to ValueMask zeroes the result.
DEM_FORCE_INLINE constexpr uint64_t HashCombine(uint64_t Seed, uint64_t Value)
{
	// Scalar copies, which compilers emit as immediates even without optimization, unlike array elements
	constexpr uint64_t SeedMask = Detail::RapidSecret[4], ValueMask = Detail::RapidSecret[5];
	return FoldedMultiply(Seed ^ SeedMask, Value ^ ValueMask);
}
//---------------------------------------------------------------------

// Hasher for std containers keyed by integers, enums, pointers or smart pointers. Returns size_t, as containers require.
struct CHash
{
	template<typename T>
	DEM_FORCE_INLINE size_t operator()(const T& Value) const noexcept
	{
		if constexpr (requires { { Value.get() } -> std::convertible_to<const volatile void*>; })
			return static_cast<size_t>(Hash(Value.get()));
		else
			return static_cast<size_t>(Hash(Value));
	}
};
//---------------------------------------------------------------------

// Transparent hasher: lets unordered containers with std::string keys look up by std::string_view without a temporary string
struct CStringHash
{
	using is_transparent = void;
	DEM_FORCE_INLINE size_t operator()(std::string_view Str) const noexcept { return std::hash<std::string_view>{}(Str); }
};
//---------------------------------------------------------------------

}

namespace DEM::Literals
{

DEM_FORCE_INLINE constexpr auto operator ""_hash(const char* pData, size_t Length)
{
	return DEM::Utils::Hash(pData, Length);
}
//---------------------------------------------------------------------

}
