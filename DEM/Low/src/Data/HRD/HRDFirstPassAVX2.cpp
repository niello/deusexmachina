#include "HRDFirstPass.h"
#include <StdCfg.h>
#include <immintrin.h>
#include <cstring>

// The first pass for CPUs with AVX2. This file is built for them even when the rest of the program is built for older CPUs,
// see the rules in HRDFirstPass.inl. MSVC is told that by an option of this file in CMake. Other compilers are told here,
// after all headers, so that inline functions of headers are built as in other files.
#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("avx2,bmi,popcnt,pclmul"))), apply_to = function)
#elif defined(__GNUC__)
#pragma GCC target("avx2,bmi,popcnt,pclmul")
#endif

namespace DEM::HRD
{
namespace
{

// The shared code calls these. HRDTypes.h has them for other files, here zero is allowed in both.
DEM_FORCE_INLINE uint32_t LowestBit(uint32_t Bits) { return _tzcnt_u32(Bits); }

#if defined(_M_X64) || defined(__x86_64__)
DEM_FORCE_INLINE uint32_t LowestBit(uint64_t Bits) { return static_cast<uint32_t>(_tzcnt_u64(Bits)); }
#else
DEM_FORCE_INLINE uint32_t LowestBit(uint64_t Bits)
{
	const auto Low = static_cast<uint32_t>(Bits);
	return Low ? _tzcnt_u32(Low) : 32 + _tzcnt_u32(static_cast<uint32_t>(Bits >> 32));
}
#endif

DEM_FORCE_INLINE uint32_t LowestBitOrAny(uint64_t Bits) { return LowestBit(Bits); }

}
}

#include "HRDFirstPass.inl"

namespace DEM::HRD
{
namespace
{

struct CSimdAVX2
{
	using TReg = __m256i;

	static constexpr int  Size = 32;
	static constexpr bool HasShuffle = true;
	static constexpr bool HasPCLMULQDQ = true; // Any CPU with AVX2 has it

	// Which way of WriteEntries goes first in the machine code for blocks with strings. Content files are slower here
	// with the other order.
	static constexpr bool ManyEntriesFirstInStrings = false;

	// Limits of WriteEntries, for entries written with a block without strings and with other blocks. Each is a tradeoff
	// between kinds of texts. Higher ones are faster for long numbers, long keys and medium strings, lower ones for
	// long strings, strings with escapes and deep nesting with few entries in a block.
	static constexpr int FewEntries = 8;
	static constexpr int FewEntriesInStrings = 8;

	DEM_FORCE_INLINE static TReg Zero() { return _mm256_setzero_si256(); }
	DEM_FORCE_INLINE static TReg Fill(int c) { return _mm256_set1_epi8(static_cast<char>(c)); }
	DEM_FORCE_INLINE static TReg Load(const char* p) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)); }
	DEM_FORCE_INLINE static TReg And(TReg a, TReg b) { return _mm256_and_si256(a, b); }
	DEM_FORCE_INLINE static TReg AndNot(TReg Not, TReg a) { return _mm256_andnot_si256(Not, a); }
	DEM_FORCE_INLINE static TReg Or(TReg a, TReg b) { return _mm256_or_si256(a, b); }
	DEM_FORCE_INLINE static TReg Xor(TReg a, TReg b) { return _mm256_xor_si256(a, b); }
	DEM_FORCE_INLINE static TReg AddSat(TReg a, TReg b) { return _mm256_adds_epu8(a, b); }
	DEM_FORCE_INLINE static TReg SubSat(TReg a, TReg b) { return _mm256_subs_epu8(a, b); }
	DEM_FORCE_INLINE static TReg Equal(TReg a, TReg b) { return _mm256_cmpeq_epi8(a, b); }
	DEM_FORCE_INLINE static TReg HighNibbles(TReg a) { return _mm256_and_si256(_mm256_srli_epi16(a, 4), _mm256_set1_epi8(0x0F)); }
	DEM_FORCE_INLINE static uint32_t Mask(TReg a) { return static_cast<uint32_t>(_mm256_movemask_epi8(a)); }

	DEM_FORCE_INLINE static TReg Lookup(const uint8_t (&Table)[16], TReg Indices)
	{
		return _mm256_shuffle_epi8(_mm256_broadcastsi128_si256(_mm_loadu_si128(reinterpret_cast<const __m128i*>(Table))), Indices);
	}

	template<int Count>
	DEM_FORCE_INLINE static TReg Before(TReg a, TReg Prev) { return _mm256_alignr_epi8(a, _mm256_permute2x128_si256(Prev, a, 0x21), 16 - Count); }

	// Any CPU with AVX2 has POPCNT and BMI1, and this version is selected only if they are there.
#if defined(_M_X64) || defined(__x86_64__)
	DEM_FORCE_INLINE static uint32_t CountBits(uint64_t Bits) { return static_cast<uint32_t>(_mm_popcnt_u64(Bits)); }
	DEM_FORCE_INLINE static uint64_t ClearLowestBit(uint64_t Bits) { return _blsr_u64(Bits); }
#else
	DEM_FORCE_INLINE static uint32_t CountBits(uint64_t Bits)
	{
		return static_cast<uint32_t>(_mm_popcnt_u32(static_cast<uint32_t>(Bits)) + _mm_popcnt_u32(static_cast<uint32_t>(Bits >> 32)));
	}

	DEM_FORCE_INLINE static uint64_t ClearLowestBit(uint64_t Bits) { return Bits & (Bits - 1); }
#endif

	// With _mm256_set1_epi32 MSVC fills a register again for each byte of bits instead of adding 8 to the filled one
	DEM_FORCE_INLINE static TReg FillOffsets(uint32_t Offset) { return _mm256_broadcastd_epi32(_mm_cvtsi32_si128(static_cast<int>(Offset))); }
	DEM_FORCE_INLINE static TReg NextOffsets(TReg Offsets) { return _mm256_add_epi32(Offsets, _mm256_set1_epi32(8)); }

	DEM_FORCE_INLINE static void WriteOffsets(uint32_t* pOut, TReg Base, uint8_t Bits)
	{
		// Read directly, the functions of the table are for the SSE versions
		const __m128i Positions = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(BitPositions.Rows[Bits].Bytes));
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(pOut), _mm256_add_epi32(_mm256_cvtepu8_epi32(Positions), Base));
	}
};

}

uint32_t* BuildEntriesAVX2(const char* pText, size_t Length, uint32_t* pOut, bool& HasEscapes, bool Trusted)
{
	return BuildEntries<CSimdAVX2>(pText, Length, pOut, HasEscapes, Trusted);
}
//---------------------------------------------------------------------

}

#if defined(__clang__)
#pragma clang attribute pop
#endif
