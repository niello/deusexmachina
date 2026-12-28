#include "HRDErrors.h"
#include <Data/HRD/HRDFirstPass.h>
#include <Data/HRD/HRDNumbers.h>
#include <fmt/format.h>
#include <algorithm>

namespace DEM::HRD
{

struct CLocation
{
	size_t Line = 1;
	size_t Column = 1; // In characters, a tab is one
	size_t LineStart = 0;
};

static bool IsUTF8Tail(char c) { return (static_cast<uint8_t>(c) & 0xC0) == 0x80; }
//---------------------------------------------------------------------

static CLocation GetLocation(std::string_view Text, size_t Offset)
{
	CLocation Result;
	if (Text.starts_with("\xEF\xBB\xBF")) Result.LineStart = 3;
	for (size_t i = 0; i < Offset; ++i)
	{
		if (Text[i] != '\n' && (Text[i] != '\r' || (i + 1 < Text.size() && Text[i + 1] == '\n'))) continue;
		++Result.Line;
		Result.LineStart = i + 1;
	}
	for (size_t i = Result.LineStart; i < Offset; ++i) Result.Column += !IsUTF8Tail(Text[i]);
	return Result;
}
//---------------------------------------------------------------------

std::string FormatError(std::string_view FileName, std::string_view Text, size_t Offset, std::string_view Message)
{
	constexpr size_t MaxBefore = 60;
	constexpr size_t MaxAfter = 40;

	const auto Location = GetLocation(Text, Offset);
	const auto Line = Text.substr(Location.LineStart, Text.find_first_of("\r\n", Location.LineStart) - Location.LineStart);
	const size_t Mark = std::min(Offset - Location.LineStart, Line.size());
	size_t Begin = Mark - std::min(Mark, MaxBefore);
	size_t End = std::min(Line.size(), Mark + MaxAfter);
	while (Begin < Line.size() && IsUTF8Tail(Line[Begin])) ++Begin;
	while (End < Line.size() && IsUTF8Tail(Line[End])) ++End;

	std::string Shown, Indent;
	for (size_t i = Begin; i < End; ++i)
	{
		const char c = Line[i];
		Shown += (static_cast<uint8_t>(c) < ' ' && c != '\t') ? '?' : c;
		if (i < Mark && !IsUTF8Tail(c)) Indent += (c == '\t') ? '\t' : ' ';
	}
	return fmt::format("{}({},{}): error: {}\n\t{}\n\t{}^", FileName, Location.Line, Location.Column, Message, Shown, Indent);
}
//---------------------------------------------------------------------

class CErrorFinder
{
protected:

	static constexpr size_t NoPos = std::string_view::npos;

	std::string_view _Text;
	size_t           _Pos = 0;
	int              _Depth = 0;

	// Where the mistake can be if the error is only its consequence
	size_t           _SuspectString = NoPos; // The first of the last strings that all contain line breaks. If a quote is lost, everything after it is read inside out.
	size_t           _SuspectBracket = NoPos;

	std::string      _Message;
	size_t           _ErrorPos = 0;

	bool Fail(size_t Pos, std::string Message)
	{
		_Message = std::move(Message);
		_ErrorPos = Pos;
		const bool IsString = (_SuspectString != NoPos);
		const size_t Suspect = IsString ? _SuspectString : _SuspectBracket;
		if (Suspect != NoPos && Suspect != Pos)
			_Message += fmt::format(". Check the {} that opens at {}", IsString ? "string" : "bracket", DescribePlace(Suspect));
		return false;
	}

	std::string DescribePlace(size_t Pos) const
	{
		const auto Location = GetLocation(_Text, Pos);
		return fmt::format("line {}, column {}", Location.Line, Location.Column);
	}

	std::string DescribeChar(size_t Pos) const
	{
		if (Pos >= _Text.size()) return "the end of the text";
		const char c = _Text[Pos];
		return (c > ' ' && c < 0x7F) ? fmt::format("'{}'", c) : fmt::format("character 0x{:02X}", static_cast<uint8_t>(c));
	}

	static std::string DescribeInvalidWord(std::string_view Word)
	{
		constexpr size_t MaxShown = 40;
		std::string Shown(Word);
		if (Word.size() > MaxShown)
		{
			size_t End = MaxShown;
			while (IsUTF8Tail(Word[End])) --End;
			Shown = std::string(Word.substr(0, End)) + "...";
		}

		const bool HasSign = (Word[0] == '+' || Word[0] == '-');
		const auto Digits = Word.substr(HasSign);
		const bool IsHex = (Digits.size() > 2 && Digits.starts_with("0x"));
		if (IsHex ? (Digits.find_first_not_of("0123456789abcdefABCDEF", 2) == NoPos) : (!Digits.empty() && Digits[0] != '0' && Digits.find_first_not_of("0123456789") == NoPos))
			return fmt::format("Integer '{}' is out of range", Shown);

		const size_t First = Word.find_first_not_of("+-.");
		const bool IsLikeNumber = (First == NoPos) || IsDigit(Word[First]);
		return fmt::format("'{}' {}", Shown, IsLikeNumber ? "is not a valid number" : "is not a value, strings need quotes");
	}

