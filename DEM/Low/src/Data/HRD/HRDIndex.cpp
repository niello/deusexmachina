#include "HRDIndex.h"
#include <Data/HRD/HRDTypes.h>
#include <System/System.h>
#include <System/CPU.h>
#include <algorithm>
#include <bit>
#include <cstring>
#include "HRDFirstPass.inl"

// Set in CMake
#ifndef DEM_CPU_PCLMULQDQ
#define DEM_CPU_PCLMULQDQ 0
#endif

namespace DEM::HRD
{

template<bool SSSE3>
struct CSimd128
{
	using TReg = __m128i;

	static constexpr int  Size = 16;
	static constexpr bool HasShuffle = SSSE3;
	static constexpr bool HasPCLMULQDQ = SSSE3 && DEM_CPU_PCLMULQDQ;

	// For blocks with strings the way of WriteEntries for many entries goes first in the machine code. Strings of medium length
	// are indexed faster then.
	static constexpr bool ManyEntriesFirstInStrings = true;

	// Limits of WriteEntries. Other values are not measured for these versions.
	static constexpr int FewEntries = 4;
	static constexpr int FewEntriesInStrings = 4;

	DEM_FORCE_INLINE static TReg Zero() { return _mm_setzero_si128(); }
	DEM_FORCE_INLINE static TReg Fill(int c) { return _mm_set1_epi8(static_cast<char>(c)); }
	DEM_FORCE_INLINE static TReg Load(const char* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); }
	DEM_FORCE_INLINE static TReg And(TReg a, TReg b) { return _mm_and_si128(a, b); }
	DEM_FORCE_INLINE static TReg AndNot(TReg Not, TReg a) { return _mm_andnot_si128(Not, a); }
	DEM_FORCE_INLINE static TReg Or(TReg a, TReg b) { return _mm_or_si128(a, b); }
	DEM_FORCE_INLINE static TReg Xor(TReg a, TReg b) { return _mm_xor_si128(a, b); }
	DEM_FORCE_INLINE static TReg AddSat(TReg a, TReg b) { return _mm_adds_epu8(a, b); }
	DEM_FORCE_INLINE static TReg SubSat(TReg a, TReg b) { return _mm_subs_epu8(a, b); }
	DEM_FORCE_INLINE static TReg Equal(TReg a, TReg b) { return _mm_cmpeq_epi8(a, b); }
	DEM_FORCE_INLINE static TReg HighNibbles(TReg a) { return _mm_and_si128(_mm_srli_epi16(a, 4), _mm_set1_epi8(0x0F)); }
	DEM_FORCE_INLINE static uint32_t Mask(TReg a) { return static_cast<uint32_t>(_mm_movemask_epi8(a)); }

	DEM_FORCE_INLINE static TReg InRange(TReg a, char First, char Last)
	{
		const TReg Offset = _mm_sub_epi8(a, _mm_set1_epi8(First));
		return _mm_cmpeq_epi8(_mm_min_epu8(Offset, _mm_set1_epi8(static_cast<char>(Last - First))), Offset);
	}

	DEM_FORCE_INLINE static TReg Lookup(const uint8_t (&Table)[16], TReg Indices)
	{
		return _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(Table)), Indices);
	}

	// The register that starts Count bytes earlier in the text
	template<int Count>
	DEM_FORCE_INLINE static TReg Before(TReg a, TReg Prev) { return _mm_alignr_epi8(a, Prev, 16 - Count); }

	// Is each of the escaped characters allowed after a backslash. Only for the version without a shuffle, others check all at once.
	static bool AreEscapesValid(const char* pBlock, uint64_t Escaped)
	{
		uint8_t Classes = Char_Escape;
		for (; Escaped; Escaped &= Escaped - 1) Classes &= ClassOf(pBlock[LowestBit(Escaped)]);
		return Classes != 0;
	}

	// 32-bit offsets
	DEM_FORCE_INLINE static uint32_t CountBits(uint64_t Bits) { return static_cast<uint32_t>(std::popcount(Bits)); }
	DEM_FORCE_INLINE static uint64_t ClearLowestBit(uint64_t Bits) { return Bits & (Bits - 1); }

	// With _mm_set1_epi32 MSVC fills a register again for each byte of bits instead of adding 8 to the filled one
	DEM_FORCE_INLINE static TReg FillOffsets(uint32_t Offset) { return _mm_shuffle_epi32(_mm_cvtsi32_si128(static_cast<int>(Offset)), 0); }
	DEM_FORCE_INLINE static TReg NextOffsets(TReg Offsets) { return _mm_add_epi32(Offsets, _mm_set1_epi32(8)); }

	DEM_FORCE_INLINE static void WriteOffsets(uint32_t* pOut, TReg Base, uint8_t Bits)
	{
		const __m128i Positions = _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(BitPositions[Bits].data())), _mm_setzero_si128());
		_mm_storeu_si128(reinterpret_cast<__m128i*>(pOut), _mm_add_epi32(_mm_unpacklo_epi16(Positions, _mm_setzero_si128()), Base));
		_mm_storeu_si128(reinterpret_cast<__m128i*>(pOut + 4), _mm_add_epi32(_mm_unpackhi_epi16(Positions, _mm_setzero_si128()), Base));
	}
};

// All versions give the same result, only the speed is different

using FBuildEntries = decltype(&BuildEntriesAVX2);

#if defined(__AVX2__)

static constexpr FBuildEntries BuildBest = &BuildEntriesAVX2;

#else

