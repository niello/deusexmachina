#pragma once
#include <cstddef>
#include <cstdint>

// What versions of the first pass share with each other and with CIndex, see HRDFirstPass.inl. A version for newer CPUs is built
// in its own file, which includes this one, so there must be no inline functions here and in headers included here.

// Changes the grammar, so it must be the same everywhere
#ifndef DEM_HRD_NESTED_COMMENTS
#define DEM_HRD_NESTED_COMMENTS 1
#endif

// Whether CIndex::Build() checks characters after backslashes. Without it strings with escapes are indexed faster, a wrong escape
// is read as a zero character and is found only where a value is checked without reading it, as Check() does.
// Trusted texts are never checked. Must be the same everywhere too.
#ifndef DEM_HRD_CHECK_ESCAPES
#define DEM_HRD_CHECK_ESCAPES 1
#endif

namespace DEM::HRD
{

// The end of a string has this bit set if the string has escapes. It limits texts to 2 GB.
inline constexpr uint32_t EscapesMark = 0x80000000;

// For CPUs with AVX2, BMI1, POPCNT and PCLMULQDQ. Crashes on other ones.
uint32_t* BuildEntriesAVX2(const char* pText, size_t Length, uint32_t* pOut, bool& HasEscapes, bool Trusted);

}
