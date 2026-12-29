#pragma once
#include <Data/HRD/HRDIndex.h>
#include <Data/HRD/HRDNumbers.h>
#include <cstring>
#include <new>
#include <span>

// Pull reader of HRD language elements. Knows nothing about C++ types that values are loaded to.
//
//	HRD::CIndex Index;
//	if (!Index.Build(pText, Length) || !HRD::Check(HRD::CReader<>(Index))) return HRD::DescribeError(FileName, { pText, Length });
//	HRD::CReader<true> Reader(Index);
//
// A caller asks for what it expects. Read* returns false and leaves the value in place if it has another type,
// so the caller can Skip() it. After a syntax error all calls return false and IsValid() is false.
//
// Strings are always decoded. They point to the text or to memory of the index, so they are valid until any of them is destroyed or reused.
// One index must not be read by several threads at once.
//
// Check() is optional. Without it loading is faster, but errors are found only when the reader comes to them, when
// a part of the data is already loaded.
//
// CReader<true> doesn't check the syntax, so it skips values faster. It is for texts that passed Check() at any time before,
// e.g. when the game was packed. UTF-8 and escaped characters in them can be left unchecked too, see CIndex::Build(). If such a text gets damaged,
// values may be wrong, but the reader never leaves the text.

namespace DEM::HRD
{

// Walks the index. Doesn't check anything.
class CCursor
{
protected:

	const char*     _pText;
	const CIndex*   _pIndex;
	const uint32_t* _pEntry; // The current one. Must be the last field, see ReaderAlignment.

public:

	explicit CCursor(const CIndex& Index) : _pText(Index.GetText()), _pIndex(&Index), _pEntry(Index.begin()) {}

	const char* GetBegin() const { return _pText; }
	const char* GetEnd() const { return _pText + _pIndex->_TextLength; }
	size_t      GetOffset() const { return *_pEntry; }

	// To return to a token. Copying a whole cursor right after a move stalls the CPU.
	const uint32_t* GetPos() const { return _pEntry; }
	void            SetPos(const uint32_t* pEntry) { _pEntry = pEntry; }

	char        Char() const { return _pText[*_pEntry]; } // The first character of the current token
	void        Advance() { ++_pEntry; }                  // Only for punctuation

	// Moves over a separator if there is one. Writes the position twice to force a branch. It is predictable,
	// and a calculated position would delay the next token until the current one is analyzed.
	DEM_FORCE_INLINE void MoveTo(const uint32_t* pEntry, char Separator)
	{
		_pEntry = pEntry;
		if (_pText[*pEntry] == Separator) _pEntry = pEntry + 1;
	}

	DEM_FORCE_INLINE std::string_view PeekWord() const { return { _pText + _pEntry[0], _pEntry[1] - _pEntry[0] }; }
	DEM_FORCE_INLINE void SkipWord(char Separator)
	{
		const uint32_t* const pEntry = _pEntry;
		if (ClassOf(_pText[pEntry[1]]) & Char_WordEnd) MoveTo(pEntry + 2, Separator);
		else MoveTo(pEntry + 1, Separator);
	}

	DEM_FORCE_INLINE void ReadString(std::string_view& Out, char Separator)
	{
		const uint32_t* const pEntry = _pEntry;
		const char* const pStart = _pText + pEntry[0];
		const uint32_t OpenSize = 1 + (*pStart == '<');
		const uint32_t End = pEntry[1];
		MoveTo(pEntry + 2, Separator);
		if (End & EscapesMark) _pIndex->DecodeString(pEntry, Out);
		else SetString(Out, pStart + OpenSize, End - pEntry[0] - OpenSize);
	}

	bool IsStringEscaped() const { return (_pEntry[1] & EscapesMark) != 0; }

