#pragma once
#include <Data/HRD/HRDTypes.h>
#include <bit>
#include <concepts>
#include <cstring>
#include <limits>
#include <emmintrin.h>

// Conversion of a whole unquoted word to a number. pBegin is the start of the readable memory before the word.

namespace DEM::HRD::Numbers
{

// Digits and maybe a dot, up to 16 characters without the sign
struct CSimple
{
	uint64_t Mantissa;
	uint32_t FracDigits;
	bool     Negative;
	bool     HasDot;
};

// Any number that is not simple
struct CDecimal
{
	uint64_t Mantissa = 0;      // The magnitude of an Integer, up to 19 first significant digits of a Real
	int64_t  Exp = 0;           // Power of 10, Real only
	bool     Negative = false;
	bool     Truncated = false; // Not all digits fit in the mantissa
	bool     Special = false;   // inf or nan
};

// Returns Invalid if the word isn't a number
EType Scan(const char* p, const char* pEnd, CDecimal& Out);

// For words that are not simple numbers
EType ClassifySlow(const char* p, const char* pEnd);

// ClassifyVector for the end of the text, where 16 characters can't be loaded from p
EType ClassifyVectorEnd(const char* p, const char* pBegin, const char* pEnd, const char*& pStop);

// The same, for words of up to 16 characters without the sign and for longer ones
bool ParseShort(const char* p, const char* pEnd, const char* pBegin, float& Out);
bool ParseShort(const char* p, const char* pEnd, const char* pBegin, double& Out);
bool ParseShort(const char* p, const char* pEnd, const char* pBegin, CNumber& Out);
bool ParseLong(const char* p, const char* pEnd, float& Out);
bool ParseLong(const char* p, const char* pEnd, double& Out);
bool ParseLong(const char* p, const char* pEnd, CNumber& Out);

alignas(32) inline constexpr auto SlidingMask = []
{
	std::array<uint8_t, 32> Table{};
	for (int i = 16; i < 32; ++i) Table[i] = 0xFF;
	return Table;
}();

inline constexpr double PowersOf10[] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15 };
inline constexpr double InversePowersOf10[] = { 1e0, 1e-1, 1e-2, 1e-3, 1e-4, 1e-5, 1e-6, 1e-7, 1e-8, 1e-9, 1e-10, 1e-11, 1e-12, 1e-13, 1e-14, 1e-15 };

// All bytes are set starting from the last Count ones
DEM_FORCE_INLINE __m128i MaskOfLast(uint32_t Count)
{
	return _mm_loadu_si128(reinterpret_cast<const __m128i*>(SlidingMask.data() + Count));
}
//---------------------------------------------------------------------

// Each byte is a digit, the last one is the least significant
DEM_FORCE_INLINE uint64_t JoinDigits(__m128i Digits)
{
	const __m128i Pairs = _mm_add_epi16(_mm_mullo_epi16(_mm_and_si128(Digits, _mm_set1_epi16(0xFF)), _mm_set1_epi16(10)), _mm_srli_epi16(Digits, 8));
	const __m128i Quads = _mm_madd_epi16(Pairs, _mm_set1_epi32(100 | (1 << 16)));
	const __m128i Packed = _mm_packs_epi32(Quads, Quads);
	const __m128i Eights = _mm_madd_epi16(Packed, _mm_set1_epi32(10000 | (1 << 16)));
#if defined(_M_X64) || defined(__x86_64__)
	const auto Halves = static_cast<uint64_t>(_mm_cvtsi128_si64(Eights));
#else
	uint64_t Halves;
	_mm_storel_epi64(reinterpret_cast<__m128i*>(&Halves), Eights);
#endif
	return (Halves & 0xFFFFFFFF) * 100000000 + (Halves >> 32);
}
//---------------------------------------------------------------------

