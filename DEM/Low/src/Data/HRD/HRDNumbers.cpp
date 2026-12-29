#include "HRDNumbers.h"
#include <Math/Multiply128.h>
#include <algorithm>
#include <charconv>

namespace DEM::HRD::Numbers
{
#include "HRDPowers.inl"

template<typename T> struct TRealFormat;

template<> struct TRealFormat<double>
{
	using TBits = uint64_t;
	static constexpr int MantissaBits = 52;
	static constexpr int MinExp = -1023;
	static constexpr int InfPower = 0x7FF;
	static constexpr int MinEvenPower = -4; // Range of powers of 10 where a value can be exactly in the middle
	static constexpr int MaxEvenPower = 23;
};

template<> struct TRealFormat<float>
{
	using TBits = uint32_t;
	static constexpr int MantissaBits = 23;
	static constexpr int MinExp = -127;
	static constexpr int InfPower = 0xFF;
	static constexpr int MinEvenPower = -17;
	static constexpr int MaxEvenPower = 10;
};

static constexpr auto LongPowersOf10 = []
{
	std::array<uint64_t, 17> Table{};
	uint64_t Power = 1;
	for (auto& Value : Table)
	{
		Value = Power;
		Power *= 10;
	}
	return Table;
}();

static bool IsDigit(char c) { return static_cast<unsigned char>(c - '0') < 10; }
//---------------------------------------------------------------------

static const char* ReadDigits(const char* p, const char* pEnd, uint64_t& Value)
{
	while (pEnd - p >= 8)
	{
		uint64_t Chars;
		std::memcpy(&Chars, p, 8);
		if (((Chars + 0x4646464646464646) | (Chars - 0x3030303030303030)) & 0x8080808080808080) break;
		Chars -= 0x3030303030303030;
		Chars = Chars * 10 + (Chars >> 8);
		Chars = ((Chars & 0x000000FF000000FF) * 0x000F424000000064 + ((Chars >> 16) & 0x000000FF000000FF) * 0x0000271000000001) >> 32;
		Value = Value * 100000000 + Chars;
		p += 8;
	}
	for (; p < pEnd && IsDigit(*p); ++p) Value = Value * 10 + (*p - '0');
	return p;
}
//---------------------------------------------------------------------

// 8 digits as numbers, not as characters. Returns false if some of them are not digits.
DEM_FORCE_INLINE static bool JoinHead(uint64_t Digits, uint64_t& Out)
{
	if ((Digits | (Digits + 0x7676767676767676)) & 0x8080808080808080) return false;
	Digits = Digits * 10 + (Digits >> 8);
	Out = ((Digits & 0x000000FF000000FF) * 0x000F424000000064 + ((Digits >> 16) & 0x000000FF000000FF) * 0x0000271000000001) >> 32;
	return true;
}
//---------------------------------------------------------------------

// Up to 16 digits at the end of a word of at least 16 characters
DEM_FORCE_INLINE static bool JoinLast(const char* pEnd, uint32_t Count, uint64_t& Out)
{
	const __m128i Text = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pEnd - 16));
	const __m128i Digits = _mm_and_si128(_mm_sub_epi8(Text, _mm_set1_epi8('0')), MaskOfLast(Count));
	const __m128i Nine = _mm_set1_epi8(9);
	if (_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_max_epu8(Digits, Nine), Nine)) != 0xFFFF) return false;
	Out = JoinDigits(Digits);
	return true;
}
//---------------------------------------------------------------------

// 17-20 digits without a sign
DEM_FORCE_INLINE static bool ParseLongInteger(const char* p, const char* pEnd, uint64_t& Out)
{
	constexpr uint64_t MaxHead = UINT64_MAX / LongPowersOf10[16];
	constexpr uint64_t MaxLast = UINT64_MAX % LongPowersOf10[16];

	const auto Length = static_cast<uint32_t>(pEnd - p);
	if (Length - 17 > 3 || *p == '0') return false;

	uint64_t Head, Last;
	std::memcpy(&Head, p, 8);
	if (!JoinHead((Head ^ 0x3030303030303030) << (64 - 8 * (Length - 16)), Head) || !JoinLast(pEnd, 16, Last)) return false;
	if (Length == 20 && (Head > MaxHead || (Head == MaxHead && Last > MaxLast))) return false;
	Out = Head * LongPowersOf10[16] + Last;
	return true;
}
//---------------------------------------------------------------------