	// Only for a string that is not escaped
	DEM_FORCE_INLINE std::string_view PeekPlainString() const
	{
		const char* const pStart = _pText + _pEntry[0];
		const uint32_t OpenSize = 1 + (*pStart == '<');
		return { pStart + OpenSize, _pEntry[1] - _pEntry[0] - OpenSize };
	}

	void SkipString(char Separator) { MoveTo(_pEntry + 2, Separator); }

	// For checks of the syntax. Returns false at an escape that Build() has left unchecked and that is wrong.
	DEM_FORCE_INLINE bool SkipCheckedString(char Separator)
	{
#if !DEM_HRD_CHECK_ESCAPES
		if (IsStringEscaped() && !_pIndex->AreEscapesValid(_pEntry)) [[unlikely]] return false;
#endif
		SkipString(Separator);
		return true;
	}

	DEM_FORCE_INLINE int LevelChange(uint64_t Entry) const { return LevelChanges[static_cast<uint8_t>(_pText[static_cast<uint32_t>(Entry) & ~EscapesMark])]; }

	// Skips an object, an array or a vector by counting brackets. The speed is limited by the number of loads,
	// so entries are loaded by two. MSVC doesn't unroll this loop itself.
	DEM_FORCE_INLINE void SkipBrackets(char Separator)
	{
		const uint32_t* pEntry = _pEntry;
		int Level = 0;
		while (true)
		{
			uint64_t Two;
			std::memcpy(&Two, pEntry, sizeof(Two));
			if ((Level += LevelChange(Two)) <= 0) return MoveTo(pEntry + 1, Separator);
			if ((Level += LevelChange(Two >> 32)) <= 0) return MoveTo(pEntry + 2, Separator);
			std::memcpy(&Two, pEntry + 2, sizeof(Two));
			if ((Level += LevelChange(Two)) <= 0) return MoveTo(pEntry + 3, Separator);
			if ((Level += LevelChange(Two >> 32)) <= 0) return MoveTo(pEntry + 4, Separator);
			pEntry += 4;
		}
	}
};

// The entry pointer of the cursor and the depth are written for each value and must share a cache line, otherwise cheap values
// are read slower. So the pointer ends the cursor, the fields of the reader follow it and the reader is aligned to 16 bytes.
// Optimized MSVC code for x86 doesn't copy an over-aligned object passed by value, so 32-bit builds are left unaligned.
#if DEM_CPU_64
inline constexpr size_t ReaderAlignment = 16;
#else
inline constexpr size_t ReaderAlignment = alignof(size_t);
#endif

template<bool Trusted = false>
class alignas(ReaderAlignment) CReader
{
protected:

	// Replaces a failure flag, which would not fit in the same 16 bytes. Real offsets are below EscapesMark.
	static constexpr uint32_t NoError = UINT32_MAX;

	CCursor  _Cursor;
	int      _Depth = 0;
	uint32_t _ErrorOffset = NoError;

	enum EStart : uint8_t { Start_None, Start_Word, Start_String, Start_Object, Start_Array, Start_Vector };

	static constexpr auto Starts = []
	{
		std::array<uint8_t, 256> Table{};
		for (int i = 0; i < 256; ++i)
			if (CharClasses[i] & Char_Word) Table[i] = Start_Word;
		for (const char c : { '"', '\'', '<' }) Table[c] = Start_String;
		Table['{'] = Start_Object;
		Table['['] = Start_Array;
		Table['('] = Start_Vector;
		return Table;
	}();

	static EStart StartOf(char c) { return static_cast<EStart>(Starts[static_cast<uint8_t>(c)]); }

	// Rare. Not inlined, so that functions that can fail stay short.
	DEM_NO_INLINE bool Fail()
	{
		if (IsValid()) _ErrorOffset = static_cast<uint32_t>(_Cursor.GetOffset());
		return false;
	}

