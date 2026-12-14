#pragma once
#include <IO/Stream.h>
#include <Data/Params.h>
#include <Data/Flags.h>
#include <Resources/ResourceFwd.h>
#include <map>

// Binary data serializer

namespace Data
{
	class CBufferMalloc;
	typedef Ptr<class CDataArray> PDataArray;
	typedef Ptr<class CDataScheme> PDataScheme;
}

namespace IO
{

class CBinaryWriter final
{
protected:

	IStream& Stream;

	bool WriteParamsByScheme(const Data::CParams& Value, const Data::CDataScheme& Scheme, const std::map<CStrID, Data::PDataScheme>& Schemes, UPTR& Written);
	bool WriteDataAsOfType(const Data::CData& Value, const DEM::Meta::CTypeInfo* pType, Data::CFlags Flags);

public:

	CBinaryWriter(IStream& DestStream): Stream(DestStream) { }

	bool				WriteString(const char* Value);
	bool				WriteString(const std::string& Value);
	bool				WriteParams(const Data::CParams& Value);
	bool				WriteParams(const Data::CParams& Value, const Data::CDataScheme& Scheme, const std::map<CStrID, Data::PDataScheme>& Schemes) { UPTR Dummy; return WriteParamsByScheme(Value, Scheme, Schemes, Dummy); }
	bool				WriteParam(const Data::CParam& Value) { return Write(Value.GetName()) && Write(Value.GetRawValue()); }
	bool				WriteData(const Data::CData& Value);
	bool				WriteVoidData() { return Write<U8>(Data::VoidValueCode); }

	template<class T>
	bool				Write(const T& Value) { return Stream.Write(&Value, sizeof(T)) == sizeof(T); }
	template<> bool		Write<char*>(char* const& Value) { return WriteString(Value); }
	template<> bool		Write<const char*>(const char* const& Value) { return WriteString(Value); }
	template<> bool		Write<std::string>(const std::string& Value) { return WriteString(Value); }
	template<> bool		Write<CStrID>(const CStrID& Value) { return WriteString(Value.CStr()); }
	template<> bool		Write<Data::CParams>(const Data::CParams& Value) { return WriteParams(Value); }
	template<> bool		Write<Data::PParams>(const Data::PParams& Value) { return !Value || WriteParams(*Value); }
	template<> bool		Write<Data::CParam>(const Data::CParam& Value) { return WriteParam(Value); }
	template<> bool		Write<Data::CData>(const Data::CData& Value) { return WriteData(Value); }
	template<> bool		Write<Data::CDataArray>(const Data::CDataArray& Value);
	template<> bool		Write<Data::PDataArray>(const Data::PDataArray& Value) { return !Value || Write<Data::CDataArray>(*Value); }
	template<> bool		Write<Data::CBufferMalloc>(const Data::CBufferMalloc& Value);
	template<typename T>
	bool				Write(const Resources::CResourceRef<T>& Value)
	{
		// Params of an inline asset follow an empty UID
		const CStrID UID = Value.GetUID();
		if (!Write(UID)) FAIL;
		if (UID) OK;
		const auto* pInline = Value.GetInlineCreator();
		return WriteParams(pInline ? *pInline->GetParams() : Data::CParams{});
	}

	// Must list each specialization above that writes a value dependent size
	template<typename T>
	static constexpr bool HasVariableWriteSize = std::is_same_v<T, char*> || std::is_same_v<T, const char*> || std::is_same_v<T, std::string> ||
		std::is_same_v<T, CStrID> || std::is_same_v<T, Data::CParams> || std::is_same_v<T, Data::PParams> || std::is_same_v<T, Data::CParam> ||
		std::is_same_v<T, Data::CData> || std::is_same_v<T, Data::CDataArray> || std::is_same_v<T, Data::PDataArray> || std::is_same_v<T, Data::CBufferMalloc> ||
		Resources::IsResourceRef<T>;

	/*
	template<typename U>
	bool                Write<std::optional<U>>(const std::optional<U>& Value)
	{
		if (!Write(Value.has_value())) return false;
		return !Value || Write(Value.value());
	}
	*/

	template<class T>
	CBinaryWriter& operator <<(const T& Value) { Write(Value); return *this; }

	IStream& GetStream() const { return Stream; }
};

inline bool CBinaryWriter::WriteString(const char* Value)
{
	short Len = Value ? (short)strlen(Value) : 0;
	return Write(Len) && (!Len || Stream.Write(Value, Len) == Len);
}
//---------------------------------------------------------------------

inline bool CBinaryWriter::WriteString(const std::string& Value)
{
	return Write<U16>((U16)Value.size()) &&
		(!Value.size() || Stream.Write(Value.c_str(), Value.size()) == Value.size());
}
//---------------------------------------------------------------------

inline bool CBinaryWriter::WriteParams(const Data::CParams& Value)
{
	if (!Write<U16>(static_cast<U16>(Value.GetCount()))) FAIL;
	for (UPTR i = 0; i < Value.GetCount(); ++i)
		if (!WriteParam(Value.Get(i))) FAIL;
	OK;
}
//---------------------------------------------------------------------

}