// Reals of 17-24 characters with 1-7 digits before the dot, without an exponent, if all digits fit in the mantissa.
// The position of the dot is unpredictable, so there are no branches on it.
DEM_FORCE_INLINE static bool ParseLongReal(const char* p, const char* pEnd, uint64_t& Mantissa, uint32_t& FracDigits)
{
	p += (*p == '-') | (*p == '+');
	const auto Length = static_cast<uint32_t>(pEnd - p);
	if (Length - 17 > 7) return false;

	uint64_t Head;
	std::memcpy(&Head, p, 8);
	Head ^= 0x3030303030303030;
	const uint64_t NotDot = Head ^ 0x1E1E1E1E1E1E1E1E;
	const uint64_t Dot = (NotDot - 0x0101010101010101) & ~NotDot & 0x8080808080808080; // The lowest bit is exact
	if (!Dot) return false;
	const uint32_t IntDigits = LowestBit(Dot) >> 3;
	if (!IntDigits || (Head & 0xFF) + (IntDigits == 1) == 0) return false; // Zero can't be the first of several digits
	FracDigits = Length - IntDigits - 1;

	// All characters before the last 16, and all before the dot. Move digits before the dot one byte closer to the end, over the dot.
	const uint64_t UpToDot = Dot ^ (Dot - 1);
	Head = ((Head << 8) & UpToDot) | (Head & ~UpToDot);
	if (!JoinHead(Head << (64 - 8 * std::max(IntDigits + 1, Length - 16)), Head)) return false;
	if (Length > 20 && Head >= UINT64_MAX / LongPowersOf10[16]) return false;

	const uint32_t LastDigits = std::min(FracDigits, 16u);
	uint64_t Last;
	if (!JoinLast(pEnd, LastDigits, Last)) return false;
	Mantissa = Head * LongPowersOf10[LastDigits] + Last;
	return true;
}
//---------------------------------------------------------------------

// A simple number with an exponent of 1-3 digits, 16 characters at most with the sign. Exp is for the mantissa as an integer.
DEM_FORCE_INLINE static bool ParseShortExp(const char* p, const char* pEnd, const char* pBegin, CSimple& Mantissa, int64_t& Exp)
{
	const auto Length = static_cast<uint32_t>(pEnd - p);
	if (Length - 3 > 13 || pEnd - pBegin < 16) return false;

	const __m128i Text = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pEnd - 16));
	const uint32_t Used = 0xFFFFu & (0xFFFF0000u >> Length);
	const uint32_t Marks = Used & _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_or_si128(Text, _mm_set1_epi8(0x20)), _mm_set1_epi8('e')));
	if (!Marks || (Marks & (Marks - 1))) return false;

	const char* const pMark = pEnd - 16 + LowestBit(Marks);
	const char* pDigit = pMark + 1;
	const bool Negative = (*pDigit == '-');
	pDigit += Negative | (*pDigit == '+');
	if (static_cast<uint32_t>(pEnd - pDigit) - 1 > 2) return false;
	int64_t Value = 0;
	for (; pDigit < pEnd; ++pDigit)
	{
		if (!IsDigit(*pDigit)) return false;
		Value = Value * 10 + (*pDigit - '0');
	}

	if (!ParseSimple(p, pMark, pBegin, Mantissa)) return false;
	Exp = (Negative ? -Value : Value) - Mantissa.FracDigits;
	return true;
}
//---------------------------------------------------------------------