	bool Open(char Bracket)
	{
		// Fail() changes nothing in a reader that is not valid. With a plain return here MSVC keeps a lot of values on the stack
		// in a caller that loops over keys with the trusted reader.
		if (!IsValid()) return Fail();
		if (_Cursor.Char() != Bracket) return false;
		if constexpr (!Trusted)
			if (_Depth >= MaxDepth) return Fail();
		_Cursor.Advance();
		++_Depth;
		return true;
	}

	bool Close()
	{
		_Cursor.MoveTo(_Cursor.GetPos() + 1, ',');
		--_Depth;
		return false;
	}

	// Rare, and when inlined, slows down reading of normal keys. A reference to the key here would force all keys to memory.
	DEM_NO_INLINE std::string_view ReadEscapedKey()
	{
		std::string_view Key;
		_Cursor.ReadString(Key, '=');
		return Key;
	}

	// When there is no key. Not inlined, to keep NextKey short in loops over keys.
	DEM_NO_INLINE bool EndObject()
	{
		const char c = _Cursor.Char();
		if (c == '}' && _Depth) return Close();
		if (!_Depth && c == '\0') return false; // The end of the text, zeros inside it don't get to the index
		return Fail();
	}

	// Numbers never start with a letter, except inf and nan
	static bool IsKeywordStart(char c) { return static_cast<uint8_t>(c) > '9'; }

	static uint32_t LoadChars(const char* p)
	{
		uint32_t Chars;
		std::memcpy(&Chars, p, 4);
		return Chars;
	}

	static bool ParseNull(std::string_view Word) { return Word.size() == 4 && LoadChars(Word.data()) == LoadChars("null"); }

	// Doesn't branch on the value, which is unpredictable. There is always at least one byte after the word.
	static bool ParseBool(std::string_view Word, bool& Out)
	{
		if (Word.size() < 4) return false;
		const uint32_t Chars = LoadChars(Word.data());
		const bool IsTrue = (Word.size() == 4) & (Chars == LoadChars("true"));
		const bool IsFalse = (Word.size() == 5) & (Chars == LoadChars("fals")) & (Word.data()[4] == 'e');
		if (!(IsTrue | IsFalse)) return false;
		Out = IsTrue;
		return true;
	}

	static EType ClassifyWord(std::string_view Word, const char* pBegin)
	{
		if (IsKeywordStart(Word[0]))
		{
			bool Value;
			if (ParseBool(Word, Value)) return EType::Bool;
			if (ParseNull(Word)) return EType::Null;
		}
		return Numbers::Classify(Word.data(), Word.data() + Word.size(), pBegin);
	}

	// Moves only if the word is converted successfully
	template<typename F>
	bool ReadWordAs(F Convert)
	{
		if (!IsValid() || StartOf(_Cursor.Char()) != Start_Word) return false;
		if (!Convert(_Cursor.PeekWord())) [[unlikely]] return false;
		_Cursor.SkipWord(',');
		return true;
	}

	static constexpr uint32_t BitOf(EType Type) { return 1u << static_cast<int>(Type); }

	// The functions below walk with a copy of the cursor. The compiler keeps it in registers, while each move
	// of the reader's own cursor goes through memory and delays the next one.

	// From the first element to the closing bracket. ElementType is Invalid for an empty vector.
	// Returns false at what is wrong.
	DEM_FORCE_INLINE static bool SkipVectorElements(CCursor& Cursor, EType& ElementType)
	{
		constexpr uint32_t BothNumbers = BitOf(EType::Integer) | BitOf(EType::Real);
		uint32_t Types = 0;
		while (true)
		{
			switch (StartOf(Cursor.Char()))
			{
				case Start_Word:
				{
					const auto Type = ClassifyWord(Cursor.PeekWord(), Cursor.GetBegin());
					if (Type == EType::Invalid || Type == EType::Null) return false;
					Types |= BitOf(Type);
					Cursor.SkipWord(',');
					break;
				}
				case Start_String:
				{
					Types |= BitOf((Cursor.Char() == '\'') ? EType::SingleQuotedString : EType::String);
					if (!Cursor.SkipCheckedString(',')) return false;
					break;
				}
				default:
				{
					if (Cursor.Char() != ')') return false;
					ElementType = (Types == BothNumbers) ? EType::Real : Types ? static_cast<EType>(LowestBit(Types)) : EType::Invalid;
					return true;
				}
			}

			if ((Types & (Types - 1)) && Types != BothNumbers) return false;
		}
	}

