#include "HRDIndex.h"
#include <Data/HRD/HRDTypes.h>
#include <System/System.h>
#include <algorithm>
#include <bit>
#include <cstring>
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif

// Set in CMake
#ifndef DEM_CPU_PCLMULQDQ
#define DEM_CPU_PCLMULQDQ 0
#endif

namespace DEM::HRD
{

// The same as LowestBit(), but zero is allowed and gives any value
DEM_FORCE_INLINE static uint32_t LowestBitOrAny(uint64_t Bits)
{
#if defined(_MSC_VER) && !defined(__clang__) && DEM_CPU_64
	return static_cast<uint32_t>(_tzcnt_u64(Bits));
#else
	return static_cast<uint32_t>(std::countr_zero(Bits));
#endif
}
//---------------------------------------------------------------------

// Positions of set bits for each value of a byte
alignas(64) static constexpr auto BitPositions = []
{
	std::array<std::array<uint8_t, 8>, 256> Table{};
	for (int i = 0; i < 256; ++i)
		for (int Bit = 0, Count = 0; Bit < 8; ++Bit)
			if (i & (1 << Bit)) Table[i][Count++] = static_cast<uint8_t>(Bit);
	return Table;
}();

// Each bit of the result is a xor of the same bit and all lower ones
template<bool PCLMULQDQ>
DEM_FORCE_INLINE static uint64_t PrefixXor(uint64_t Bits)
{
#if DEM_CPU_64 && (defined(_MSC_VER) || defined(__PCLMUL__))
	if constexpr (PCLMULQDQ)
		return static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_clmulepi64_si128(_mm_cvtsi64_si128(static_cast<int64_t>(Bits)), _mm_set1_epi8(-1), 0)));
#endif
	for (int Shift = 1; Shift < 64; Shift *= 2) Bits ^= Bits << Shift;
	return Bits;
}
//---------------------------------------------------------------------

template<bool SSSE3>
struct CSimd128
{
	using TReg = __m128i;

	static constexpr int  Size = 16;
	static constexpr bool HasShuffle = SSSE3;
	static constexpr bool HasPCLMULQDQ = SSSE3 && DEM_CPU_PCLMULQDQ;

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

	// 32-bit offsets
	DEM_FORCE_INLINE static uint32_t CountBits(uint64_t Bits) { return static_cast<uint32_t>(std::popcount(Bits)); }
	DEM_FORCE_INLINE static uint64_t ClearLowestBit(uint64_t Bits) { return Bits & (Bits - 1); }

	// Not _mm_set1_epi32: with it MSVC fills a register again for each byte of bits instead of adding 8 to the filled one
	DEM_FORCE_INLINE static TReg FillOffsets(uint32_t Offset) { return _mm_shuffle_epi32(_mm_cvtsi32_si128(static_cast<int>(Offset)), 0); }
	DEM_FORCE_INLINE static TReg NextOffsets(TReg Offsets) { return _mm_add_epi32(Offsets, _mm_set1_epi32(8)); }

	DEM_FORCE_INLINE static void WriteOffsets(uint32_t* pOut, TReg Base, uint8_t Bits)
	{
		const __m128i Positions = _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(BitPositions[Bits].data())), _mm_setzero_si128());
		_mm_storeu_si128(reinterpret_cast<__m128i*>(pOut), _mm_add_epi32(_mm_unpacklo_epi16(Positions, _mm_setzero_si128()), Base));
		_mm_storeu_si128(reinterpret_cast<__m128i*>(pOut + 4), _mm_add_epi32(_mm_unpackhi_epi16(Positions, _mm_setzero_si128()), Base));
	}
};

struct CSimdAVX2
{
	using TReg = __m256i;

	static constexpr int  Size = 32;
	static constexpr bool HasShuffle = true;
	static constexpr bool HasPCLMULQDQ = true; // Any CPU with AVX2 has it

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

	// Any CPU with AVX2 has POPCNT and BMI1, and this version is selected only if they are there. In a build for older CPUs MSVC
	// doesn't use them itself, and std::popcount checks the CPU on each call.
#if defined(_MSC_VER) && !defined(__clang__) && DEM_CPU_64
	DEM_FORCE_INLINE static uint32_t CountBits(uint64_t Bits) { return static_cast<uint32_t>(_mm_popcnt_u64(Bits)); }
	DEM_FORCE_INLINE static uint64_t ClearLowestBit(uint64_t Bits) { return _blsr_u64(Bits); }
#else
	DEM_FORCE_INLINE static uint32_t CountBits(uint64_t Bits) { return static_cast<uint32_t>(std::popcount(Bits)); }
	DEM_FORCE_INLINE static uint64_t ClearLowestBit(uint64_t Bits) { return Bits & (Bits - 1); }
#endif