EType Scan(const char* p, const char* pEnd, CDecimal& Out)
{
	Out.Negative = (*p == '-');
	if (*p == '-' || *p == '+') ++p;
	const size_t Length = pEnd - p;

	if (ParseLongInteger(p, pEnd, Out.Mantissa)) return (!Out.Negative || Out.Mantissa <= (1ull << 63)) ? EType::Integer : EType::Invalid;

	if (Length == 3 && (!std::memcmp(p, "inf", 3) || !std::memcmp(p, "nan", 3)))
	{
		Out.Special = true;
		return EType::Real;
	}

	const bool Hex = (Length > 2 && p[0] == '0' && p[1] == 'x');
	const char* const pInt = Hex ? p + 2 : p;
	if (!Hex)
	{
		p = ReadDigits(p, pEnd, Out.Mantissa);
		const size_t IntDigits = p - pInt;
		if (IntDigits > 1 && *pInt == '0') return EType::Invalid;

		if (p < pEnd)
		{
			size_t Digits = IntDigits;
			if (*p == '.')
			{
				const char* const pFrac = ++p;
				p = ReadDigits(p, pEnd, Out.Mantissa);
				Digits += p - pFrac;
				Out.Exp = pFrac - p;
			}
			if (!Digits) return EType::Invalid;

			const char* const pDigitsEnd = p;
			if (p < pEnd)
			{
				if (*p != 'e' && *p != 'E') return EType::Invalid;
				++p;
				const bool NegativeExp = (p < pEnd && *p == '-');
				if (p < pEnd && (*p == '-' || *p == '+')) ++p;
				if (p == pEnd) return EType::Invalid;
				int64_t Exp = 0;
				for (; p < pEnd && IsDigit(*p); ++p)
					if (Exp < 0x10000000) Exp = Exp * 10 + (*p - '0');
				if (p < pEnd) return EType::Invalid;
				Out.Exp += NegativeExp ? -Exp : Exp;
			}

			if (Digits > 19)
			{
				// The mantissa could overflow, unless there are leading zeros
				const char* pDigit = pInt;
				while (pDigit < pDigitsEnd && (*pDigit == '0' || *pDigit == '.')) Digits -= (*pDigit++ == '0');
				if (Digits > 19)
				{
					Out.Mantissa = 0;
					Out.Truncated = true;
					Out.Exp += static_cast<int64_t>(Digits) - 19;
					for (int Left = 19; Left > 0; ++pDigit)
					{
						if (*pDigit == '.') continue;
						Out.Mantissa = Out.Mantissa * 10 + (*pDigit - '0');
						--Left;
					}
				}
			}
			return EType::Real;
		}
		if (IntDigits <= 19) [[likely]] return (IntDigits && (!Out.Negative || Out.Mantissa <= (1ull << 63))) ? EType::Integer : EType::Invalid;
	}

	const auto Result = std::from_chars(pInt, pEnd, Out.Mantissa, Hex ? 16 : 10);
	const bool Valid = (Result.ec == std::errc() && Result.ptr == pEnd && (!Out.Negative || Out.Mantissa <= (1ull << 63)));
	return Valid ? EType::Integer : EType::Invalid;
}
//---------------------------------------------------------------------

EType ClassifyVectorEnd(const char* p, const char* pBegin, const char* pEnd, const char*& pStop)
{
	// The last 16 characters of the text are scanned without the ones before p. A copy of the tail would be slower, because its load waits for its writes.
	__m128i Chars;
	if (pEnd - pBegin >= 16) [[likely]] Chars = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pEnd - 16));
	else
	{
		char Short[16] = {};
		std::memcpy(Short + 16 - (pEnd - pBegin), pBegin, pEnd - pBegin);
		Chars = _mm_loadu_si128(reinterpret_cast<const __m128i*>(Short));
	}

	EType Type;
	return ClassifyVectorBlock(Chars, static_cast<uint32_t>(16 - (pEnd - p)), p, Type, pStop) ? Type : EType::Integer;
}
//---------------------------------------------------------------------

EType ClassifySlow(const char* p, const char* pEnd)
{
	uint64_t Mantissa;
	uint32_t FracDigits;
	if (ParseLongReal(p, pEnd, Mantissa, FracDigits)) return EType::Real;

	CDecimal Decimal;
	return Scan(p, pEnd, Decimal);
}
//---------------------------------------------------------------------

