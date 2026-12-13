#include "BinaryReader.h"

#include <Data/DataVisit.h>
#include <Resources/Resource.h>

namespace IO
{

bool CBinaryReader::ReadString(char* OutValue, UPTR MaxLen)
{
	U16 Len;
	if (!Read(Len)) FAIL;
	I64 SeekOfs = (I64)Len - (I64)MaxLen + 1;
	if (SeekOfs > 0) Len = (U16)MaxLen - 1;
	if (Stream.Read(OutValue, Len) != Len) FAIL;
	OutValue[Len] = 0;
	if (SeekOfs > 0) Stream.Seek(SeekOfs, IO::Seek_Current);
	OK;
}
//---------------------------------------------------------------------

bool CBinaryReader::ReadString(char*& OutValue)
{
	U16 Len;
	if (!Read(Len)) FAIL;
	OutValue = n_new_array(char, Len + 1);
	if (Stream.Read(OutValue, Len) != Len)
	{
		n_delete_array(OutValue);
		FAIL;
	}
	OutValue[Len] = 0;
	OK;
}
//---------------------------------------------------------------------

bool CBinaryReader::ReadString(std::string& OutValue)
{
	U16 Len;
	if (!Read(Len)) FAIL;

	if (Len)
	{
		OutValue.resize(Len);
		if (Stream.Read(OutValue.data(), Len) != Len)
		{
			OutValue.clear();
			FAIL;
		}
	}
	else OutValue.clear();

	OK;
}
//---------------------------------------------------------------------

bool CBinaryReader::ReadParams(Data::CParams& OutValue)
{
	n_assert_dbg(!OutValue.GetCount());
	short Count;
	if (!Read(Count)) FAIL;
	//!!!OutValue.BeginAdd(Count)!
	for (int i = 0; i < Count; ++i)
	{
		Data::CParam Param;
		if (!ReadParam(Param)) FAIL;
		OutValue.Set(Param);
	}
	OK;
}
//---------------------------------------------------------------------

bool CBinaryReader::ReadParam(Data::CParam& OutValue)
{
	char Name[256];
	if (!ReadString(Name, sizeof(Name))) FAIL;
	OutValue.SetName(CStrID(Name));
	if (!ReadData(OutValue.GetRawValue())) FAIL;
	OK;
}
//---------------------------------------------------------------------

bool CBinaryReader::ReadData(Data::CData& OutValue)
{
	U8 Code;
	if (!Read(Code)) FAIL;

	if (Code == Data::VoidValueCode)
	{
		OutValue.Clear();
		OK;
	}

	return Data::VisitTypeByCode(Code, [this, &OutValue](auto Type)
	{
		using T = typename decltype(Type)::type;
		if constexpr (std::is_same_v<T, Data::CVoid>) return false;
		else if constexpr (std::is_same_v<T, Data::PParams>)
		{
			Data::PParams P = n_new(Data::CParams);
			if (!ReadParams(*P)) FAIL;
			OutValue = std::move(P);
			OK;
		}
		else if constexpr (std::is_same_v<T, Data::PDataArray>)
		{
			Data::PDataArray A = n_new(Data::CDataArray);

			short Count;
			if (!Read(Count)) FAIL;
			if (Count > 0)
			{
				A->resize(Count);
				for (int i = 0; i < Count; ++i)
					if (!ReadData(A->at(i))) FAIL;
			}

			OutValue = std::move(A);
			OK;
		}
		else if constexpr (std::is_same_v<T, Data::CBufferMalloc>)
		{
			const auto Size = Read<int>();
			Data::CBufferMalloc Buffer(Size);
			Stream.Read(Buffer.GetPtr(), Size);
			OutValue = std::move(Buffer);
			OK;
		}
		else
		{
			OutValue = Read<T>();
			OK;
		}
	});
}
//---------------------------------------------------------------------

bool CBinaryReader::ReadDataArray(Data::CDataArray& OutValue)
{
	U16 Count;
	if (!Read<U16>(Count)) FAIL;
	OutValue.resize(Count);
	for (UPTR i = 0; i < Count; ++i)
		if (!ReadData(OutValue[i])) FAIL;
	OK;
}
//---------------------------------------------------------------------

template<> bool CBinaryReader::Read<Resources::PResource>(Resources::PResource& OutValue)
{
	CStrID UID;
	if (!Read(UID)) FAIL;
	OutValue = UID ? n_new(Resources::CResource(UID)) : nullptr;
	OK;
}
//---------------------------------------------------------------------

}