	// Not _mm256_set1_epi32, see CSimd128. In a build for older CPUs MSVC also makes 3 instructions of it.
	DEM_FORCE_INLINE static TReg FillOffsets(uint32_t Offset) { return _mm256_broadcastd_epi32(_mm_cvtsi32_si128(static_cast<int>(Offset))); }
	DEM_FORCE_INLINE static TReg NextOffsets(TReg Offsets) { return _mm256_add_epi32(Offsets, _mm256_set1_epi32(8)); }

	DEM_FORCE_INLINE static void WriteOffsets(uint32_t* pOut, TReg Base, uint8_t Bits)
	{
		const __m128i Positions = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(BitPositions[Bits].data()));
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(pOut), _mm256_add_epi32(_mm256_cvtepu8_epi32(Positions), Base));
	}
};

// A bit for each of 64 characters
struct CBlockMasks
{
	uint64_t Struct = 0;
	uint64_t WordOrStruct = 0;
	uint64_t Known = 0; // Whitespaces, words and structural characters, except the first ones of comments
};

// Adds masks of the register at the offset and of all that follow it. A loop is not unrolled by MSVC, and masks are kept in memory then.
// Returns all these registers combined by OR. Reads one byte after the block.
template<typename TSimd, int Offset = 0>
DEM_FORCE_INLINE static typename TSimd::TReg Analyze(const char* pBlock, CBlockMasks& Masks)
{
	using S = TSimd;
	const auto v = S::Load(pBlock + Offset);
	const auto Next = S::Load(pBlock + Offset + 1);
	const auto IsComment = S::And(S::Equal(v, S::Fill('/')), S::Or(S::Equal(Next, S::Fill('/')), S::Equal(Next, S::Fill('*'))));

	typename S::TReg IsStruct, IsWordOrStruct, IsKnown; // Results are in high bits
	if constexpr (S::HasShuffle)
	{
		// A character belongs to a class if the values for both its nibbles share a bit of this class.
		// Structural characters have bits 0x20 and higher, words 0x04 and higher, whitespaces only lower ones.
		static constexpr uint8_t ByLowNibble[16] = { 0x09, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x58, 0x5A, 0x1A, 0x94, 0x50, 0xB6, 0x14, 0x14 };
		static constexpr uint8_t ByHighNibble[16] = { 0x02, 0x00, 0x45, 0x28, 0x10, 0x88, 0x10, 0x88, 0, 0, 0, 0, 0, 0, 0, 0 };
		const auto Classes = S::And(S::Lookup(ByLowNibble, v), S::Lookup(ByHighNibble, S::HighNibbles(v)));
		const auto IsOtherWord = S::Or(v, S::Equal(v, S::Fill('_'))); // Non-ASCII too

		// Additions set the high bit if the value is not less than the lowest bit of the class
		IsStruct = S::AddSat(Classes, S::Fill(0x80 - 0x20));
		IsWordOrStruct = S::Or(S::AddSat(Classes, S::Fill(0x80 - 0x04)), IsOtherWord);
		IsKnown = S::Or(S::AddSat(Classes, S::Fill(0x80 - 0x01)), IsOtherWord);
	}
	else
	{
		const auto Folded = S::Or(v, S::Fill(0x20)); // Makes letters lowercase and square brackets curly
		const auto IsLetter = S::InRange(Folded, 'a', 'z');
		const auto IsOtherWord = S::Or(S::InRange(v, '-', ':'), S::Or(S::Equal(v, S::Fill('_')), S::Equal(v, S::Fill('+'))));
		const auto IsBracket = S::Or(S::Or(S::Equal(Folded, S::Fill('{')), S::Equal(Folded, S::Fill('}'))), S::InRange(v, '(', ')'));
		IsStruct = S::Or(IsBracket, S::Or(S::Equal(v, S::Fill(',')), S::Equal(v, S::Fill('='))));
		IsWordOrStruct = S::Or(S::Or(S::Or(IsLetter, IsOtherWord), v), IsStruct);
		const auto IsSpace = S::Or(S::Or(S::Equal(v, S::Fill(' ')), S::Equal(v, S::Fill('\t'))), S::Or(S::Equal(v, S::Fill('\n')), S::Equal(v, S::Fill('\r'))));
		IsKnown = S::Or(IsSpace, IsWordOrStruct);
	}

	Masks.Struct |= static_cast<uint64_t>(S::Mask(IsStruct)) << Offset;
	Masks.WordOrStruct |= static_cast<uint64_t>(S::Mask(IsWordOrStruct)) << Offset;
	Masks.Known |= static_cast<uint64_t>(S::Mask(S::AndNot(IsComment, IsKnown))) << Offset;

	if constexpr (Offset + S::Size < 64) return S::Or(v, Analyze<S, Offset + S::Size>(pBlock, Masks));
	else return v;
}
//---------------------------------------------------------------------

