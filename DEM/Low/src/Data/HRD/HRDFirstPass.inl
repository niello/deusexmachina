// The first pass of parsing, see CIndex. It is written once for all sets of CPU instructions. A file includes this code and calls
// BuildEntries with a type that wraps the instructions, like CSimd128.
//
// One of such files is built for newer CPUs than the rest of the program. If it shared a function with other files, the linker
// could keep its copy for all of them, and the program would crash on older CPUs. So everything here is internal and calls only
// intrinsics and functions of C. Headers are included by the file itself, before it changes the set of instructions:
// HRDFirstPass.h, StdCfg.h, immintrin.h and cstring. The file also defines LowestBit and LowestBitOrAny or takes them
// from HRDTypes.h.
//
// MSVC builds the SSE versions slower after some changes that look harmless. Lines that it depends on have a note.
// That is also why LowestBit and LowestBitOrAny are not parts of TSimd.

namespace DEM::HRD
{
namespace
{

// Positions of set bits for each value of a byte. The SSE versions read it through functions like the ones of std::array,
// MSVC depends on that.
struct CBitPositions
{
	struct CRow
	{
		uint8_t Bytes[8];

		constexpr const uint8_t* data() const { return Bytes; }
	};

	CRow Rows[256];

	constexpr const CRow& operator [](size_t Index) const { return Rows[Index]; }
};

alignas(64) constexpr CBitPositions BitPositions = []
{
	CBitPositions Table{};
	for (int i = 0; i < 256; ++i)
		for (int Bit = 0, Count = 0; Bit < 8; ++Bit)
			if (i & (1 << Bit)) Table.Rows[i].Bytes[Count++] = static_cast<uint8_t>(Bit);
	return Table;
}();

// Takes references like std::min, MSVC depends on that
constexpr const size_t& Min(const size_t& a, const size_t& b) { return b < a ? b : a; }
//---------------------------------------------------------------------

// Each bit of the result is a xor of the same bit and all lower ones
template<bool PCLMULQDQ>
DEM_FORCE_INLINE uint64_t PrefixXor(uint64_t Bits)
{
#if defined(_M_X64) || defined(__x86_64__)
	if constexpr (PCLMULQDQ)
		return static_cast<uint64_t>(_mm_cvtsi128_si64(_mm_clmulepi64_si128(_mm_cvtsi64_si128(static_cast<int64_t>(Bits)), _mm_set1_epi8(-1), 0)));
#endif
	for (int Shift = 1; Shift < 64; Shift *= 2) Bits ^= Bits << Shift;
	return Bits;
}
//---------------------------------------------------------------------

// A bit for each of 64 characters
struct CBlockMasks
{
	uint64_t Struct = 0;
	uint64_t WordOrStruct = 0;
	uint64_t Known = 0; // Whitespaces, words and structural characters
};

// Adds masks of the register at the offset and of all that follow it. A loop is not unrolled by MSVC, and masks are kept in memory then.
// Returns all these registers combined by OR.
// A slash is not a word character here and is not known. Then a block without slashes does no work to find comments,
// and the caller tells a comment from a slash of a word.
template<typename TSimd, int Offset = 0>
DEM_FORCE_INLINE typename TSimd::TReg Analyze(const char* pBlock, CBlockMasks& Masks)
{
	using S = TSimd;
	const auto v = S::Load(pBlock + Offset);

	typename S::TReg IsStruct, IsWordOrStruct, IsKnown; // Results are in high bits
	if constexpr (S::HasShuffle)
	{
		// A character belongs to a class if the values for both its nibbles share a bit of this class.
		// Structural characters have bits 0x20 and higher, words 0x04 and higher, whitespaces only lower ones.
		static constexpr uint8_t ByLowNibble[16] = { 0x09, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x58, 0x5A, 0x1A, 0x94, 0x50, 0xB6, 0x14, 0x10 };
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
		IsWordOrStruct = S::AndNot(S::Equal(v, S::Fill('/')), S::Or(S::Or(S::Or(IsLetter, IsOtherWord), v), IsStruct));
		const auto IsSpace = S::Or(S::Or(S::Equal(v, S::Fill(' ')), S::Equal(v, S::Fill('\t'))), S::Or(S::Equal(v, S::Fill('\n')), S::Equal(v, S::Fill('\r'))));
		IsKnown = S::Or(IsSpace, IsWordOrStruct);
	}

	Masks.Struct |= static_cast<uint64_t>(S::Mask(IsStruct)) << Offset;
	Masks.WordOrStruct |= static_cast<uint64_t>(S::Mask(IsWordOrStruct)) << Offset;
	Masks.Known |= static_cast<uint64_t>(S::Mask(IsKnown)) << Offset;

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
DEM_FORCE_INLINE void FindQuotes(const char* pBlock, CQuoteMasks& Masks)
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
uint64_t Find(const char* p, char c)
{
	uint64_t Result = 0;
	for (int i = 0; i < 64; i += TSimd::Size)
		Result |= static_cast<uint64_t>(TSimd::Mask(TSimd::Equal(TSimd::Load(p + i), TSimd::Fill(c)))) << i;
	return Result;
}
//---------------------------------------------------------------------

// Returns pEnd if there are no such characters
template<typename TSimd>
DEM_FORCE_INLINE const char* FindFirst(const char* p, const char* pEnd, char a, char b)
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
const char* FindRawStringEnd(const char* p, const char* pEnd)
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
const char* FindBlockCommentEnd(const char* p, const char* pEnd)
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

	// Declared, because Clang builds only declared functions for the instructions that the including file sets
	CUTF8Checker() = default;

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
		// ASCII after ASCII has nothing to check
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

bool IsUTF8Tail(uint8_t c) { return (c & 0xC0) == 0x80; }
//---------------------------------------------------------------------

// Without shuffles
template<typename TSimd>
bool IsValidUTF8Plain(const char* pText, size_t Length)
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
bool IsValidUTF8(const char* pText, size_t Length)
{
	if constexpr (!TSimd::HasShuffle) return IsValidUTF8Plain<TSimd>(pText, Length);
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

// Entries for each of 8 bytes of bits. Not a loop, because MSVC unrolls one only in a build for AVX2, and the first pass
// is much slower without that.
template<typename TSimd, int Byte = 0>
DEM_FORCE_INLINE void WriteBytes(uint32_t* pOut, typename TSimd::TReg Offsets, const uint8_t* pBits, const uint8_t* pStarts)
{
	TSimd::WriteOffsets(pOut + pStarts[Byte], Offsets, pBits[Byte]);
	if constexpr (Byte < 7) WriteBytes<TSimd, Byte + 1>(pOut, TSimd::NextOffsets(Offsets), pBits, pStarts);
}
//---------------------------------------------------------------------

// Writes Count entries one by one, with no branch on how many bits are set. Extra ones are written over by the next block.
template<typename TSimd, int Count>
DEM_FORCE_INLINE void WritePlain(uint32_t* pOut, uint32_t Base, uint64_t Bits)
{
	for (int i = 0; i < Count; ++i)
	{
		pOut[i] = Base + LowestBitOrAny(Bits);
		Bits = TSimd::ClearLowestBit(Bits);
	}
}
//---------------------------------------------------------------------

// Writes up to 64 entries. A block with up to Few entries gets Few plain writes. Other blocks get vector steps,
// which cost the same for any number of entries.
// ManyFirst only swaps the ways, because the compiler keeps the order of the source. They are written twice.
// As separate functions they make a build for AVX2 slower.
template<typename TSimd, bool ManyFirst, int Few>
DEM_FORCE_INLINE uint32_t* WriteEntries(uint32_t* pOut, uint32_t Base, uint64_t Bits)
{
	// Bits of all 8 bytes are counted at once, the vector way needs the sums anyway
	uint64_t Counts = Bits - ((Bits >> 1) & 0x5555555555555555);
	Counts = (Counts & 0x3333333333333333) + ((Counts >> 2) & 0x3333333333333333);
	Counts = (Counts + (Counts >> 4)) & 0x0F0F0F0F0F0F0F0F;
	const uint64_t Ends = Counts * 0x0101010101010101; // Each byte is a sum of all counts up to it
	const uint32_t Count = static_cast<uint32_t>(Ends >> 56);
	if constexpr (ManyFirst)
	{
		if (Count > Few)
		{
			const uint64_t Starts = Ends << 8;
			uint8_t BitBytes[8], StartBytes[8];
			std::memcpy(BitBytes, &Bits, 8);
			std::memcpy(StartBytes, &Starts, 8);
			WriteBytes<TSimd>(pOut, TSimd::FillOffsets(Base), BitBytes, StartBytes);
			return pOut + Count;
		}

		WritePlain<TSimd, Few>(pOut, Base, Bits);
		return pOut + Count;
	}
	else
	{
		if (Count <= Few)
		{
			// Mostly blocks with parts of long strings
			WritePlain<TSimd, Few>(pOut, Base, Bits);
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
}
//---------------------------------------------------------------------

// Marks strings with escapes among entries of a block. Marks are bits of their closing quotes.
template<typename TSimd>
DEM_FORCE_INLINE void MarkEntries(uint32_t* pEntries, uint64_t Bits, uint64_t Marks)
{
	for (; Marks; Marks = TSimd::ClearLowestBit(Marks))
	{
		const uint64_t Below = (Marks & (0 - Marks)) - 1;
		pEntries[TSimd::CountBits(Bits & Below)] |= EscapesMark;
	}
}
//---------------------------------------------------------------------

// For rare places, to keep one more copy of that code out of the loop
template<typename TSimd>
DEM_NO_INLINE uint32_t* WriteEntriesRarely(uint32_t* pOut, uint32_t Base, uint64_t Bits) { return WriteEntries<TSimd, false, 4>(pOut, Base, Bits); }
//---------------------------------------------------------------------

uint64_t BitsFrom(uint32_t Bit) { return Bit < 64 ? (~0ull << Bit) : 0; }
//---------------------------------------------------------------------

// Characters after each odd backslash of a sequence. EscapesNext is the state between blocks.
DEM_FORCE_INLINE uint64_t FindEscaped(uint64_t Backslash, uint64_t& EscapesNext)
{
	constexpr uint64_t OddBits = 0xAAAAAAAAAAAAAAAA;
	const uint64_t First = EscapesNext;
	const uint64_t Unescaped = Backslash & ~First;
	const uint64_t Series = (((Unescaped << 1) | OddBits) - Unescaped) ^ OddBits; // Carries go through sequences of backslashes
	EscapesNext = (Series & Backslash) >> 63;
	return Series ^ (Backslash | First);
}
//---------------------------------------------------------------------

// Is each of the escaped characters allowed after a backslash. Rare, so it is kept out of the loop of the first pass.
template<typename TSimd>
DEM_NO_INLINE bool AreEscapesValid(const char* pBlock, uint64_t Escaped)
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
	else return TSimd::AreEscapesValid(pBlock, Escaped);
}
//---------------------------------------------------------------------

template<typename TSimd, char Quote, int Offset = 0>
DEM_FORCE_INLINE uint64_t FindQuoteOrBackslash(const char* pBlock, typename TSimd::TReg& Chars)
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
DEM_FORCE_INLINE size_t FindStringEnd(const char* pText, size_t Pos, size_t Length, typename TSimd::TReg& Scanned)
{
	// MSVC may keep Scanned in memory, and this loop becomes twice slower if it is updated here
	auto Chars = TSimd::Zero();
	for (; Pos + 64 <= Length; Pos += 64)
	{
		if (const uint64_t Found = FindQuoteOrBackslash<TSimd, Quote>(pText + Pos, Chars))
		{
			Pos += LowestBit(Found);
			break;
		}
	}
	// The caller passes zero, but with an assignment here the SSSE3 version is slower
	Scanned = TSimd::Or(Scanned, Chars);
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

// The same as FindStringEnd, but from a backslash, and backslashes don't stop it. Returning to the usual analysis at each of them
// is slow when a long string has many. Not inlined, because this code inside the loop of FindStringEnd makes that loop much slower.
template<typename TSimd>
DEM_NO_INLINE CStringEnd FindEscapedStringEnd(const char* pText, size_t Pos, size_t Length, char Quote, bool Trusted)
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
				if (DEM_HRD_CHECK_ESCAPES && !Trusted && !AreEscapesValid<TSimd>(pBlock, Inside)) return { SIZE_MAX, 0, 0, false };
				HasEscapes = true;
			}
		}
		if (End) return { Pos + LowestBit(End), 0, HighBits, HasEscapes };
	}
	return { Pos, EscapesNext, HighBits, HasEscapes };
}
//---------------------------------------------------------------------

// When inlined, MSVC ends the caller with upper halves of AVX registers in use, and SSE code that follows gets slow
template<typename TSimd>
DEM_NO_INLINE bool HasHighBits(const typename TSimd::TReg& a) { return TSimd::Mask(a) != 0; }
//---------------------------------------------------------------------

// pOut must have room for Length + 16 entries. Returns the end of what is written or null if there is an error.
template<typename TSimd>
uint32_t* BuildEntries(const char* pText, size_t Length, uint32_t* pOut, bool& HasEscapes, bool Trusted)
{
	const char* const pEnd = pText + Length;
	size_t Pos = (Length >= 3 && !std::memcmp(pText, "\xEF\xBB\xBF", 3)) ? 3 : 0;
	uint64_t PrevWord = 0;
	uint64_t EscapesNext = 0;
	auto AllChars = TSimd::Zero(); // All characters combined by OR. UTF-8 is checked after the pass, and only if some is not ASCII.
	uint64_t Open = 0; // All bits if a string continues from the previous block
	uint64_t OpenDouble = 0; // The same if its quotes are double
	uint64_t ToMark = 0; // Escaped characters of strings that are not marked yet
	CQuoteMasks NextQuotes; // Of the block at NextQuotesPos
	size_t NextQuotesPos = SIZE_MAX;
	char Tail[64];

	// Entries of a block are written one block later. WriteEntries branches on their number, which is unpredictable,
	// and a wrong guess costs much less when the number is already known.
	uint64_t PendingBits = 0;
	uint32_t PendingBase = 0;

	// Strings with escapes are marked after their entries are written, at the next block with strings or later
	uint64_t PendingMarks = 0; // Their closing quotes
	uint64_t MarkedBits = 0; // All entries of their block
	uint32_t* pMarked = nullptr; // Where these entries start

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
		uint64_t Special = ~Masks.Known; // Quotes and slashes too

		// A block without strings and comments ends here, so it doesn't pay for values of the code below, which MSVC keeps in memory
		if (!(Special | Open))
		{
			const uint64_t Bits = Struct | (Word ^ ((Word << 1) | PrevWord));
			pOut = WriteEntries<TSimd, false, TSimd::FewEntries>(pOut, PendingBase, PendingBits);
			PendingBits = Bits;
			PendingBase = static_cast<uint32_t>(Pos);
			PrevWord = Word >> 63;
			Pos += 64;
			continue;
		}

		uint64_t Code = ~0ull;
		uint64_t Bits = 0;
		uint64_t Strings = 0;
		size_t Close = 0;
		size_t Resume = 0; // Where the code begins after a long token

		// Quotes are found one block ahead, to know if a string covers the whole next block before that block is analyzed
		if (NextQuotesPos != Pos)
		{
			NextQuotes = {};
			FindQuotes<TSimd>(pBlock, NextQuotes);
		}
		uint64_t Double = NextQuotes.Double;
		uint64_t Single = NextQuotes.Single;
		const uint64_t Backslash = NextQuotes.Backslash;
		if (Length - Pos >= 128)
		{
			NextQuotes = {};
			FindQuotes<TSimd>(pBlock + 64, NextQuotes);
			NextQuotesPos = Pos + 64;
		}

		// A backslash outside of strings is an error, or it is in a comment or in a raw string, where nothing can be broken by this
		uint64_t Escaped = 0;
		if (Backslash | EscapesNext) [[unlikely]]
		{
			Escaped = FindEscaped(Backslash, EscapesNext);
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
					else if (pStart[1] == '*')
					{
						pNext = FindBlockCommentEnd<TSimd>(pStart + 2, pEnd);
						if (!pNext) return nullptr;
					}
					else
					{
						// A slash of a word. All such slashes of the block become word characters at once.
						const uint64_t Slash = Find<TSimd>(pBlock, '/');
						const char After = pText[Min(Pos + 64, Length)];
						const uint64_t AfterSlash = ((Slash | Find<TSimd>(pBlock, '*')) >> 1) | (static_cast<uint64_t>(After == '/' || After == '*') << 63);
						const uint64_t InWords = Slash & ~AfterSlash;
						Word |= InWords;
						Special &= ~InWords;
						Double &= Special;
						Single &= Special;
						continue;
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
			if (DEM_HRD_CHECK_ESCAPES && !Trusted && !AreEscapesValid<TSimd>(pBlock, Escaped & Strings)) return nullptr;
			ToMark |= Escaped & Strings;
		}
		Code &= ~Strings;

		Word &= Code;
		Bits |= (Struct & Code) | (Word ^ ((Word << 1) | PrevWord)); // Starts and ends of words
		pOut = WriteEntries<TSimd, TSimd::ManyEntriesFirstInStrings, TSimd::FewEntriesInStrings>(pOut, PendingBase, PendingBits);
		if (PendingMarks) [[unlikely]]
		{
			MarkEntries<TSimd>(pMarked, MarkedBits, PendingMarks);
			PendingMarks = 0;
		}
		PendingBits = Bits;
		PendingBase = static_cast<uint32_t>(Pos);
		if (ToMark) [[unlikely]]
		{
			// A borrow goes up from each escaped character and clears the next quote, which closes its string.
			// If it leaves the block, the string continues, and bit 0 does the same in the next block.
			const uint64_t Quotes = Bits & Strings;
			PendingMarks = Quotes & ~(Quotes - ToMark);
			MarkedBits = Bits;
			pMarked = pOut;
			ToMark = (ToMark > Quotes);
			HasEscapes = true;
		}

		Pos += 64;
		if (Resume) [[unlikely]]
		{
			// The closing delimiter goes after all entries of this block
			pOut = WriteEntriesRarely<TSimd>(pOut, PendingBase, PendingBits);
			PendingBits = 0;
			MarkEntries<TSimd>(pMarked, MarkedBits, PendingMarks);
			PendingMarks = 0;
			if (Close) *pOut++ = static_cast<uint32_t>(Close);
			PrevWord = 0;
			EscapesNext = 0;
			auto Skipped = TSimd::Zero();
			for (; Pos < Resume; Pos += TSimd::Size) Skipped = TSimd::Or(Skipped, TSimd::Load(pText + Min(Pos, Resume - TSimd::Size)));
			AllChars = TSimd::Or(AllChars, Skipped);
			Pos = Resume;
		}
		else
		{
			PrevWord = Word >> 63;
			// If a string covers the whole next block, look only for its end. The quotes go first, because whether a short string
			// is open here is unpredictable.
			const uint64_t NextEnd = (NextQuotes.Double & OpenDouble) | (NextQuotes.Single & ~OpenDouble);
			if (!(NextEnd | EscapesNext) && Open && NextQuotesPos == Pos)
			{
				// A branch, because a calculated quote would delay the next block
				// AllChars itself is not passed. With its address taken MSVC stores it once more in each block.
				auto Scanned = TSimd::Zero();
				if (OpenDouble) Pos = FindStringEnd<TSimd, '"'>(pText, Pos, Length, Scanned);
				else Pos = FindStringEnd<TSimd, '\''>(pText, Pos, Length, Scanned);
				AllChars = TSimd::Or(AllChars, Scanned);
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

	pOut = WriteEntriesRarely<TSimd>(pOut, PendingBase, PendingBits);
	MarkEntries<TSimd>(pMarked, MarkedBits, PendingMarks);

	// The first one can be an end of a word. The others are for readers that load several entries at once, see CCursor::SkipBrackets.
	for (int i = 0; i < 4; ++i) *pOut++ = static_cast<uint32_t>(Length);

	return (Trusted || !HasHighBits<TSimd>(AllChars) || IsValidUTF8<TSimd>(pText, Length)) ? pOut : nullptr;
}
//---------------------------------------------------------------------

}
}
