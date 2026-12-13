#include "HRDWriter.h"

#include <Data/DataVisit.h>
#include <Data/StringUtils.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <span>

#define WRITE_STATIC_STRING(s) { if (Stream.Write(s, sizeof(s) - 1) != (sizeof(s) - 1)) FAIL; }
#define WRITE_NSTRING(s) { const auto& __Tmp = s; if (Stream.Write(__Tmp.c_str(), __Tmp.size()) != __Tmp.size()) FAIL; }

namespace IO
{

// The shortest text that reads back exactly. No exponent, which HRD lacks, and always a dot, so it isn't read as int.
static bool WriteFloat(IStream& Stream, float Value)
{
	char Buffer[64];
	char* pEnd = std::to_chars(std::begin(Buffer), std::end(Buffer) - 2, Value, std::chars_format::fixed).ptr;
	if (std::isfinite(Value) && std::find(Buffer, pEnd, '.') == pEnd)
	{
		*pEnd++ = '.';
		*pEnd++ = '0';
	}
	const auto Size = static_cast<UPTR>(pEnd - Buffer);
	return Stream.Write(Buffer, Size) == Size;
}
//---------------------------------------------------------------------

static bool WriteFloats(IStream& Stream, std::span<const float> Values)
{
	for (size_t i = 0; i < Values.size(); ++i)
	{
		if (i) WRITE_STATIC_STRING(", ")
		if (!WriteFloat(Stream, Values[i])) FAIL;
	}
	OK;
}
//---------------------------------------------------------------------

static bool WriteFloatTuple(IStream& Stream, std::span<const float> Values)
{
	WRITE_STATIC_STRING("(")
	if (!WriteFloats(Stream, Values)) FAIL;
	WRITE_STATIC_STRING(")")
	OK;
}
//---------------------------------------------------------------------

bool CHRDWriter::WriteParams(const Data::CParams& Value)
{
	CurrTabLevel = 0;
	for (UPTR i = 0; i < Value.GetCount(); ++i)
	{
		const Data::CParam& Prm = Value.Get(i);
		if (!WriteParam(Prm)) FAIL;
		if (Prm.IsA<Data::PParams>()) WRITE_STATIC_STRING("\n")
	}
	OK;
}
//---------------------------------------------------------------------

bool CHRDWriter::WriteParam(const Data::CParam& Value)
{
	if (!WriteCharString(Value.GetName().CStr())) FAIL;
	if (Value.IsA<Data::PParams>() || Value.IsA<Data::PDataArray>()) WRITE_STATIC_STRING("\n")
	else WRITE_STATIC_STRING(" = ")
	if (!WriteData(Value.GetRawValue())) FAIL;
	WRITE_STATIC_STRING("\n")
	OK;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const Data::CVoid&)
{
	WRITE_STATIC_STRING("null")
	OK;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const bool& Value)
{
	if (Value) WRITE_STATIC_STRING("true")
	else WRITE_STATIC_STRING("false")
	OK;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const int& Value)
{
	WRITE_NSTRING(StringUtils::ToString(Value))
	OK;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const float& Value)
{
	return WriteFloat(Stream, Value);
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const std::string& Value)
{
	//!!!correctly serialize \n, \t etc!
	WRITE_STATIC_STRING("\"")
	WRITE_NSTRING(Value)
	WRITE_STATIC_STRING("\"")
	OK;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const CStrID& Value)
{
	//!!!correctly serialize \n, \t etc!
	WRITE_STATIC_STRING("'")
	if (!WriteCharString(Value.CStr())) FAIL;
	WRITE_STATIC_STRING("'")
	OK;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const vector3& Value)
{
	return WriteFloatTuple(Stream, Value.v);
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const vector4& Value)
{
	return WriteFloatTuple(Stream, Value.v);
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const matrix44& Value)
{
	WRITE_STATIC_STRING("(")
	for (size_t Row = 0; Row < 4; ++Row)
	{
		if (Row)
		{
			WRITE_STATIC_STRING(", \n\t")
			if (!WriteIndent()) FAIL;
		}
		if (!WriteFloats(Stream, Value.m[Row])) FAIL;
	}
	WRITE_STATIC_STRING(")")
	OK;
}
//---------------------------------------------------------------------

// HRD has no form for binary data
template<> bool CHRDWriter::WriteValue(const Data::CBufferMalloc&)
{
	FAIL;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const Data::PDataArray& Value)
{
	if (!WriteIndent()) FAIL;
	WRITE_STATIC_STRING("[\n")
	++CurrTabLevel;
	const Data::CDataArray& A = *Value;
	for (UPTR i = 0; i < A.size(); ++i)
	{
		const Data::CData& Elm = A[i];
		if (!Elm.IsA<Data::PParams>() && !Elm.IsA<Data::PDataArray>())
			if (!WriteIndent()) FAIL;
		if (!WriteData(Elm)) FAIL;
		if (i < A.size() - 1) WRITE_STATIC_STRING(",\n")
		else WRITE_STATIC_STRING("\n")
	}
	--CurrTabLevel;
	if (!WriteIndent()) FAIL;
	WRITE_STATIC_STRING("]")
	OK;
}
//---------------------------------------------------------------------

template<> bool CHRDWriter::WriteValue(const Data::PParams& Value)
{
	if (!WriteIndent()) FAIL;
	WRITE_STATIC_STRING("{\n")
	++CurrTabLevel;
	for (UPTR i = 0; i < Value->GetCount(); ++i)
	{
		if (!WriteIndent()) FAIL;
		if (!WriteParam(Value->Get(i))) FAIL;
	}
	--CurrTabLevel;
	if (!WriteIndent()) FAIL;
	WRITE_STATIC_STRING("}")
	OK;
}
//---------------------------------------------------------------------

bool CHRDWriter::WriteData(const Data::CData& Value)
{
	return Data::Visit(Value, [this](const auto& TypedValue) { return WriteValue(TypedValue); });
}
//---------------------------------------------------------------------

bool CHRDWriter::WriteIndent()
{
	for (int i = 0; i < CurrTabLevel; ++i)
		WRITE_STATIC_STRING("\t") //!!!or any other custom indentation sequence!
	OK;
}
//---------------------------------------------------------------------

} //namespace IO