// An integer of up to 8 digits, as most of them are. Twice shorter than the way of all simple numbers.
// Trusted is for a word of a checked text, see LoadSimple.
template<bool Trusted>
DEM_FORCE_INLINE bool ParseShortInteger(const char* p, const char* pEnd, const char* pBegin, uint64_t& Magnitude, bool& Negative)
{
	const bool Minus = (*p == '-');
	const uint32_t Length = static_cast<uint32_t>(pEnd - p) - static_cast<uint32_t>(Minus | (*p == '+'));
	if (Length - 1 > 7 || pEnd - pBegin < 8) return false;

	// The word is in the highest bytes. Zeros before it work as leading zero digits.
	uint64_t Digits;
	std::memcpy(&Digits, pEnd - 8, 8);
	Digits = (Digits ^ 0x3030303030303030) & (~0ull << (64 - 8 * Length));
	const bool NotDigits = (((Digits + 0x7676767676767676) | Digits) & 0x8080808080808080) != 0;
	if constexpr (Trusted)
	{
		if (NotDigits) return false;
	}
	else
	{
		const bool LeadingZero = (pEnd[-static_cast<int>(Length)] == '0') & (Length > 1);
		if (NotDigits || LeadingZero) return false;
	}

	Digits = Digits * 10 + (Digits >> 8);
	Magnitude = ((Digits & 0x000000FF000000FF) * 0x000F424000000064 + ((Digits >> 16) & 0x000000FF000000FF) * 0x0000271000000001) >> 32;
	Negative = Minus;
	return true;
}
//---------------------------------------------------------------------

// Loads the word aligned to the end of the register, so the last digit is always in the last byte.
// Bits of masks are set for characters of the word. Returns false if it isn't a simple number, Length is set anyway.
// Trusted is for a word of a checked text, where a word of only digits and dots is always a number, so nothing else is checked.
template<bool Trusted>
DEM_FORCE_INLINE bool LoadSimple(const char* p, const char* pEnd, const char* pBegin, uint32_t& Length, __m128i& Digits, uint32_t& DotMask)
{
	const uint32_t SignLength = (*p == '-') | (*p == '+');
	Length = static_cast<uint32_t>(pEnd - p) - SignLength;
	if (Length - 1 > 15 || pEnd - pBegin < 16) return false;

	const __m128i Text = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pEnd - 16));
	Digits = _mm_sub_epi8(Text, _mm_set1_epi8('0'));
	const uint32_t Used = 0xFFFFu & (0xFFFF0000u >> Length);
	const uint32_t DigitMask = Used & _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_max_epu8(Digits, _mm_set1_epi8(9)), _mm_set1_epi8(9)));
	DotMask = Used & _mm_movemask_epi8(_mm_cmpeq_epi8(Text, _mm_set1_epi8('.')));
	if constexpr (Trusted) return !(Used ^ DigitMask ^ DotMask);
	else
	{
		// Not a simple number if it has a character that is not a digit or a dot, a second dot, no digits at all or a digit
		// after the first zero. The second character has no bit in the mask if the first one is the only one.
		const uint32_t LeadingZero = static_cast<uint32_t>(p[SignLength] == '0') & (DigitMask >> ((17 - Length) & 31));
		return !((Used ^ DigitMask ^ DotMask) | (DotMask & (DotMask - 1)) | ((DigitMask - 1) >> 16) | LeadingZero);
	}
}
//---------------------------------------------------------------------

// Digits of a loaded simple number without a dot
DEM_FORCE_INLINE uint64_t JoinInteger(__m128i Digits, uint32_t Length) { return JoinDigits(_mm_and_si128(Digits, MaskOfLast(Length))); }
//---------------------------------------------------------------------

// The same for a number that may have a dot
DEM_FORCE_INLINE void JoinSimple(const char* p, uint32_t Length, __m128i Digits, uint32_t DotMask, CSimple& Out)
{
	const uint32_t DotPos = LowestBit(DotMask | 0x10000u); // 16 is no dot
	const bool HasDot = (DotPos != 16);
	const uint32_t FracDigits = HasDot ? 15 - DotPos : 0;

	// Move digits before the dot one byte closer to the end, over the dot
	const __m128i Keep = MaskOfLast(HasDot ? FracDigits : 16);
	const __m128i Joined = _mm_or_si128(_mm_and_si128(Keep, Digits), _mm_andnot_si128(Keep, _mm_slli_si128(Digits, 1)));
	const __m128i Clean = _mm_and_si128(Joined, MaskOfLast(Length - HasDot));

	Out.Mantissa = JoinDigits(Clean);
	Out.FracDigits = FracDigits;
	Out.Negative = (*p == '-');
	Out.HasDot = HasDot;
}
//---------------------------------------------------------------------