struct CQuoteMasks
{
	uint64_t Double = 0;
	uint64_t Single = 0;
	uint64_t Backslash = 0;
};

template<typename TSimd, int Offset = 0>
DEM_FORCE_INLINE static void FindQuotes(const char* pBlock, CQuoteMasks& Masks)
{
	using S = TSimd;
	const auto v = S::Load(pBlock + Offset);
	Masks.Double |= static_cast<uint64_t>(S::Mask(S::Equal(v, S::Fill('"')))) << Offset;
	Masks.Single |= static_cast<uint64_t>(S::Mask(S::Equal(v, S::Fill('\'')))) << Offset;
	Masks.Backslash |= static_cast<uint64_t>(S::Mask(S::Equal(v, S::Fill('\\')))) << Offset;

	if constexpr (Offset + S::Size < 64) FindQuotes<S, Offset + S::Size>(pBlock, Masks);
}
//---------------------------------------------------------------------

// Mask of 64 characters equal to c
template<typename TSimd>
static uint64_t Find(const char* p, char c)
{
	uint64_t Result = 0;
	for (int i = 0; i < 64; i += TSimd::Size)
		Result |= static_cast<uint64_t>(TSimd::Mask(TSimd::Equal(TSimd::Load(p + i), TSimd::Fill(c)))) << i;
	return Result;
}
//---------------------------------------------------------------------

// Returns pEnd if there are no such characters
template<typename TSimd>
DEM_FORCE_INLINE static const char* FindFirst(const char* p, const char* pEnd, char a, char b)
{
	for (; pEnd - p >= TSimd::Size; p += TSimd::Size)
	{
		const auto v = TSimd::Load(p);
		if (const uint32_t Mask = TSimd::Mask(TSimd::Or(TSimd::Equal(v, TSimd::Fill(a)), TSimd::Equal(v, TSimd::Fill(b)))))
			return p + LowestBit(Mask);
	}
	while (p < pEnd && *p != a && *p != b) ++p;
	return p;
}
//---------------------------------------------------------------------

// Takes the position after << and returns the position of the closing >> or nullptr
static const char* FindRawStringEnd(const char* p, const char* pEnd)
{
	while (true)
	{
		p = static_cast<const char*>(std::memchr(p, '>', pEnd - p));
		if (!p || pEnd - p < 2) return nullptr;
		if (p[1] == '>') break;
		++p;
	}
	while (p + 2 < pEnd && p[2] == '>') ++p;
	return p;
}
//---------------------------------------------------------------------

// Takes the position after /* and returns the position after the matching */ or nullptr
template<typename TSimd>
static const char* FindBlockCommentEnd(const char* p, const char* pEnd)
{
	int Level = 1;
	while (true)
	{
		p = FindFirst<TSimd>(p, pEnd, '*', '/');
		if (pEnd - p < 2) return nullptr;
		if (p[0] == '*' && p[1] == '/')
		{
			p += 2;
			if (!--Level) return p;
		}
#if DEM_HRD_NESTED_COMMENTS
		else if (p[0] == '/' && p[1] == '*')
		{
			p += 2;
			++Level;
		}
#endif
		else ++p;
	}
}
//---------------------------------------------------------------------

// John Keiser, Daniel Lemire, "Validating UTF-8 In Less Than One Instruction Per Byte"
template<typename TSimd>
class CUTF8Checker
{
protected:

	using S = TSimd;

	typename S::TReg _Prev = S::Zero();
	typename S::TReg _Errors = S::Zero();
	bool             _PrevHigh = false;

public:

	DEM_FORCE_INLINE void Check(const char* p)
	{
		enum : uint8_t
		{
			TooShort = 0x01, TooLong = 0x02, Overlong3 = 0x04, TooLarge = 0x08, Surrogate = 0x10, Overlong2 = 0x20,
			TooLarge1000 = 0x40, Overlong4 = 0x40, TwoTails = 0x80, Carry = TooShort | TooLong | TwoTails
		};
		static constexpr uint8_t FirstHigh[16] =
		{
			TooLong, TooLong, TooLong, TooLong, TooLong, TooLong, TooLong, TooLong, TwoTails, TwoTails, TwoTails, TwoTails,
			TooShort | Overlong2, TooShort, TooShort | Overlong3 | Surrogate, TooShort | TooLarge | TooLarge1000 | Overlong4
		};
		static constexpr uint8_t Large = Carry | TooLarge | TooLarge1000;
		static constexpr uint8_t FirstLow[16] =
		{
			Carry | Overlong3 | Overlong2 | Overlong4, Carry | Overlong2, Carry, Carry, Carry | TooLarge, Large, Large, Large, Large, Large, Large, Large, Large, Large | Surrogate, Large, Large
		};
		static constexpr uint8_t Tail = TooLong | Overlong2 | TwoTails;
		static constexpr uint8_t SecondHigh[16] =
		{
			TooShort, TooShort, TooShort, TooShort, TooShort, TooShort, TooShort, TooShort,
			Tail | Overlong3 | TooLarge1000 | Overlong4, Tail | Overlong3 | TooLarge, Tail | Surrogate | TooLarge, Tail | Surrogate | TooLarge,
			TooShort, TooShort, TooShort, TooShort
		};

		const auto v = S::Load(p);
		const bool High = S::Mask(v) != 0;
		if (High | _PrevHigh)
		{
			const auto Prev1 = S::template Before<1>(v, _Prev);
			const auto Prev2 = S::template Before<2>(v, _Prev);
			const auto Prev3 = S::template Before<3>(v, _Prev);
			const auto Special = S::And(S::And(
				S::Lookup(FirstHigh, S::HighNibbles(Prev1)),
				S::Lookup(FirstLow, S::And(Prev1, S::Fill(0x0F)))),
				S::Lookup(SecondHigh, S::HighNibbles(v)));
			const auto LongTails = S::Or(S::SubSat(Prev2, S::Fill(0xE0 - 0x80)), S::SubSat(Prev3, S::Fill(0xF0 - 0x80)));
			_Errors = S::Or(_Errors, S::Xor(S::And(LongTails, S::Fill(0x80)), Special));
		}
		_Prev = v;
		_PrevHigh = High;
	}

	bool IsValid() const { return S::Mask(S::Equal(_Errors, S::Zero())) == static_cast<uint32_t>((1ull << S::Size) - 1); }
};

static bool IsUTF8Tail(uint8_t c) { return (c & 0xC0) == 0x80; }
//---------------------------------------------------------------------

// Without shuffles
static bool IsValidUTF8Plain(const char* pText, size_t Length)
{
	const auto* p = reinterpret_cast<const uint8_t*>(pText);
	const uint8_t* const pEnd = p + Length;
	while (true)
	{
		uint32_t High = 0;
		while (pEnd - p >= 16 && !(High = _mm_movemask_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p))))) p += 16;
		if (High) p += LowestBit(High);
		while (p < pEnd && *p < 0x80) ++p;
		if (p == pEnd) return true;

		while (p < pEnd && *p >= 0x80)
		{
			const uint8_t c = *p;
			if (c >= 0xC2 && c <= 0xDF)
			{
				if (pEnd - p < 2 || !IsUTF8Tail(p[1])) return false;
				p += 2;
			}
			else if ((c & 0xF0) == 0xE0)
			{
				if (pEnd - p < 3 || !IsUTF8Tail(p[1]) || !IsUTF8Tail(p[2])) return false;
				if ((c == 0xE0 && p[1] < 0xA0) || (c == 0xED && p[1] > 0x9F)) return false;
				p += 3;
			}
			else if (c >= 0xF0 && c <= 0xF4)
			{
				if (pEnd - p < 4 || !IsUTF8Tail(p[1]) || !IsUTF8Tail(p[2]) || !IsUTF8Tail(p[3])) return false;
				if ((c == 0xF0 && p[1] < 0x90) || (c == 0xF4 && p[1] > 0x8F)) return false;
				p += 4;
			}
			else return false;
		}
	}
}
//---------------------------------------------------------------------

template<typename TSimd>
static bool IsValidUTF8(const char* pText, size_t Length)
{
	if constexpr (!TSimd::HasShuffle) return IsValidUTF8Plain(pText, Length);
	else
	{
		CUTF8Checker<TSimd> Checker;
		size_t Pos = 0;
		for (; Pos + TSimd::Size <= Length; Pos += TSimd::Size) Checker.Check(pText + Pos);

		// A sequence can't continue after the end
		char Tail[2 * TSimd::Size] = {};
		std::memcpy(Tail, pText + Pos, Length - Pos);
		Checker.Check(Tail);
		Checker.Check(Tail + TSimd::Size);
		return Checker.IsValid();
	}
}
//---------------------------------------------------------------------

// Entries for each of 8 bytes of bits. Not a loop: MSVC unrolls one only in a build for AVX2, and without that the first pass
// is up to 20% slower.
template<typename TSimd, int Byte = 0>
DEM_FORCE_INLINE static void WriteBytes(uint32_t* pOut, typename TSimd::TReg Offsets, const uint8_t* pBits, const uint8_t* pStarts)
{
	TSimd::WriteOffsets(pOut + pStarts[Byte], Offsets, pBits[Byte]);
	if constexpr (Byte < 7) WriteBytes<TSimd, Byte + 1>(pOut, TSimd::NextOffsets(Offsets), pBits, pStarts);
}
//---------------------------------------------------------------------