	// Checks a value of any type and moves after it. Returns false at what is wrong.
	DEM_FORCE_INLINE static bool SkipChecked(CCursor& Cursor, const int StartDepth)
	{
		uint64_t IsObject[MaxDepth / 64 + 1];
		int Depth = StartDepth;
		bool InObject = false;
		do
		{
			const char c = Cursor.Char();
			if (Depth > StartDepth && c == (InObject ? '}' : ']'))
			{
				Cursor.MoveTo(Cursor.GetPos() + 1, ',');
				if (--Depth > StartDepth) InObject = (IsObject[(Depth - 1) / 64] >> ((Depth - 1) % 64)) & 1;
				continue;
			}

			if (InObject)
			{
				const auto Class = ClassOf(c);
				if (Class & Char_Word) Cursor.SkipWord('=');
				else if (Class & Char_Quote)
				{
					if (!Cursor.SkipCheckedString('=')) return false;
				}
				else return false;
			}

			switch (StartOf(Cursor.Char()))
			{
				case Start_Word:
				{
					if (ClassifyWord(Cursor.PeekWord(), Cursor.GetBegin()) == EType::Invalid) return false;
					Cursor.SkipWord(',');
					break;
				}
				case Start_String:
				{
					if (!Cursor.SkipCheckedString(',')) return false;
					break;
				}
				case Start_Vector:
				{
					if (Depth >= MaxDepth) return false;
					Cursor.Advance();
					EType ElementType;
					if (!SkipVectorElements(Cursor, ElementType)) return false;
					Cursor.MoveTo(Cursor.GetPos() + 1, ',');
					break;
				}
				case Start_Object:
				case Start_Array:
				{
					if (Depth >= MaxDepth) return false;
					InObject = (Cursor.Char() == '{');
					Cursor.Advance();
					auto& Bits = IsObject[Depth / 64];
					const uint64_t Bit = 1ull << (Depth % 64);
					Bits = InObject ? (Bits | Bit) : (Bits & ~Bit);
					++Depth;
					break;
				}
				default: return false;
			}
		}
		while (Depth > StartDepth);
		return true;
	}

	// Not inlined, because its setup would slow down Skip() of words and strings
	DEM_NO_INLINE bool SkipNested()
	{
		CCursor Cursor = _Cursor;
		const bool Skipped = SkipChecked(Cursor, _Depth);
		_Cursor.SetPos(Cursor.GetPos());
		return Skipped || Fail();
	}

public:

	explicit CReader(const CIndex& Index) : _Cursor(Index) {}

	size_t GetOffset() const { return _Cursor.GetOffset(); }
	size_t GetErrorOffset() const { return _ErrorOffset; } // Only for a reader that is not valid

	// To be checked once after everything is read
	bool IsValid() const { return _ErrorOffset == NoError; }

	EType PeekType()
	{
		if (!IsValid()) return EType::Invalid;
		switch (StartOf(_Cursor.Char()))
		{
			case Start_Word:
			{
				const auto Type = ClassifyWord(_Cursor.PeekWord(), _Cursor.GetBegin());
				if (Type == EType::Invalid) Fail();
				return Type;
			}
			case Start_String: return (_Cursor.Char() == '\'') ? EType::SingleQuotedString : EType::String;
			case Start_Object: return EType::Object;
			case Start_Array:  return EType::Array;
			case Start_Vector: return EType::Vector;
			default:           Fail(); return EType::Invalid;
		}
	}

	bool BeginObject() { return Open('{'); }
	bool BeginArray() { return Open('['); }

