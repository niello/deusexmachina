#include "BinaryWriter.h"

#include <Data/DataVisit.h>
#include <Data/DataScheme.h>

namespace IO
{

bool CBinaryWriter::WriteData(const Data::CData& Value)
{
	return Data::Visit(Value, [this, &Value](const auto& TypedValue)
	{
		using T = std::remove_cvref_t<decltype(TypedValue)>;
		if constexpr (std::is_same_v<T, Data::CVoid>)
			return Value.IsVoid() && Write<U8>(Data::VoidValueCode);
		else
			return Write<U8>(Data::ValueTypeCode<T>) && Write<T>(TypedValue);
	});
}
//---------------------------------------------------------------------

template<> bool CBinaryWriter::Write<Data::CDataArray>(const Data::CDataArray& Value)
{
	if (!Write<U16>(static_cast<U16>(Value.size()))) FAIL;
	for (UPTR i = 0; i < Value.size(); ++i)
		if (!WriteData(Value[i])) FAIL;
	OK;
}
//---------------------------------------------------------------------

template<> bool CBinaryWriter::Write<Data::CBufferMalloc>(const Data::CBufferMalloc& Value)
{
	return Write<U32>(Value.GetSize()) && (!Value.GetSize() || Stream.Write(Value.GetConstPtr(), Value.GetSize()));
}
//---------------------------------------------------------------------

bool CBinaryWriter::WriteParamsByScheme(const Data::CParams& Value,
										const Data::CDataScheme& Scheme,
										const std::map<CStrID, Data::PDataScheme>& Schemes,
										UPTR& Written)
{
	Written = 0;

	for (UPTR i = 0; i < Scheme.Records.size(); ++i)
	{
		const Data::CDataScheme::CRecord& Rec = Scheme.Records[i];

		const Data::CData* PrmValue;
		if (!Value.TryGet(PrmValue, Rec.ID))
		{
			if (!Rec.Default.IsVoid()) PrmValue = &Rec.Default;
			else continue;
		}

		++Written;

		// Write Key or FourCC of current param
		if (Rec.FourCC.IsValid())
		{
			if (!Write<int>(Rec.FourCC.Code)) FAIL;
		}
		else if (Rec.Flags.Is(Data::CDataScheme::WRITE_KEY))
		{
			if (!Write(Rec.ID)) FAIL;
		}

		// Write data (self)
		if (!PrmValue->IsA<Data::PParams>() && !PrmValue->IsA<Data::PDataArray>())
		{
			// Data (self) is not {} or [], write as of type
			if (!WriteDataAsOfType(*PrmValue, Rec.pType, Rec.Flags)) FAIL;
		}
		else 
		{
			// Data (self) is {} or [], get subscheme if declared
			Data::PDataScheme SubScheme;
			if (Rec.SchemeID.IsValid())
			{
				auto It = Schemes.find(Rec.SchemeID);
				if (It == Schemes.cend() || !It->second) FAIL;

				SubScheme = It->second;
			}
			else SubScheme = Rec.Scheme;
			
			if (PrmValue->IsA<Data::PParams>())
			{
				// Data (self) is {}
				const Data::CParams& PrmParams = *PrmValue->GetValue<Data::PParams>();

				// Write element count of self
				U64 CountPos;
				short CountWritten;
				if (Rec.Flags.Is(Data::CDataScheme::WRITE_COUNT))
				{
					CountPos = Stream.Tell();
					CountWritten = PrmParams.GetCount();
					if (!Write<short>(CountWritten)) FAIL;
				}

				if (SubScheme.IsValidPtr() && Rec.Flags.Is(Data::CDataScheme::APPLY_SCHEME_TO_SELF))
				{
					// Apply scheme on self, then fix element count of self
					UPTR Count;
					if (!WriteParamsByScheme(PrmParams, *SubScheme, Schemes, Count)) FAIL;

					if (Rec.Flags.Is(Data::CDataScheme::WRITE_COUNT) && Count != CountWritten)
					{
						U64 CurrPos = Stream.Tell();
						Stream.Seek(CountPos, IO::Seek_Begin);
						if (!Write<short>((short)Count)) FAIL;
						Stream.Seek(CurrPos, IO::Seek_Begin);
					}
				}
				else for (UPTR j = 0; j < PrmParams.GetCount(); ++j)
				{
					// Apply scheme on children, iterate over them one by one
					const Data::CParam& SubPrm = PrmParams.Get(j);

					// Write key (ID) of current child
					if (Rec.Flags.Is(Data::CDataScheme::WRITE_CHILD_KEYS))
						if (!Write(SubPrm.GetName())) FAIL;

					// Save data of current child
					if (SubPrm.IsA<Data::PParams>())
					{
						// Current child is {}
						const Data::CParams& SubPrmParams = *SubPrm.GetValue<Data::PParams>();

						// Write element count of current child
						if (Rec.Flags.Is(Data::CDataScheme::WRITE_CHILD_COUNT))
						{
							CountPos = Stream.Tell();
							CountWritten = SubPrmParams.GetCount();
							if (!Write<short>(CountWritten)) FAIL;
						}

						if (SubScheme.IsValidPtr())
						{
							// If subscheme is declared, write this child by subscheme and fix its element count
							UPTR Count;
							if (!WriteParamsByScheme(SubPrmParams, *SubScheme, Schemes, Count)) FAIL;

							if (Rec.Flags.Is(Data::CDataScheme::WRITE_CHILD_COUNT) && Count != CountWritten)
							{
								U64 CurrPos = Stream.Tell();
								Stream.Seek(CountPos, IO::Seek_Begin);
								if (!Write<short>((short)Count)) FAIL;
								Stream.Seek(CurrPos, IO::Seek_Begin);
							}
						}
						else if (!WriteDataAsOfType(SubPrm.GetRawValue(), Rec.pType, Rec.Flags)) FAIL;
					}
					else if (SubPrm.IsA<Data::PDataArray>())
					{
						// Current child is []
						const Data::CDataArray& SubPrmArray = *SubPrm.GetValue<Data::PDataArray>();

						// Write element count of current child
						if (Rec.Flags.Is(Data::CDataScheme::WRITE_CHILD_COUNT))
							if (!Write(static_cast<U16>(SubPrmArray.size()))) FAIL;

						// Write array elements one-by-one
						for (UPTR k = 0; k < SubPrmArray.size(); ++k)
							if (!WriteDataAsOfType(SubPrmArray[k], Rec.pType, Rec.Flags)) FAIL;
					}
					else if (!WriteDataAsOfType(SubPrm.GetRawValue(), Rec.pType, Rec.Flags)) FAIL;
				}
			}
			else // PDataArray
			{
				// Data (self) is []
				const Data::CDataArray& PrmArray = *PrmValue->GetValue<Data::PDataArray>();

				// Write element count of self
				if (Rec.Flags.Is(Data::CDataScheme::WRITE_COUNT))
					if (!Write(static_cast<U16>(PrmArray.size()))) FAIL;

				// Write array elements one-by-one
				for (UPTR j = 0; j < PrmArray.size(); ++j)
				{
					const Data::CData& Element = PrmArray[j];
					if (SubScheme.IsValidPtr() && Element.IsA<Data::PParams>())
					{
						Data::CParams& SubPrmParams = *Element.GetValue<Data::PParams>();

						// Write element count of current child
						//!!!
						// NB: This may cause some problems. Need clarify behaviour of { [ { } ] } structure.
						if (Rec.Flags.Is(Data::CDataScheme::WRITE_CHILD_COUNT))
							if (!Write<short>(SubPrmParams.GetCount())) FAIL;

						// If element is {} and subscheme is declared, save element by subscheme
						if (!WriteParams(SubPrmParams, *SubScheme, Schemes)) FAIL;
					}
					else if (!WriteDataAsOfType(Element, Rec.pType, Rec.Flags)) FAIL;
				}
			}
		}
	}

	OK;
}
//---------------------------------------------------------------------

bool CBinaryWriter::WriteDataAsOfType(const Data::CData& Value, const DEM::Meta::CTypeInfo* pType, Data::CFlags Flags)
{
	if (!pType) return Write(Value);

	if (Value.GetType() != pType)
	{
		// Conversion cases //!!!Need CTypeInfo conversion!
		using DEM::Meta::TypeInfo;
		if (pType == &TypeInfo<float> && Value.IsA<int>())
			return Write((float)Value.GetValue<int>());
		else if (pType == &TypeInfo<int> && Value.IsA<float>())
			return Write((int)Value.GetValue<float>());
		else if (pType == &TypeInfo<int> && Value.IsA<bool>())
			return Write((int)Value.GetValue<bool>());
		else if (pType == &TypeInfo<CStrID> && Value.IsA<std::string>())
			return Write(Value.GetValue<std::string>());
		else if (pType == &TypeInfo<std::string> && Value.IsA<CStrID>())
			return Write(Value.GetValue<CStrID>());
		else FAIL;
	}

	return Data::Visit(Value, [this](const auto& TypedValue)
	{
		using T = std::remove_cvref_t<decltype(TypedValue)>;
		if constexpr (std::is_same_v<T, Data::CVoid>) return false;
		else return Write<T>(TypedValue);
	});
}
//---------------------------------------------------------------------

}
