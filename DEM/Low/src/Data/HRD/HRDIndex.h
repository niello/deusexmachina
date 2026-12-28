#pragma once
#include <Data/HRD/HRDFirstPass.h>
#include <memory>
#include <string_view>

namespace DEM::HRD
{

// Offsets of all tokens of a text, the first stage of parsing. CReader walks it.
// A word or a string takes two entries, its start and its end. An end of a word can also be a start of the next token.
// Memory is reused when another text is indexed.
class CIndex
{
protected:

	std::unique_ptr<uint32_t[]> _Entries;
	std::unique_ptr<char[]>     _Decoded;
	size_t                      _Capacity = 0;
	size_t                      _DecodedCapacity = 0;
	size_t                      _Count = 0;
	const char*                 _pText = nullptr;
	size_t                      _TextLength = 0;

	friend class CCursor;

	void DecodeString(const uint32_t* pEntry, std::string_view& Out) const;

public:

	// The text must be followed by a zero byte and must exist while it is read. Fails on errors in strings, comments,
	// characters and UTF-8, the order of tokens and the syntax of words are not checked here.
	// Trusted is for texts that were checked before, see CReader. UTF-8 and escaped characters are not checked in them.
	[[nodiscard]] bool Build(const char* pText, size_t Length, bool Trusted = false);

#if !DEM_HRD_CHECK_ESCAPES
	// What Build() has left unchecked. Only for strings with EscapesMark.
	bool AreEscapesValid(const uint32_t* pEntry) const;
#endif

	const char*     GetText() const { return _pText; }
	const uint32_t* begin() const { return _Entries.get(); }
	const uint32_t* end() const { return _Entries.get() + _Count; }
};

}