	static bool IsDigit(char c) { return c >= '0' && c <= '9'; }
	static bool IsClosing(char c) { return c == '}' || c == ']' || c == ')'; }

	char At(size_t Pos) const { return Pos < _Text.size() ? _Text[Pos] : '\0'; }
	bool Is(char c) const { return _Pos < _Text.size() && _Text[_Pos] == c; }
	bool StartsWith(std::string_view What) const { return _Text.substr(_Pos, What.size()) == What; }
	bool IsStringStart() const { return Is('"') || Is('\'') || StartsWith("<<"); }

	// Returns false if there is something else before the position in its line
	bool GetIndent(size_t Pos, std::string_view& Out) const
	{
		const size_t LineStart = _Text.find_last_of("\r\n", Pos) + 1;
		size_t End = LineStart;
		while (_Text[End] == ' ' || _Text[End] == '\t') ++End;
		Out = _Text.substr(LineStart, End - LineStart);
		return End == Pos;
	}

	// If a bracket is lost or extra, the first pair affected by it has wrong indentation, and the error is found only much later
	void CheckIndent(size_t Open, size_t Close)
	{
		const size_t LineBreak = _Text.find_last_of("\r\n", Close);
		if (_SuspectBracket != NoPos || LineBreak == NoPos || LineBreak <= Open) return;
		std::string_view OpenIndent, CloseIndent;
		GetIndent(Open, OpenIndent);
		if (!GetIndent(Close, CloseIndent) || OpenIndent != CloseIndent) _SuspectBracket = Open;
	}

	bool CheckUTF8()
	{
		constexpr uint32_t MinCode[] = { 0, 0, 0x80, 0x800, 0x10000 };
		for (size_t i = 0; i < _Text.size();)
		{
			const auto c = static_cast<uint8_t>(_Text[i]);
			const int Size = (c < 0x80) ? 1 : (c >> 5 == 6) ? 2 : (c >> 4 == 14) ? 3 : (c >> 3 == 30) ? 4 : 0;
			bool IsValid = (Size && i + Size <= _Text.size());
			uint32_t Code = (Size == 1) ? c : (c & (0x7F >> Size));
			for (int k = 1; IsValid && k < Size; ++k)
			{
				IsValid = IsUTF8Tail(_Text[i + k]);
				Code = (Code << 6) | (static_cast<uint8_t>(_Text[i + k]) & 0x3F);
			}
			if (!IsValid || Code < MinCode[Size] || Code > 0x10FFFF || (Code >= 0xD800 && Code <= 0xDFFF))
				return Fail(i, "Invalid UTF-8, the file may be saved in another encoding");
			i += Size;
		}
		return true;
	}

	bool SkipSpace()
	{
		while (_Pos < _Text.size())
		{
			if (ClassOf(_Text[_Pos]) & Char_Space) ++_Pos;
			else if (StartsWith("//")) _Pos = std::min(_Text.find_first_of("\r\n", _Pos), _Text.size());
			else if (StartsWith("/*"))
			{
				const size_t Start = _Pos;
				int Level = 0;
				do
				{
					if (_Pos >= _Text.size()) return Fail(Start, "Unclosed comment");
					if (StartsWith("/*") && (DEM_HRD_NESTED_COMMENTS || !Level))
					{
						++Level;
						_Pos += 2;
					}
					else if (StartsWith("*/"))
					{
						--Level;
						_Pos += 2;
					}
					else ++_Pos;
				}
				while (Level);
			}
			else break;
		}
		return true;
	}

	std::string_view ReadWord()
	{
		const size_t Start = _Pos;
		while (_Pos < _Text.size() && (ClassOf(_Text[_Pos]) & Char_Word) && !StartsWith("//") && !StartsWith("/*")) ++_Pos;
		return _Text.substr(Start, _Pos - Start);
	}