	// ElementType is Invalid for an empty vector
	bool BeginVector(EType& ElementType)
	{
		if (!Open('(')) return false;
		if constexpr (!Trusted)
		{
			// The reader stays at the first element
			CCursor Cursor = _Cursor;
			if (SkipVectorElements(Cursor, ElementType)) return true;
			_Cursor.SetPos(Cursor.GetPos());
			return Fail();
		}
		else
		{
			const auto* const pFirst = _Cursor.GetPos();
			const char First = _Cursor.Char();
			if (StartOf(First) != Start_Word || IsKeywordStart(First))
			{
				ElementType = (First == ')') ? EType::Invalid : PeekType();
				return true;
			}

			// The scan stops at a comment and at a hexadecimal number, and continues from the number after it
			const char* pStop;
			while ((ElementType = Numbers::ClassifyVector(_Cursor.GetBegin() + _Cursor.GetOffset(), _Cursor.GetBegin(), _Cursor.GetEnd(), pStop)) == EType::Invalid)
			{
				const auto StopOffset = static_cast<size_t>(pStop - _Cursor.GetBegin());
				do _Cursor.SkipWord(','); while (StartOf(_Cursor.Char()) == Start_Word && _Cursor.GetOffset() < StopOffset);
				if (StartOf(_Cursor.Char()) != Start_Word)
				{
					ElementType = EType::Integer;
					break;
				}
			}
			_Cursor.SetPos(pFirst);
			return true;
		}
	}

	// The root object doesn't need BeginObject. Returns false when the object ends.
	// Inlined to keep keys in registers
	DEM_FORCE_INLINE bool NextKey(std::string_view& Key)
	{
		if (!IsValid()) return false;
		const char c = _Cursor.Char();
		if (ClassOf(c) & Char_Word) [[likely]]
		{
			const auto Word = _Cursor.PeekWord();
			_Cursor.SkipWord('=');
			Key = Word;
			return true;
		}
		if (!(ClassOf(c) & Char_Quote)) return EndObject();
		if (_Cursor.IsStringEscaped()) Key = ReadEscapedKey();
		else
		{
			const auto String = _Cursor.PeekPlainString();
			_Cursor.SkipString('=');
			Key = String;
		}
		return true;
	}

	// The same but checks the key instead of decoding it
	bool SkipKey()
	{
		if (!IsValid()) return false;
		const auto Class = ClassOf(_Cursor.Char());
		if (Class & Char_Word) _Cursor.SkipWord('=');
		else if (Class & Char_Quote)
		{
			if (!_Cursor.SkipCheckedString('=')) return Fail();
		}
		else return EndObject();
		return true;
	}

	bool NextElement() { return IsValid() && (_Cursor.Char() != ']' || Close()); }
	bool NextVectorElement() { return IsValid() && (_Cursor.Char() != ')' || Close()); }

	bool ReadNull() { return ReadWordAs(&ParseNull); }

	bool Read(bool& Out)
	{
		return ReadWordAs([&Out](std::string_view Word) { return ParseBool(Word, Out); });
	}

	// Floating point types accept both Integer and Real, integer types only Integer. Fails if the value doesn't fit.
	template<typename T> requires (std::floating_point<T> || std::integral<T>)
	bool Read(T& Out)
	{
		return ReadWordAs([this, &Out](std::string_view Word)
		{
			return Numbers::Parse<Trusted>(Word.data(), Word.data() + Word.size(), _Cursor.GetBegin(), Out);
		});
	}

	// Integer or Real, whichever the text is
	bool Read(CNumber& Out)
	{
		return ReadWordAs([this, &Out](std::string_view Word)
		{
			return Numbers::Parse<Trusted>(Word.data(), Word.data() + Word.size(), _Cursor.GetBegin(), Out);
		});
	}

	bool Read(std::string_view& Out)
	{
		if (!IsValid() || !(ClassOf(_Cursor.Char()) & Char_Quote)) return false;
		_Cursor.ReadString(Out, ',');
		return true;
	}