// Writes up to 64 entries. Doesn't branch on the number of bits, which is unpredictable.
template<typename TSimd>
DEM_FORCE_INLINE static uint32_t* WriteEntries(uint32_t* pOut, uint32_t Base, uint64_t Bits)
{
	uint64_t Counts = Bits - ((Bits >> 1) & 0x5555555555555555);
	Counts = (Counts & 0x3333333333333333) + ((Counts >> 2) & 0x3333333333333333);
	Counts = (Counts + (Counts >> 4)) & 0x0F0F0F0F0F0F0F0F;
	const uint64_t Ends = Counts * 0x0101010101010101; // Each byte is a sum of all counts up to it
	const uint32_t Count = static_cast<uint32_t>(Ends >> 56);
	if (Count <= 4)
	{
		// Mostly blocks with parts of long strings
		for (int i = 0; i < 4; ++i)
		{
			pOut[i] = Base + LowestBitOrAny(Bits);
			Bits = TSimd::ClearLowestBit(Bits);
		}
		return pOut + Count;
	}

	const uint64_t Starts = Ends << 8;

	// Loading bytes back from memory is cheaper than extracting them by shifts
	uint8_t BitBytes[8], StartBytes[8];
	std::memcpy(BitBytes, &Bits, 8);
	std::memcpy(StartBytes, &Starts, 8);
	WriteBytes<TSimd>(pOut, TSimd::FillOffsets(Base), BitBytes, StartBytes);
	return pOut + Count;
}
//---------------------------------------------------------------------

static uint64_t BitsFrom(uint32_t Bit) { return Bit < 64 ? (~0ull << Bit) : 0; }
//---------------------------------------------------------------------

// Characters after each odd backslash of a sequence. EscapesNext is the state between blocks.
DEM_FORCE_INLINE static uint64_t FindEscaped(uint64_t Backslash, uint64_t& EscapesNext)
{
	constexpr uint64_t OddBits = 0xAAAAAAAAAAAAAAAA;
	const uint64_t First = EscapesNext;
	const uint64_t Unescaped = Backslash & ~First;
	const uint64_t Series = (((Unescaped << 1) | OddBits) - Unescaped) ^ OddBits; // Carries go through sequences of backslashes
	EscapesNext = (Series & Backslash) >> 63;
	return Series ^ (Backslash | First);
}
//---------------------------------------------------------------------

// Is each of the escaped characters allowed after a backslash
template<typename TSimd>
DEM_NO_INLINE static bool AreEscapesValid(const char* pBlock, uint64_t Escaped)
{
	if constexpr (TSimd::HasShuffle)
	{
		// The same method as in Analyze. A loop over bits is slower, because their number is unpredictable.
		static constexpr uint8_t ByLowNibble[16] = { 0, 0, 0x12, 0, 0x10, 0, 0, 0x02, 0, 0, 0x01, 0, 0x04, 0x01, 0x08, 0 };
		static constexpr uint8_t ByHighNibble[16] = { 0x01, 0, 0x02, 0, 0, 0x04, 0x08, 0x10, 0, 0, 0, 0, 0, 0, 0, 0 };
		uint64_t Invalid = 0;
		for (int i = 0; i < 64; i += TSimd::Size)
		{
			const auto v = TSimd::Load(pBlock + i);
			const auto Classes = TSimd::And(TSimd::Lookup(ByLowNibble, v), TSimd::Lookup(ByHighNibble, TSimd::HighNibbles(v)));
			Invalid |= static_cast<uint64_t>(TSimd::Mask(TSimd::Equal(Classes, TSimd::Zero()))) << i;
		}
		return !(Escaped & Invalid);
	}
	else
	{
		uint8_t Classes = Char_Escape;
		for (; Escaped; Escaped &= Escaped - 1) Classes &= ClassOf(pBlock[LowestBit(Escaped)]);
		return Classes != 0;
	}
}
//---------------------------------------------------------------------

template<typename TSimd, char Quote, int Offset = 0>
DEM_FORCE_INLINE static uint64_t FindQuoteOrBackslash(const char* pBlock, typename TSimd::TReg& Chars)
{
	using S = TSimd;
	const auto v = S::Load(pBlock + Offset);
	Chars = S::Or(Chars, v);
	const uint64_t Found = static_cast<uint64_t>(S::Mask(S::Or(S::Equal(v, S::Fill(Quote)), S::Equal(v, S::Fill('\\'))))) << Offset;
	if constexpr (Offset + S::Size < 64) return Found | FindQuoteOrBackslash<S, Quote, Offset + S::Size>(pBlock, Chars);
	else return Found;
}
//---------------------------------------------------------------------