// Daniel Lemire, "Number Parsing at a Gigabyte per Second".
// Returns bits of the positive value closest to Mantissa * 10 ^ Exp, infinity if it is too big.
// InRange is when the value is known to be normal or zero. AnyPower is when powers of both signs are expected. Products of short
// mantissas and positive powers are exact and others almost never are, so a branch on that is unpredictable then.
template<typename T, bool InRange = false, bool AnyPower = false>
DEM_FORCE_INLINE static typename TRealFormat<T>::TBits ComputeReal(uint64_t Mantissa, int64_t Exp)
{
	using TFormat = TRealFormat<T>;
	using TBits = typename TFormat::TBits;
	constexpr TBits Infinity = static_cast<TBits>(TFormat::InfPower) << TFormat::MantissaBits;

	if (!Mantissa) return 0;
	if constexpr (!InRange)
	{
		if (Exp < MinPower) return 0;
		if (Exp > MaxPower) return Infinity;
	}

	const auto Power = static_cast<int>(Exp);
	const int LeadingZeros = std::countl_zero(Mantissa);
	Mantissa <<= LeadingZeros;

	const auto& Factor = PowersOf5[Power - MinPower];
	auto [Low, High] = ::Math::Multiply128(Mantissa, Factor[0]);
	constexpr uint64_t PrecisionMask = ~0ull >> (TFormat::MantissaBits + 3);
	if ((High & PrecisionMask) == PrecisionMask)
	{
		const uint64_t SecondHigh = ::Math::Multiply128(Mantissa, Factor[1]).Hi;
		Low += SecondHigh;
		High += (Low < SecondHigh);
	}

	const int UpperBit = static_cast<int>(High >> 63);
	const int Shift = UpperBit + 64 - TFormat::MantissaBits - 3;
	uint64_t Bits = High >> Shift;
	int Power2 = ((217706 * Power) >> 16) + 63 + UpperBit - LeadingZeros - TFormat::MinExp;

	if (!InRange && Power2 <= 0)
	{
		// Subnormal
		if (-Power2 + 1 >= 64) return 0;
		Bits >>= -Power2 + 1;
		Bits += (Bits & 1);
		return static_cast<TBits>(Bits >> 1); // If it is rounded up to normal, the carry sets the exponent
	}

	// Exactly in the middle, round to even
	if constexpr (AnyPower)
	{
		const uint64_t NotMiddle = (Low >> 1) | ((Bits & 3) ^ 1) | ((Bits << Shift) ^ High) |
			(static_cast<uint32_t>(Power - TFormat::MinEvenPower) > static_cast<uint32_t>(TFormat::MaxEvenPower - TFormat::MinEvenPower));
		Bits &= ~static_cast<uint64_t>(NotMiddle == 0);
	}
	else if (Low <= 1 && Power >= TFormat::MinEvenPower && Power <= TFormat::MaxEvenPower && (Bits & 3) == 1 && (Bits << Shift) == High)
		Bits &= ~1ull;

	Bits += (Bits & 1);
	Bits >>= 1;
	if (Bits >= (2ull << TFormat::MantissaBits))
	{
		Bits >>= 1;
		++Power2;
	}
	if (!InRange && Power2 >= TFormat::InfPower) return Infinity;
	return static_cast<TBits>((Bits & ~(1ull << TFormat::MantissaBits)) | (static_cast<uint64_t>(Power2) << TFormat::MantissaBits));
}
//---------------------------------------------------------------------

template<std::floating_point T>
static bool ToReal(const char* p, const char* pEnd, const CDecimal& Decimal, T& Out)
{
	if (Decimal.Special)
	{
		Out = (pEnd[-1] == 'f') ? std::numeric_limits<T>::infinity() : std::numeric_limits<T>::quiet_NaN();
		if (Decimal.Negative) Out = -Out;
		return true;
	}

	auto Bits = ComputeReal<T>(Decimal.Mantissa, Decimal.Exp);
	if (Decimal.Truncated && Bits != ComputeReal<T>(Decimal.Mantissa + 1, Decimal.Exp))
	{
		// Digits after the 19th matter. Values close to the limits of the range are never here, except the overflow.
		p += (*p == '-' || *p == '+');
		if (std::from_chars(p, pEnd, Out).ec == std::errc()) Bits = std::bit_cast<decltype(Bits)>(Out);
	}
	Out = std::bit_cast<T>(Bits | (static_cast<decltype(Bits)>(Decimal.Negative) << (sizeof(Bits) * 8 - 1))); // Signs are unpredictable, avoid branches
	return Bits != std::bit_cast<decltype(Bits)>(std::numeric_limits<T>::infinity());
}
//---------------------------------------------------------------------

// The slow way of any number, here and in ParseAnyNumber. Not inlined, so that functions with fast ways don't prepare its locals.
template<std::floating_point T>
DEM_NO_INLINE static bool ParseAnyReal(const char* p, const char* pEnd, T& Out)
{
	CDecimal Decimal;
	const auto Type = Scan(p, pEnd, Decimal);
	if (Type == EType::Real) return ToReal(p, pEnd, Decimal, Out);
	if (Type != EType::Integer) return false;
	Out = static_cast<T>(Decimal.Mantissa);
	if (Decimal.Negative) Out = -Out;
	return true;
}
//---------------------------------------------------------------------

