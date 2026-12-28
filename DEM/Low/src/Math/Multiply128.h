#pragma once
#include <StdCfg.h>
#include <cstdint>
#include <type_traits>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

// Full product of two 64-bit integers. Not a part of Math.h, which is too heavy for the hash and string ID headers.

namespace Math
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

}