// Returns a position not after the end of the string, from which the usual analysis must continue
template<typename TSimd, char Quote>
DEM_FORCE_INLINE static size_t FindStringEnd(const char* pText, size_t Pos, size_t Length, typename TSimd::TReg& AllChars)
{
	// MSVC may keep AllChars in memory, and this loop becomes twice slower if it is updated here
	auto Chars = TSimd::Zero();
	for (; Pos + 64 <= Length; Pos += 64)
	{
		if (const uint64_t Found = FindQuoteOrBackslash<TSimd, Quote>(pText + Pos, Chars))
		{
			Pos += LowestBit(Found);
			break;
		}
	}
	AllChars = TSimd::Or(AllChars, Chars);
	return Pos;
}
//---------------------------------------------------------------------

struct CStringEnd
{
	size_t   Pos; // SIZE_MAX if an escape is wrong
	uint64_t EscapesNext;
	uint32_t HighBits;
	bool     HasEscapes;
};

// The same as FindStringEnd, but from a backslash, and backslashes don't stop it: returning to the usual analysis at each of them
// is slow when a long string has many. Not inlined, because a call in the loop of FindStringEnd makes that loop much slower.
template<typename TSimd>
DEM_NO_INLINE static CStringEnd FindEscapedStringEnd(const char* pText, size_t Pos, size_t Length, char Quote, bool Trusted)
{
	uint64_t EscapesNext = 0;
	uint32_t HighBits = 0;
	bool HasEscapes = false;
	for (; Pos + 64 <= Length; Pos += 64)
	{
		const char* const pBlock = pText + Pos;
		uint64_t End = 0, Backslash = 0;
		for (int i = 0; i < 64; i += TSimd::Size)
		{
			const auto v = TSimd::Load(pBlock + i);
			HighBits |= TSimd::Mask(v);
			End |= static_cast<uint64_t>(TSimd::Mask(TSimd::Equal(v, TSimd::Fill(Quote)))) << i;
			Backslash |= static_cast<uint64_t>(TSimd::Mask(TSimd::Equal(v, TSimd::Fill('\\')))) << i;
		}
		if (Backslash | EscapesNext)
		{
			const uint64_t Escaped = FindEscaped(Backslash, EscapesNext);
			End &= ~Escaped;
			const uint64_t Inside = Escaped & ((End & (0 - End)) - 1);
			if (Inside)
			{
				if (!Trusted && !AreEscapesValid<TSimd>(pBlock, Inside)) return { SIZE_MAX, 0, 0, false };
				HasEscapes = true;
			}
		}
		if (End) return { Pos + LowestBit(End), 0, HighBits, HasEscapes };
	}
	return { Pos, EscapesNext, HighBits, HasEscapes };
}
//---------------------------------------------------------------------

// When inlined, MSVC ends the caller with upper halves of AVX registers in use, and SSE code that follows loses about 100 ns
template<typename TSimd>
DEM_NO_INLINE static bool HasHighBits(const typename TSimd::TReg& a) { return TSimd::Mask(a) != 0; }
//---------------------------------------------------------------------