// The version for CPUs without AVX2 that needs no check of the CPU. Any CPU with AVX has SSSE3 and PCLMULQDQ.
#if defined(__AVX__) || defined(__SSSE3__)
static constexpr FBuildEntries BuildBaseline = &BuildEntries<CSimd128<true>>;
#else
static constexpr FBuildEntries BuildBaseline = &BuildEntries<CSimd128<false>>;
#endif

static FBuildEntries SelectBest()
{
	const ::Sys::CCPUFeatures& CPU = ::Sys::GetCPUFeatures();
	if (CPU.AVX2 && CPU.BMI1 && CPU.PCLMULQDQ && CPU.POPCNT) return &BuildEntriesAVX2;
#if defined(_MSC_VER) && !defined(__clang__)
	return (CPU.SSSE3 && (CPU.PCLMULQDQ || !DEM_CPU_PCLMULQDQ)) ? &BuildEntries<CSimd128<true>> : BuildBaseline;
#else
	// Other compilers allow only instructions that the build targets, unless the code is marked as in HRDFirstPassAVX2.cpp
	return BuildBaseline;
#endif
}
//---------------------------------------------------------------------

// Selected once at startup, so HRD can't be read by constructors of global objects
static FBuildEntries BuildBest = SelectBest();

#endif
//---------------------------------------------------------------------

// When strings are decoded, this is how many characters are read and written at once
static constexpr ptrdiff_t DecodeBlock = 32;

// Each string has its own place in the array, no matter in what order and how many times strings are read. Places are at least
// DecodeBlock apart from each other, because every string has two entries.
static constexpr size_t DecodedPerEntry = DecodeBlock / 2;

// Offsets must stay below EscapesMark, and in 32-bit builds the size of the array for decoded strings must not overflow
static constexpr uint64_t MaxLength = std::min<uint64_t>(EscapesMark - 64, SIZE_MAX / 32);

bool CIndex::Build(const char* pText, size_t Length, bool Trusted)
{
	n_assert_dbg(!pText[Length]);

	if (Length > MaxLength) return false;
	if (_Capacity < Length + 16)
	{
		_Capacity = Length + 16;
		_Entries = std::make_unique_for_overwrite<uint32_t[]>(_Capacity); // Not zeroed, the first pass writes every entry that is read
	}

	_pText = pText;
	_TextLength = Length;
	bool HasEscapes = false;
	const uint32_t* const pEnd = BuildBest(pText, Length, _Entries.get(), HasEscapes, Trusted);
	if (!pEnd) return false;

	_Count = pEnd - _Entries.get();
	if (HasEscapes)
	{
		const size_t Size = Length + _Count * DecodedPerEntry + 3 * DecodeBlock;
		if (_DecodedCapacity < Size)
		{
			_DecodedCapacity = Size;
			_Decoded = std::make_unique_for_overwrite<char[]>(Size);
		}
	}
	return true;
}
//---------------------------------------------------------------------

#if !DEM_HRD_CHECK_ESCAPES
bool CIndex::AreEscapesValid(const uint32_t* pEntry) const
{
	// A backslash can't be the last character, it would escape the closing quote
	const char* p = _pText + pEntry[0] + 1;
	const char* const pEnd = _pText + (pEntry[1] & ~EscapesMark);
	while ((p = static_cast<const char*>(std::memchr(p, '\\', pEnd - p))))
	{
		if (!(ClassOf(p[1]) & Char_Escape)) return false;
		p += 2;
	}
	return true;
}
//---------------------------------------------------------------------
#endif

// Only for strings with EscapesMark
void CIndex::DecodeString(const uint32_t* pEntry, std::string_view& Out) const
{
	const char* p = _pText + pEntry[0] + 1;
	const char* pEnd = _pText + (pEntry[1] & ~EscapesMark);
	const char* pReadEnd = _pText + _TextLength;
	char* const pOut = _Decoded.get() + pEntry[0] + (pEntry - _Entries.get()) * DecodedPerEntry;

	char* pDst = pOut;
	while (true)
	{
		if (pReadEnd - p < DecodeBlock) [[unlikely]]
		{
			// The text ends here, continue with a padded copy in the end of the array
			const auto Left = pEnd - p;
			char* const pPadded = _Decoded.get() + _TextLength + _Count * DecodedPerEntry + DecodeBlock;
			std::memset(pPadded, 0, 2 * DecodeBlock);
			std::memcpy(pPadded, p, Left);
			p = pPadded;
			pEnd = p + Left;
			pReadEnd = p + 2 * DecodeBlock;
		}

		const __m128i Backslash = _mm_set1_epi8('\\');
		const __m128i First = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
		const __m128i Second = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 16));
		const uint32_t Mask = _mm_movemask_epi8(_mm_cmpeq_epi8(First, Backslash)) | (static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(Second, Backslash))) << 16);
		const auto Count = static_cast<ptrdiff_t>(LowestBit(Mask | (1ull << DecodeBlock)));
		_mm_storeu_si128(reinterpret_cast<__m128i*>(pDst), First);
		_mm_storeu_si128(reinterpret_cast<__m128i*>(pDst + 16), Second);
		if (Count >= pEnd - p) break;
		p += Count;
		pDst += Count;
		if (!Mask) continue;

		// A search after each escape is slow when several of them go in a row
		do
		{
			const char c = p[1];
			p += 2;
			if (c == '\r' || c == '\n') [[unlikely]]
			{
				if (c == '\r' && p < pEnd && *p == '\n') ++p;
				while (p < pEnd && (*p == ' ' || *p == '\t')) ++p;
			}
			else *pDst++ = EscapedChars[static_cast<uint8_t>(c)];
		}
		while (p < pEnd && *p == '\\');
	}
	SetString(Out, pOut, pDst + (pEnd - p) - pOut);
}
//---------------------------------------------------------------------

}