DEM_NO_INLINE static bool ParseAnyNumber(const char* p, const char* pEnd, CNumber& Out)
{
	CDecimal Decimal;
	Out.Type = Scan(p, pEnd, Decimal);
	Out.Negative = Decimal.Negative;
	Out.Magnitude = Decimal.Mantissa;
	if (Out.Type == EType::Real) ToReal(p, pEnd, Decimal, Out.Real);
	return Out.Type != EType::Invalid;
}
//---------------------------------------------------------------------

// Signs are unpredictable, avoid branches
template<std::floating_point T>
DEM_FORCE_INLINE static T LongToReal(uint64_t Mantissa, uint32_t FracDigits, bool Negative)
{
	using TBits = typename TRealFormat<T>::TBits;
	const auto Bits = ComputeReal<T, true>(Mantissa, -static_cast<int64_t>(FracDigits));
	return std::bit_cast<T>(Bits | (static_cast<TBits>(Negative) << (sizeof(TBits) * 8 - 1)));
}
//---------------------------------------------------------------------

template<std::floating_point T>
DEM_FORCE_INLINE static bool ParseLongAsReal(const char* p, const char* pEnd, T& Out)
{
	uint64_t Mantissa;
	uint32_t FracDigits;
	if (!ParseLongReal(p, pEnd, Mantissa, FracDigits)) return ParseAnyReal(p, pEnd, Out);
	Out = LongToReal<T>(Mantissa, FracDigits, *p == '-');
	return true;
}
//---------------------------------------------------------------------

bool ParseLong(const char* p, const char* pEnd, float& Out) { return ParseLongAsReal(p, pEnd, Out); }
bool ParseLong(const char* p, const char* pEnd, double& Out) { return ParseLongAsReal(p, pEnd, Out); }
//---------------------------------------------------------------------

bool ParseLong(const char* p, const char* pEnd, CNumber& Out)
{
	uint64_t Mantissa;
	uint32_t FracDigits;
	if (!ParseLongReal(p, pEnd, Mantissa, FracDigits)) return ParseAnyNumber(p, pEnd, Out);
	Out.Type = EType::Real;
	Out.Negative = (*p == '-');
	Out.Magnitude = Mantissa;
	Out.Real = LongToReal<double>(Mantissa, FracDigits, *p == '-');
	return true;
}
//---------------------------------------------------------------------

// Returns false if the value is too big for T, it is infinite then
template<std::floating_point T>
DEM_FORCE_INLINE static bool ExpToReal(const CSimple& Mantissa, int64_t Exp, T& Out)
{
	using TBits = typename TRealFormat<T>::TBits;
	const auto Bits = ComputeReal<T, false, true>(Mantissa.Mantissa, Exp);
	Out = std::bit_cast<T>(Bits | (static_cast<TBits>(Mantissa.Negative) << (sizeof(TBits) * 8 - 1)));
	return Bits != std::bit_cast<TBits>(std::numeric_limits<T>::infinity());
}
//---------------------------------------------------------------------

template<std::floating_point T>
DEM_FORCE_INLINE static bool ParseShortAsReal(const char* p, const char* pEnd, const char* pBegin, T& Out)
{
	CSimple Mantissa;
	int64_t Exp;
	if (!ParseShortExp(p, pEnd, pBegin, Mantissa, Exp)) return ParseAnyReal(p, pEnd, Out);
	return ExpToReal(Mantissa, Exp, Out);
}
//---------------------------------------------------------------------

bool ParseShort(const char* p, const char* pEnd, const char* pBegin, float& Out) { return ParseShortAsReal(p, pEnd, pBegin, Out); }
bool ParseShort(const char* p, const char* pEnd, const char* pBegin, double& Out) { return ParseShortAsReal(p, pEnd, pBegin, Out); }
//---------------------------------------------------------------------

bool ParseShort(const char* p, const char* pEnd, const char* pBegin, CNumber& Out)
{
	CSimple Mantissa;
	int64_t Exp;
	if (!ParseShortExp(p, pEnd, pBegin, Mantissa, Exp)) return ParseAnyNumber(p, pEnd, Out);
	Out.Type = EType::Real;
	Out.Negative = Mantissa.Negative;
	Out.Magnitude = Mantissa.Mantissa;
	ExpToReal(Mantissa, Exp, Out.Real);
	return true;
}
//---------------------------------------------------------------------

}
