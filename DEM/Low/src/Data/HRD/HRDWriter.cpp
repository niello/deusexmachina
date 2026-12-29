#include "HRDWriter.h"
#include <Data/HRD/HRDTypes.h>
#include <charconv>

namespace DEM::HRD
{

static constexpr auto Escapes = []
{
	std::array<char, 256> Table{};
	Table['\n'] = 'n';
	Table['\t'] = 't';
	Table['\r'] = 'r';
	Table['\\'] = '\\';
	return Table;
}();

static bool IsWord(std::string_view Text)
{
	char Prev = 0;
	for (const char c : Text)
	{
		if (!(ClassOf(c) & Char_Word) || (c == '/' && Prev == '/')) return false; // Two slashes start a comment
		Prev = c;
	}
	return !Text.empty();
}
//---------------------------------------------------------------------

void CWriter::NewLine()
{
	_Text += '\n';
	_Text.append(_ClosingBrackets.size(), '\t');
}
//---------------------------------------------------------------------

void CWriter::BeginValue(bool Composite)
{
	if (_HasKey)
	{
		if (Composite) NewLine();
		else _Text += " = ";
		_HasKey = false;
		return;
	}

	n_assert_dbg(!_ClosingBrackets.empty() && _ClosingBrackets.back() != '}');
	if (_ClosingBrackets.back() == ']')
	{
		if (_Text.back() != '[') _Text += ',';
		NewLine();
	}
	else if (_VectorSize++)
	{
		// Matrices are written in rows
		_Text += ',';
		if (_VectorSize % 4 == 1) NewLine();
		else _Text += ' ';
	}
}
//---------------------------------------------------------------------

void CWriter::Begin(char Open, char Close)
{
	n_assert_dbg(_ClosingBrackets.empty() || _ClosingBrackets.back() != ')');
	BeginValue(Open != '(');
	_Text += Open;
	_ClosingBrackets += Close;
	_VectorSize = 0;
}
//---------------------------------------------------------------------

void CWriter::End(char Close)
{
	n_assert_dbg(!_HasKey && !_ClosingBrackets.empty() && _ClosingBrackets.back() == Close);
	_ClosingBrackets.pop_back();
	if (Close != ')' && _Text.back() != '{' && _Text.back() != '[') NewLine();
	_Text += Close;
}
//---------------------------------------------------------------------

void CWriter::Key(std::string_view Name)
{
	n_assert_dbg(!_HasKey && (_ClosingBrackets.empty() || _ClosingBrackets.back() == '}'));

	if (_ClosingBrackets.empty() && _Text.ends_with('}')) _Text += '\n';
	if (!_Text.empty()) NewLine();

	if (IsWord(Name)) _Text += Name;
	else Quoted(Name, '"');
	_HasKey = true;
}
//---------------------------------------------------------------------

void CWriter::Null()
{
	BeginValue();
	_Text += "null";
}
//---------------------------------------------------------------------

void CWriter::Bool(bool Value)
{
	BeginValue();
	_Text += Value ? "true" : "false";
}
//---------------------------------------------------------------------

template<std::integral T>
void CWriter::Integer(T Value)
{
	BeginValue();
	char Buffer[24];
	_Text.append(Buffer, std::to_chars(std::begin(Buffer), std::end(Buffer), Value).ptr);
}
//---------------------------------------------------------------------

template void CWriter::Integer(int32_t);
template void CWriter::Integer(uint32_t);
template void CWriter::Integer(int64_t);
template void CWriter::Integer(uint64_t);

template<std::floating_point T>
void CWriter::Real(T Value)
{
	BeginValue();
	if (std::isnan(Value))
	{
		_Text += "nan";
		return;
	}

	const T Magnitude = std::abs(Value);
	const bool IsFixed = !Magnitude || (Magnitude >= T(1e-4) && Magnitude < T(1e7));
	char Buffer[32];
	const char* const pEnd = std::to_chars(std::begin(Buffer), std::end(Buffer), Value, IsFixed ? std::chars_format::fixed : std::chars_format::scientific).ptr;
	_Text.append(Buffer, pEnd - Buffer);
	if (IsFixed && std::find<const char*>(Buffer, pEnd, '.') == pEnd) _Text += ".0"; // Otherwise it would be read as an integer
}
//---------------------------------------------------------------------

template void CWriter::Real(float);
template void CWriter::Real(double);

void CWriter::Quoted(std::string_view Value, char Quote)
{
	_Text += Quote;

	const char* p = Value.data();
	const char* const pEnd = p + Value.size();
	const char* pWritten = p;
	while (p < pEnd)
	{
		if (pEnd - p >= 16)
		{
			const __m128i Chars = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
			const __m128i Control = _mm_cmpeq_epi8(_mm_min_epu8(Chars, _mm_set1_epi8(0x1F)), Chars);
			const __m128i Special = _mm_or_si128(_mm_cmpeq_epi8(Chars, _mm_set1_epi8('\\')), _mm_cmpeq_epi8(Chars, _mm_set1_epi8(Quote)));
			const auto Mask = static_cast<uint32_t>(_mm_movemask_epi8(_mm_or_si128(Control, Special)));
			if (!Mask)
			{
				p += 16;
				continue;
			}
			p += LowestBit(Mask);
		}

		if (const char Escape = (*p == Quote) ? Quote : Escapes[static_cast<uint8_t>(*p)])
		{
			_Text.append(pWritten, p);
			_Text += '\\';
			_Text += Escape;
			pWritten = p + 1;
		}
		++p;
	}
	_Text.append(pWritten, pEnd);

	_Text += Quote;
}
//---------------------------------------------------------------------

void CWriter::String(std::string_view Value)
{
	BeginValue();

	// Raw strings keep multiline text readable. The last two of several '>' close them, so the text can have '>>' only at its end.
	if (Value.find('\n') != std::string_view::npos && Value.find('\r') == std::string_view::npos &&
		Value.find_first_not_of('>', Value.find(">>")) == std::string_view::npos)
	{
		_Text += "<<";
		_Text += Value;
		_Text += ">>";
	}
	else Quoted(Value, '"');
}
//---------------------------------------------------------------------

void CWriter::SingleQuotedString(std::string_view Value)
{
	BeginValue();
	Quoted(Value, '\'');
}
//---------------------------------------------------------------------

std::string CWriter::Finish()
{
	n_assert_dbg(!_HasKey && _ClosingBrackets.empty());
	if (!_Text.empty()) _Text += '\n';
	return std::exchange(_Text, {});
}
//---------------------------------------------------------------------

}