// pOut must have room for Length + 16 entries. Returns the end of what is written or null if there is an error.
template<typename TSimd>
static uint32_t* BuildEntries(const char* pText, size_t Length, uint32_t* pOut, bool& HasEscapes, bool Trusted)
{
	const char* const pEnd = pText + Length;
	size_t Pos = (Length >= 3 && !std::memcmp(pText, "\xEF\xBB\xBF", 3)) ? 3 : 0;
	uint64_t PrevWord = 0;
	uint64_t EscapesNext = 0;
	auto AllChars = TSimd::Zero();
	uint64_t Open = 0; // All bits if a string continues from the previous block
	uint64_t OpenDouble = 0; // The same if its quotes are double
	uint64_t ToMark = 0; // Escaped characters of strings that are not marked yet
	char Tail[65 + TSimd::Size];

	while (Pos < Length)
	{
		const char* pBlock = pText + Pos;
		if (Length - Pos < 64)
		{
			std::memset(Tail, ' ', sizeof(Tail));
			std::memcpy(Tail, pBlock, Length - Pos);
			pBlock = Tail;
		}

		CBlockMasks Masks;
		AllChars = TSimd::Or(AllChars, Analyze<TSimd>(pBlock, Masks));
		const uint64_t Struct = Masks.Struct;
		uint64_t Word = Masks.WordOrStruct ^ Struct;
		uint64_t Special = ~Masks.Known; // Quotes too
		uint64_t Code = ~0ull;
		uint64_t Bits = 0;
		uint64_t Strings = 0;
		size_t Close = 0;
		size_t Resume = 0; // Where the code begins after a long token

		if (Special | Open)
		{
			CQuoteMasks Quotes;
			FindQuotes<TSimd>(pBlock, Quotes);
			uint64_t Double = Quotes.Double;
			uint64_t Single = Quotes.Single;

			// A backslash outside of strings is an error, or it is in a comment or in a raw string, where nothing can be broken by this
			uint64_t Escaped = 0;
			if (Quotes.Backslash | EscapesNext) [[unlikely]]
			{
				Escaped = FindEscaped(Quotes.Backslash, EscapesNext);
				Double &= ~Escaped;
				Single &= ~Escaped;
			}

			do
			{
				// All strings at once until something special outside of them. What is rare is normal inside.
				// Strings cross blocks unpredictably, so masks are used instead of conditions, which MSVC turns into branches.
				const uint64_t StartsDouble = 0 - static_cast<uint64_t>((Double & Special & (0 - Special)) != 0);
				const uint64_t IsDouble = (OpenDouble & Open) | (StartsDouble & ~Open);
				const uint64_t Same = (Double & IsDouble) | (Single & ~IsDouble);
				uint64_t Inside;
				if constexpr (TSimd::HasPCLMULQDQ)
				{
					// The next block waits for the state after this one, so it is faster to calculate both kinds before the state is known
					const uint64_t InsideDouble = PrefixXor<true>(Double);
					const uint64_t InsideSingle = PrefixXor<true>(Single);
					Inside = ((InsideDouble & IsDouble) | (InsideSingle & ~IsDouble)) ^ Open;
				}
				else Inside = PrefixXor<false>(Same) ^ Open;
				const uint64_t Other = Special & ~(Same | Inside);
				if (!Other) [[likely]]
				{
					Bits |= Same;
					Strings |= Same | Inside;
					Open = static_cast<uint64_t>(static_cast<int64_t>(Inside) >> 63);
					OpenDouble = IsDouble;
					break;
				}

				const uint64_t Before = (Other & (0 - Other)) - 1;
				Bits |= Same & Before;
				Strings |= (Same | Inside) & Before;
				Open = 0;
				Special &= ~Before;
				if (!((Double | Single) & Other & (0 - Other)))
				{
					const uint32_t Start = LowestBit(Other);
					const char* const pStart = pText + Pos + Start;
					const char* pNext;
					Close = 0;
					if (pStart[0] == '/')
					{
						if (pStart[1] == '/')
						{
							const uint64_t LineEnds = (Find<TSimd>(pBlock, '\n') | Find<TSimd>(pBlock, '\r')) & BitsFrom(Start);
							pNext = LineEnds ? pText + Pos + LowestBit(LineEnds) : (Length - Pos <= 64) ? pEnd : FindFirst<TSimd>(pText + Pos + 64, pEnd, '\n', '\r');
						}
						else
						{
							pNext = FindBlockCommentEnd<TSimd>(pStart + 2, pEnd);
							if (!pNext) return nullptr;
						}
					}
					else if (pStart[0] == '<' && pStart[1] == '<')
					{
						const char* pClose = FindRawStringEnd(pStart + 2, pEnd);
						if (!pClose) return nullptr;
						Close = pClose - pText;
						pNext = pClose + 2;
						Bits |= 1ull << Start;
					}
					else return nullptr;

					const size_t Next = pNext - pText;
					const uint64_t After = (Next - Pos < 64) ? BitsFrom(static_cast<uint32_t>(Next - Pos)) : 0;
					Code &= ~BitsFrom(Start) | After;
					if (Next - Pos >= 64)
					{
						Resume = Next;
						break;
					}
					if (Close) Bits |= 1ull << (Close - Pos);
					Special &= After;
				}
				Double &= Special;
				Single &= Special;
			}
			while (Special);

			if (Escaped & Strings) [[unlikely]]
			{
				if (!Trusted && !AreEscapesValid<TSimd>(pBlock, Escaped & Strings)) return nullptr;
				ToMark |= Escaped & Strings;
			}
			Code &= ~Strings;
		}

		Word &= Code;
		Bits |= (Struct & Code) | (Word ^ ((Word << 1) | PrevWord)); // Starts and ends of words
		pOut = WriteEntries<TSimd>(pOut, static_cast<uint32_t>(Pos), Bits);
		if (ToMark) [[unlikely]]
		{
			// A borrow goes up from each escaped character and clears the next quote, which closes its string.
			// If it leaves the block, the string continues, and bit 0 does the same in the next block.
			const uint64_t Quotes = Bits & Strings;
			for (uint64_t Closing = Quotes & ~(Quotes - ToMark); Closing; Closing = TSimd::ClearLowestBit(Closing))
				pOut[-static_cast<ptrdiff_t>(TSimd::CountBits(Bits >> LowestBit(Closing)))] |= EscapesMark;
			ToMark = (ToMark > Quotes);
			HasEscapes = true;
		}

		Pos += 64;
		if (Resume) [[unlikely]]
		{
			if (Close) *pOut++ = static_cast<uint32_t>(Close);
			PrevWord = 0;
			EscapesNext = 0;
			auto Skipped = TSimd::Zero();
			for (; Pos < Resume; Pos += TSimd::Size) Skipped = TSimd::Or(Skipped, TSimd::Load(pText + std::min(Pos, Resume - TSimd::Size)));
			AllChars = TSimd::Or(AllChars, Skipped);
			Pos = Resume;
		}
		else
		{
			PrevWord = Word >> 63;
			// If the last 32 characters are inside a string, look only for its end. For shorter ones wrong branch predictions cost more.
			// The length goes first, because whether a short string is open here is unpredictable.
			if ((Strings >> 32) == 0xFFFFFFFF && Open && !EscapesNext)
			{
				// A branch, because a calculated quote would delay the next block
				if (OpenDouble) Pos = FindStringEnd<TSimd, '"'>(pText, Pos, Length, AllChars);
				else Pos = FindStringEnd<TSimd, '\''>(pText, Pos, Length, AllChars);
				if (Pos + 64 <= Length && pText[Pos] == '\\') [[unlikely]]
				{
					const CStringEnd End = FindEscapedStringEnd<TSimd>(pText, Pos, Length, OpenDouble ? '"' : '\'', Trusted);
					if (End.Pos == SIZE_MAX) return nullptr;
					Pos = End.Pos;
					EscapesNext = End.EscapesNext;
					ToMark |= static_cast<uint64_t>(End.HasEscapes); // The string continues or ends at the start of the next block
					if (End.HighBits) AllChars = TSimd::Or(AllChars, TSimd::Fill(0x80));
				}
			}
		}
	}

	if (Open) return nullptr;

	// The first one can be an end of a word
	for (int i = 0; i < 4; ++i) *pOut++ = static_cast<uint32_t>(Length);

	return (Trusted || !HasHighBits<TSimd>(AllChars) || IsValidUTF8<TSimd>(pText, Length)) ? pOut : nullptr;
}
//---------------------------------------------------------------------