// The same for a number that is known to have a dot. JoinSimple selects by the dot without branches, which is wasted work here.
DEM_FORCE_INLINE void JoinWithDot(const char* p, uint32_t Length, __m128i Digits, uint32_t DotMask, CSimple& Out)
{
	const uint32_t FracDigits = 15 - LowestBit(DotMask);
	const __m128i Keep = MaskOfLast(FracDigits);
	const __m128i Joined = _mm_or_si128(_mm_and_si128(Keep, Digits), _mm_andnot_si128(Keep, _mm_slli_si128(Digits, 1)));
	const __m128i Clean = _mm_and_si128(Joined, MaskOfLast(Length - 1));

	Out.Mantissa = JoinDigits(Clean);
	Out.FracDigits = FracDigits;
	Out.Negative = (*p == '-');
	Out.HasDot = true;
}
//---------------------------------------------------------------------

DEM_FORCE_INLINE bool ParseSimple(const char* p, const char* pEnd, const char* pBegin, CSimple& Out)
{
	uint32_t Length, DotMask;
	__m128i Digits;
	if (!LoadSimple<false>(p, pEnd, pBegin, Length, Digits, DotMask)) return false;
	JoinSimple(p, Length, Digits, DotMask, Out);
	return true;
}
//---------------------------------------------------------------------

// Division of exact operands is correctly rounded
DEM_FORCE_INLINE bool ToReal(const CSimple& Simple, double& Out)
{
	if (Simple.Mantissa > (1ull << 53)) return false;
	const double Value = static_cast<double>(static_cast<int64_t>(Simple.Mantissa)) / PowersOf10[Simple.FracDigits];
	Out = std::bit_cast<double>(std::bit_cast<uint64_t>(Value) ^ (static_cast<uint64_t>(Simple.Negative) << 63)); // Signs are unpredictable, avoid branches
	return true;
}
//---------------------------------------------------------------------

// A multiplication is faster than a division, but its double can differ from the exact one in a few last bits.
// That changes the float only if the double is next to the middle between two floats. Such numbers are left to the slow way.
DEM_FORCE_INLINE bool ToReal(const CSimple& Simple, float& Out)
{
	if (Simple.Mantissa > (1ull << 53)) return false;
	const uint64_t Bits = std::bit_cast<uint64_t>(static_cast<double>(static_cast<int64_t>(Simple.Mantissa)) * InversePowersOf10[Simple.FracDigits]);
	constexpr uint64_t DroppedBits = (1ull << 29) - 1;
	constexpr uint64_t Margin = 8;
	if (Simple.FracDigits && ((Bits - (1ull << 28) + Margin) & DroppedBits) <= 2 * Margin) return false;
	Out = static_cast<float>(std::bit_cast<double>(Bits ^ (static_cast<uint64_t>(Simple.Negative) << 63)));
	return true;
}
//---------------------------------------------------------------------

template<std::integral T>
DEM_FORCE_INLINE bool ToInteger(uint64_t Magnitude, bool Negative, T& Out)
{
	constexpr auto Max = static_cast<uint64_t>(std::numeric_limits<T>::max());
	constexpr uint64_t MaxNegative = std::is_signed_v<T> ? Max + 1 : 0;
	const uint64_t Sign = 0 - static_cast<uint64_t>(Negative); // Signs are unpredictable, avoid branches
	Out = static_cast<T>((Magnitude ^ Sign) - Sign);
	return Magnitude <= (Negative ? MaxNegative : Max);
}
//---------------------------------------------------------------------

// The Parse functions below are not forced inline. Inside each read of the reader they make loading slower.

// Integer or Real text to a floating point value. Fails if the value is too big for T, it is infinite then.
template<bool Trusted, std::floating_point T>
inline bool Parse(const char* p, const char* pEnd, const char* pBegin, T& Out)
{
	uint32_t Length, DotMask;
	__m128i Digits;
	if (LoadSimple<Trusted>(p, pEnd, pBegin, Length, Digits, DotMask)) [[likely]]
	{
		CSimple Simple;
		JoinSimple(p, Length, Digits, DotMask, Simple);
		if (ToReal(Simple, Out)) [[likely]] return true;
	}
	return (Length > 16) ? ParseLong(p, pEnd, Out) : ParseShort(p, pEnd, pBegin, Out);
}
//---------------------------------------------------------------------

