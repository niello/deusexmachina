#pragma once
#include <StdCfg.h>
#include <System/System.h>
#include <array>
#include <bit>
#include <climits>
#include <cstdint>
#include <emmintrin.h>
#include <immintrin.h>
#include <string_view>

// Language elements of HRD. See Docs/FileFormats/HRD.md for the grammar.

// Whether CReader<false> checks the syntax of values it skips. Without it they are skipped faster, and only Check() finds errors in them.
// CReader<true> never checks them.
#ifndef DEM_HRD_CHECK_SKIPPED
#define DEM_HRD_CHECK_SKIPPED 1
#endif

namespace DEM::HRD
{

enum class EType : uint8_t
{
	Invalid,
	Null,
	Bool,
	Integer,
	Real,
	String,
	SingleQuotedString,
	Object,
	Array,
	Vector
};

inline constexpr int MaxDepth = 1024;

enum ECharClass : uint8_t
{
	Char_Space   = 0x01,
	Char_Struct  = 0x02,
	Char_Word    = 0x04,
	Char_Quote   = 0x08, // Starts a string, '<' included
	Char_WordEnd = 0x10, // Whitespace or a start of a comment. Isn't a token by itself after a word.
	Char_Escape  = 0x20  // Can follow a backslash in a string
};

inline constexpr auto CharClasses = []
{
	std::array<uint8_t, 256> Table{};
	for (int i = 0; i < 256; ++i)
	{
		const bool Word = (i >= 'a' && i <= 'z') || (i >= 'A' && i <= 'Z') || (i >= '-' && i <= ':') || i == '_' || i == '+' || i >= 0x80;
		if (Word) Table[i] |= Char_Word;
	}
	for (const char c : { ' ', '\t', '\n', '\r' }) Table[c] |= Char_Space | Char_WordEnd;
	for (const char c : { '{', '}', '[', ']', '(', ')', ',', '=' }) Table[c] |= Char_Struct;
	for (const char c : { '"', '\'', '<' }) Table[c] |= Char_Quote;
	Table['/'] |= Char_WordEnd;
	for (const char c : { 'n', 't', 'r', '\\', '"', '\'', '\r', '\n' }) Table[c] |= Char_Escape;
	return Table;
}();

DEM_FORCE_INLINE uint8_t ClassOf(char c) { return CharClasses[static_cast<uint8_t>(c)]; }

// Index of the lowest set bit of a value that is not zero. std::countr_zero checks the CPU on each call in builds for old CPUs.
// TZCNT needs no check, because a CPU without it runs its code as BSF, which gives the same for such values.
DEM_FORCE_INLINE uint32_t LowestBit(uint32_t Bits)
{
	n_assert_dbg(Bits);
#if defined(_MSC_VER) && !defined(__clang__)
	return _tzcnt_u32(Bits);
#else
	return static_cast<uint32_t>(std::countr_zero(Bits));
#endif
}
//---------------------------------------------------------------------

DEM_FORCE_INLINE uint32_t LowestBit(uint64_t Bits)
{
	n_assert_dbg(Bits);
#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)
	return static_cast<uint32_t>(_tzcnt_u64(Bits));
#else
	return static_cast<uint32_t>(std::countr_zero(Bits));
#endif
}
//---------------------------------------------------------------------

// The same, but zero is allowed and gives any value
DEM_FORCE_INLINE uint32_t LowestBitOrAny(uint64_t Bits)
{
#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)
	return static_cast<uint32_t>(_tzcnt_u64(Bits));
#else
	return static_cast<uint32_t>(std::countr_zero(Bits));
#endif
}
//---------------------------------------------------------------------

// How a token changes the nesting level. The end of the text closes everything.
inline constexpr auto LevelChanges = []
{
	std::array<int, 256> Table{};
	for (const char c : { '{', '[', '(' }) Table[c] = 1;
	for (const char c : { '}', ']', ')' }) Table[c] = -1;
	Table['\0'] = INT_MIN / 2;
	return Table;
}();

// What a character after a backslash means, except line breaks
inline constexpr auto EscapedChars = []
{
	std::array<char, 256> Table{};
	Table['n'] = '\n';
	Table['t'] = '\t';
	Table['r'] = '\r';
	for (const char c : { '\\', '"', '\'' }) Table[c] = c;
	return Table;
}();

// Not zeroed. Only Type and the field of that type are set when a value is read.
struct CNumber
{
	EType    Type;      // Integer or Real
	bool     Negative;
	uint64_t Magnitude; // Integer
	double   Real;      // Real

	CNumber() {} // Must exist. Without a constructor MSVC adds a stack check (/GS) to every function with such a local.
};

// The same as Out = { p, Length } but with one write. MSVC passes std::string_view by value as a copy in memory, and copying it
// right after its fields are written separately stalls the CPU.
DEM_FORCE_INLINE void SetString(std::string_view& Out, const char* p, size_t Length)
{
#if defined(_M_X64)
	Out = std::bit_cast<std::string_view>(_mm_set_epi64x(static_cast<int64_t>(Length), reinterpret_cast<int64_t>(p)));
	n_assert_dbg(Out.data() == p && Out.size() == Length);
#else
	Out = { p, Length };
#endif
}
//---------------------------------------------------------------------

// Any simple value for callers that don't know what to expect. Not zeroed like CNumber.
struct CScalar
{
	EType            Type; // For Object, Array and Vector the value is not read
	bool             Bool;
	CNumber          Number;
	union { std::string_view String; }; // The union keeps it from being zeroed by its own constructor

	CScalar() {} // Must exist, see CNumber
};

}