// All versions give the same result, only the speed is different

using FBuildEntries = decltype(&BuildEntries<CSimd128<false>>);

#if defined(__AVX2__)

static constexpr FBuildEntries BuildBest = &BuildEntries<CSimdAVX2>;

#elif defined(_MSC_VER) && !defined(__clang__)

// Any CPU with AVX has SSSE3 and PCLMULQDQ
#if defined(__AVX__)
static constexpr FBuildEntries BuildBaseline = &BuildEntries<CSimd128<true>>;
#else
static constexpr FBuildEntries BuildBaseline = &BuildEntries<CSimd128<false>>;
#endif

static bool HasBit(int Reg, int Bit) { return (Reg >> Bit) & 1; }
//---------------------------------------------------------------------

static FBuildEntries SelectBest()
{
	int Info[4]; // EAX, EBX, ECX, EDX
	__cpuid(Info, 0);
	const int LastLeaf = Info[0];

	__cpuid(Info, 1);
	const bool HasSSSE3 = HasBit(Info[2], 9);
	const bool HasPCLMULQDQ = HasBit(Info[2], 1);
	const bool HasPOPCNT = HasBit(Info[2], 23);
	const bool OSSavesAVX = HasBit(Info[2], 27) && (_xgetbv(0) & 6) == 6;
	if (HasPCLMULQDQ && HasPOPCNT && OSSavesAVX && LastLeaf >= 7)
	{
		__cpuidex(Info, 7, 0);
		if (HasBit(Info[1], 5) && HasBit(Info[1], 3)) return &BuildEntries<CSimdAVX2>; // AVX2 and BMI1
	}

	return (HasSSSE3 && (HasPCLMULQDQ || !DEM_CPU_PCLMULQDQ)) ? &BuildEntries<CSimd128<true>> : BuildBaseline;
}
//---------------------------------------------------------------------

// Selected once at startup, so HRD can't be read by constructors of global objects
static FBuildEntries BuildBest = SelectBest();

#else

// Other compilers allow only instructions that the build targets, unless each function is marked
#if defined(__SSSE3__)
static constexpr FBuildEntries BuildBest = &BuildEntries<CSimd128<true>>;
#else
static constexpr FBuildEntries BuildBest = &BuildEntries<CSimd128<false>>;
#endif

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
		_Entries = std::make_unique_for_overwrite<uint32_t[]>(_Capacity);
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