	// Reads a vector of exactly this size straight to the caller's memory. Otherwise returns false and stays before it.
	template<typename T>
	bool ReadVector(std::span<T> Out)
	{
		const auto* const pSaved = _Cursor.GetPos();
		if (!Open('(')) return false;
		for (T& Element : Out)
		{
			if (!Read(Element))
			{
				_Cursor.SetPos(pSaved);
				--_Depth;
				return false;
			}
		}
		if (_Cursor.Char() == ')')
		{
			Close();
			return true;
		}
		_Cursor.SetPos(pSaved);
		--_Depth;
		return false;
	}

	// Reads a simple value or tells the type of a composite one without entering it.
	// Inlined, because the call is a noticeable part of the time of a short value.
	DEM_FORCE_INLINE EType ReadAny(CScalar& Out)
	{
		Out.Type = EType::Invalid;
		if (!IsValid()) return EType::Invalid;
		const char c = _Cursor.Char();
		switch (StartOf(c))
		{
			case Start_Word:
			{
				const auto Word = _Cursor.PeekWord();
				const bool IsKeyword = IsKeywordStart(Word[0]);
				if (IsKeyword && ParseBool(Word, Out.Bool)) Out.Type = EType::Bool;
				else if (IsKeyword && ParseNull(Word)) Out.Type = EType::Null;
				else if (Numbers::Parse<Trusted>(Word.data(), Word.data() + Word.size(), _Cursor.GetBegin(), Out.Number)) Out.Type = Out.Number.Type;
				else
				{
					Fail();
					return EType::Invalid;
				}
				_Cursor.SkipWord(',');
				return Out.Type;
			}
			case Start_String:
			{
				Out.Type = (c == '\'') ? EType::SingleQuotedString : EType::String;
				// The string is in a union, its lifetime starts here
				_Cursor.ReadString(*new (&Out.String) std::string_view, ',');
				return Out.Type;
			}
			case Start_Object: return Out.Type = EType::Object;
			case Start_Array:  return Out.Type = EType::Array;
			case Start_Vector: return Out.Type = EType::Vector;
			default:           Fail(); return EType::Invalid;
		}
	}

protected:

	// Skips a value of any type and checks its syntax, whatever DEM_HRD_CHECK_SKIPPED is
	bool SkipAndCheck()
	{
		if (!IsValid()) return false;

		switch (StartOf(_Cursor.Char()))
		{
			case Start_Word:
			{
				if (ClassifyWord(_Cursor.PeekWord(), _Cursor.GetBegin()) == EType::Invalid) return Fail();
				_Cursor.SkipWord(',');
				return true;
			}
			case Start_String: return _Cursor.SkipCheckedString(',') || Fail();
			default:           return SkipNested();
		}
	}

	friend bool Check(CReader<false> Reader); // Calls SkipAndCheck()

public:

	// Skips a value of any type. An error inside it is found only if the reader is not trusted and DEM_HRD_CHECK_SKIPPED is set.
	bool Skip()
	{
		if constexpr (Trusted || !DEM_HRD_CHECK_SKIPPED)
		{
			if (!IsValid()) return false;

			switch (StartOf(_Cursor.Char()))
			{
				case Start_None:   return Fail();
				case Start_Word:   _Cursor.SkipWord(','); break;
				case Start_String: _Cursor.SkipString(','); break;
				default:           _Cursor.SkipBrackets(','); break;
			}
			return true;
		}
		else return SkipAndCheck();
	}
};
//---------------------------------------------------------------------

#if DEM_CPU_64
static_assert(sizeof(CReader<>) == 2 * ReaderAlignment, "Fields must stay packed, see ReaderAlignment");
#endif

// Checks the syntax from the current position of the reader, which must be in the root, to the end of the text
[[nodiscard]] bool Check(CReader<> Reader);

}