// Fails for Real text and if the value doesn't fit T
template<bool Trusted, std::integral T>
inline bool Parse(const char* p, const char* pEnd, const char* pBegin, T& Out)
{
	uint64_t Magnitude;
	bool Negative;
	if (ParseShortInteger<Trusted>(p, pEnd, pBegin, Magnitude, Negative)) [[likely]] return ToInteger(Magnitude, Negative, Out);

	uint32_t Length, DotMask;
	__m128i Digits;
	if (LoadSimple<Trusted>(p, pEnd, pBegin, Length, Digits, DotMask)) [[likely]]
		return !DotMask && ToInteger(JoinInteger(Digits, Length), *p == '-', Out);

	CDecimal Decimal;
	return Scan(p, pEnd, Decimal) == EType::Integer && ToInteger(Decimal.Mantissa, Decimal.Negative, Out);
}
//---------------------------------------------------------------------

// Real values too big for double are infinite here
template<bool Trusted>
inline bool Parse(const char* p, const char* pEnd, const char* pBegin, CNumber& Out)
{
	uint32_t Length, DotMask;
	__m128i Digits;
	if (!LoadSimple<Trusted>(p, pEnd, pBegin, Length, Digits, DotMask)) [[unlikely]]
		return (Length > 16) ? ParseLong(p, pEnd, Out) : ParseShort(p, pEnd, pBegin, Out);

	// The type is unpredictable anyway, and an integer has nothing to do with the dot.
	// ParseShortInteger is not tried before all this, because reals would pay for it more than integers gain.
	if (!DotMask)
	{
		Out.Negative = (*p == '-');
		Out.Magnitude = JoinInteger(Digits, Length);
		Out.Type = EType::Integer;
		return true;
	}

	CSimple Simple;
	JoinWithDot(p, Length, Digits, DotMask, Simple);
	Out.Negative = Simple.Negative;
	Out.Magnitude = Simple.Mantissa;
	Out.Type = EType::Real;
	if (ToReal(Simple, Out.Real)) [[likely]] return true;
	return ParseShort(p, pEnd, pBegin, Out);
}
//---------------------------------------------------------------------

// One block of ClassifyVector. Skip is how many of its first characters are before the vector, p is the first one after them.
// Returns false if nothing that tells the type is met.
DEM_FORCE_INLINE bool ClassifyVectorBlock(__m128i Chars, uint32_t Skip, const char* p, EType& Type, const char*& pStop)
{
	const __m128i Exponents = _mm_cmpeq_epi8(_mm_or_si128(Chars, _mm_set1_epi8(0x20)), _mm_set1_epi8('e'));
	const __m128i Reals = _mm_or_si128(Exponents, _mm_or_si128(_mm_cmpeq_epi8(Chars, _mm_set1_epi8('.')), _mm_cmpeq_epi8(Chars, _mm_set1_epi8('n'))));
	const __m128i Stops = _mm_or_si128(_mm_cmpeq_epi8(Chars, _mm_set1_epi8('/')), _mm_cmpeq_epi8(Chars, _mm_set1_epi8('x')));
	const uint32_t RealBits = static_cast<uint32_t>(_mm_movemask_epi8(Reals)) >> Skip;
	const uint32_t Ends = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(Chars, _mm_set1_epi8(')')))) >> Skip;
	const uint32_t All = RealBits | Ends | (static_cast<uint32_t>(_mm_movemask_epi8(Stops)) >> Skip);
	if (!All) return false;

	const uint32_t First = All & (0 - All);
	if (First & Ends) Type = EType::Integer;
	else if (First & RealBits) Type = EType::Real;
	else
	{
		Type = EType::Invalid;
		pStop = p + LowestBit(First);
	}
	return true;
}
//---------------------------------------------------------------------

// The type of numbers of a vector from a checked text, by characters from its first number to the closing bracket.
// A dot, an exponent, inf or nan met first is a real, the closing bracket met first is integers.
// Invalid is for a comment or x of a hexadecimal number met first, where e is a digit. pStop is that character,
// numbers up to it are integers, and the type is told by the ones after it.
inline EType ClassifyVector(const char* p, const char* pBegin, const char* pEnd, const char*& pStop)
{
	for (; pEnd - p >= 16; p += 16)
	{
		EType Type;
		if (ClassifyVectorBlock(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p)), 0, p, Type, pStop)) return Type;
	}
	return ClassifyVectorEnd(p, pBegin, pEnd, pStop);
}

inline EType Classify(const char* p, const char* pEnd, const char* pBegin)
{
	uint32_t Length, DotMask;
	__m128i Digits;
	if (LoadSimple<false>(p, pEnd, pBegin, Length, Digits, DotMask)) [[likely]] return DotMask ? EType::Real : EType::Integer;

	return ClassifySlow(p, pEnd);
}
//---------------------------------------------------------------------

}