	bool ParseString()
	{
		const size_t Start = _Pos;
		if (StartsWith("<<"))
		{
			_Pos = _Text.find(">>", _Pos + 2);
			if (_Pos == NoPos) return Fail(Start, "Unclosed raw string, '>>' is missing");
			_Pos += 2;
			while (Is('>')) ++_Pos;
			return true;
		}

		const char Quote = _Text[_Pos++];
		bool HasBreaks = false;
		while (true)
		{
			if (_Pos >= _Text.size()) return Fail(Start, fmt::format("Unclosed string, {} is missing", Quote));
			const char c = _Text[_Pos++];
			if (c == Quote) break;
			HasBreaks |= (c == '\n' || c == '\r');
			if (c != '\\') continue;
			if (_Pos >= _Text.size() || std::string_view("ntr\\\"'\r\n").find(_Text[_Pos]) == NoPos)
				return Fail(_Pos - 1, fmt::format("Unknown escape sequence, '\\' is followed by {}. A backslash itself is '\\\\'", DescribeChar(_Pos)));
			_Pos += (_Text[_Pos] == '\r' && At(_Pos + 1) == '\n') ? 2 : 1;
		}

		if (!HasBreaks) _SuspectString = NoPos;
		else if (_SuspectString == NoPos) _SuspectString = Start;
		return true;
	}

	bool ParsePair()
	{
		if (IsStringStart())
		{
			if (!ParseString()) return false;
		}
		else if (ReadWord().empty()) return Fail(_Pos, "Key expected, found " + DescribeChar(_Pos));

		if (!SkipSpace()) return false;
		if (Is('=')) ++_Pos;
		EType Type;
		return SkipSpace() && ParseValue(Type);
	}

	bool ParseVectorElement(EType& VectorType)
	{
		const size_t Start = _Pos;
		EType Type = EType::Null;
		if (!Is('{') && !Is('[') && !Is('(') && !ParseValue(Type)) return false;
		if (Type == EType::Null) return Fail(Start, "Vector can contain only booleans, numbers or strings");

		const bool AreNumbers = (Type == EType::Integer || Type == EType::Real) && (VectorType == EType::Integer || VectorType == EType::Real);
		if (VectorType != EType::Invalid && VectorType != Type && !AreNumbers) return Fail(Start, "All elements of a vector must have the same type");
		VectorType = Type;
		return true;
	}

	// The current character is the opening bracket
	bool ParseList(char Close, EType Type)
	{
		const size_t Start = _Pos++;
		if (++_Depth > MaxDepth) return Fail(Start, fmt::format("Nesting is deeper than {}", MaxDepth));
		EType ElementType = EType::Invalid;
		while (true)
		{
			if (!SkipSpace()) return false;
			if (_Pos >= _Text.size()) return Fail(Start, fmt::format("Unclosed '{}'", _Text[Start]));
			if (Is(Close)) break;
			if (IsClosing(_Text[_Pos])) return Fail(_Pos, fmt::format("'{}' doesn't close '{}' from {}", _Text[_Pos], _Text[Start], DescribePlace(Start)));
			const bool Parsed = (Type == EType::Object) ? ParsePair() : (Type == EType::Array) ? ParseValue(ElementType) : ParseVectorElement(ElementType);
			if (!Parsed || !SkipSpace()) return false;
			if (Is(',')) ++_Pos;
		}
		CheckIndent(Start, _Pos);
		++_Pos;
		--_Depth;
		return true;
	}

	bool ParseValue(EType& Type)
	{
		const size_t Start = _Pos;
		if (Is('{')) return ParseList('}', Type = EType::Object);
		if (Is('[')) return ParseList(']', Type = EType::Array);
		if (Is('(')) return ParseList(')', Type = EType::Vector);
		if (IsStringStart())
		{
			Type = Is('\'') ? EType::SingleQuotedString : EType::String;
			return ParseString();
		}

		const auto Word = ReadWord();
		if (Word.empty()) return Fail(Start, "Value expected, found " + DescribeChar(Start));
		if (Word == "null") Type = EType::Null;
		else if (Word == "true" || Word == "false") Type = EType::Bool;
		else
		{
			Numbers::CDecimal Decimal;
			Type = Numbers::Scan(Word.data(), Word.data() + Word.size(), Decimal);
			if (Type == EType::Invalid) return Fail(Start, DescribeInvalidWord(Word));
		}
		return true;
	}

	bool ParseFile()
	{
		if (!CheckUTF8()) return false;
		if (_Text.starts_with("\xEF\xBB\xBF")) _Pos = 3;
		while (true)
		{
			if (!SkipSpace()) return false;
			if (_Pos >= _Text.size()) return true;
			if (IsClosing(_Text[_Pos])) return Fail(_Pos, fmt::format("'{}' has no opening bracket", _Text[_Pos]));
			if (!ParsePair() || !SkipSpace()) return false;
			if (Is(',')) ++_Pos;
		}
	}

public:

	explicit CErrorFinder(std::string_view Text) : _Text(Text) {}

	std::string Find(std::string_view FileName) { return ParseFile() ? std::string{} : FormatError(FileName, _Text, _ErrorPos, _Message); }
};

std::string DescribeError(std::string_view FileName, std::string_view Text)
{
	return CErrorFinder(Text).Find(FileName);
}
//---------------------------------------------------------------------

}
