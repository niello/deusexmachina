#include "ParamsUtils.h"
#include <Utils.h>
#include <Data/HRD/HRDErrors.h>
#include <Data/HRD/HRDReader.h>
#include <Data/HRD/HRDWriter.h>
#include <filesystem>

namespace fs = std::filesystem;

namespace ParamsUtils
{

using DEM::HRD::EType;

struct CHRDToParams
{
	DEM::HRD::CReader<> Reader;
	const char*         pError = nullptr; // Only for a value that is correct in HRD, but has no place in CData
	size_t              ErrorOffset = 0;

	bool Fail(const char* pText, size_t Offset)
	{
		pError = pText;
		ErrorOffset = Offset;
		return false;
	}

	bool ReadVector(Data::CData& Out)
	{
		const size_t Offset = Reader.GetOffset();
		EType Type;
		if (!Reader.BeginVector(Type)) return false;

		float v[5]; // One more than supported to detect longer vectors
		size_t Count = 0;
		if (Type == EType::Integer || Type == EType::Real)
			while (Count < std::size(v) && Reader.NextVectorElement())
				if (!Reader.Read(v[Count++])) return Fail("The number is too big for float", Reader.GetOffset());

		switch (Count)
		{
			case 3:  Out = float3(v[0], v[1], v[2]); return true;
			case 4:  Out = float4(v[0], v[1], v[2], v[3]); return true;
			default: return Fail("Only vectors of 3 and 4 numbers are supported", Offset);
		}
	}

	bool ReadValue(Data::CData& Out)
	{
		switch (Reader.PeekType())
		{
			case EType::Null: return Reader.ReadNull();
			case EType::Bool: return Reader.Read(Out.New<bool>());
			case EType::Real: return Reader.Read(Out.New<float>()) || Fail("The number is too big for float", Reader.GetOffset());
			case EType::Integer:
			{
				// CData has no unsigned type, big values keep their bits
				int& Value = Out.New<int>();
				return Reader.Read(Value) || Reader.Read(reinterpret_cast<uint32_t&>(Value)) || Fail("The number doesn't fit 32 bits", Reader.GetOffset());
			}
			case EType::String:
			{
				std::string_view Value;
				Reader.Read(Value);
				Out.New<std::string>() = Value;
				return true;
			}
			case EType::SingleQuotedString:
			{
				std::string_view Value;
				Reader.Read(Value);
				Out = CStrID(std::string(Value));
				return true;
			}
			case EType::Vector: return ReadVector(Out);
			case EType::Array:
			{
				auto& Array = Out.New<Data::CDataArray>();
				Reader.BeginArray();
				while (Reader.NextElement())
					if (!ReadValue(Array.emplace_back())) return false;
				return Reader.IsValid();
			}
			case EType::Object: return Reader.BeginObject() && ReadObject(Out.New<Data::CParams>());
			default: return false;
		}
	}

	bool ReadObject(Data::CParams& Out)
	{
		std::string_view Key;
		while (Reader.NextKey(Key))
			if (!ReadValue(Out.emplace_back(CStrID(std::string(Key)), Data::CData()).second)) return false;
		return Reader.IsValid();
	}
};

bool LoadParamsFromHRD(const char* pFileName, Data::CParams& OutParams)
{
	std::vector<char> Text;
	if (!ReadAllFile(pFileName, Text)) return false;
	const size_t Length = Text.size();
	Text.push_back('\0');

	OutParams.clear();

	std::string Error;
	DEM::HRD::CIndex Index;
	if (Index.Build(Text.data(), Length))
	{
		CHRDToParams ToParams{ DEM::HRD::CReader<>(Index) };
		if (ToParams.ReadObject(OutParams)) return true;
		if (ToParams.pError) Error = DEM::HRD::FormatError(pFileName, { Text.data(), Length }, ToParams.ErrorOffset, ToParams.pError);
	}

	std::cerr << (Error.empty() ? DEM::HRD::DescribeError(pFileName, { Text.data(), Length }) : Error) + '\n';
	return false;
}
//---------------------------------------------------------------------

/*
bool LoadParamsFromPRM(const char* pFileName, Data::CParams& OutParams)
{
	IO::PStream File = IOSrv->CreateStream(pFileName);
	if (!File || !File->Open(IO::SAM_READ)) return nullptr;
	IO::CBinaryReader Reader(*File);

	Data::PParams Params = n_new(Data::CParams);
	if (!Reader.ReadParams(*Params)) return false;
	OutParams = Params;
	return true;
}
//---------------------------------------------------------------------

bool LoadDescFromPRM(const char* pRootPath, const char* pRelativeFileName, Data::CParams& OutParams)
{
	Data::PParams Main;
	if (!ParamsUtils::LoadParamsFromPRM(std::string(pRootPath) + pRelativeFileName, Main)) return false;
	if (Main.IsNullPtr()) return false;

	std::string BaseName;
	if (Main->Get(BaseName, CStrID("_Base_")))
	{
		n_assert(BaseName != pRelativeFileName);
		if (!LoadDescFromPRM(pRootPath, BaseName + ".prm", OutParams)) return false;
		OutParams->Merge(*Main, Data::Merge_AddNew | Data::Merge_Replace | Data::Merge_Deep); //!!!can specify merge flags in Desc!
	}
	else OutParams = n_new(Data::CParams(*Main));

	return true;
}
//---------------------------------------------------------------------
*/

bool LoadSchemes(const char* pFileName, Data::CSchemeSet& OutSchemes)
{
	Data::CParams SchemeDescs;
	if (!ParamsUtils::LoadParamsFromHRD(pFileName, SchemeDescs)) return false;
	if (SchemeDescs.empty()) return false;

	for (const auto& Prm : SchemeDescs)
	{
		if (!Prm.second.IsA<Data::CParams>()) return false;

		Data::CDataScheme Scheme;
		if (!Scheme.Init(Prm.second.GetValue<Data::CParams>())) return false;
		OutSchemes[Prm.first] = std::move(Scheme);
	}

	return true;
}
//---------------------------------------------------------------------

static void WriteParams(DEM::HRD::CWriter& Writer, const Data::CParams& Params);

static void WriteVector(DEM::HRD::CWriter& Writer, std::span<const float> Values)
{
	Writer.BeginVector();
	for (const float Value : Values) Writer.Real(Value);
	Writer.EndVector();
}
//---------------------------------------------------------------------

static void WriteData(DEM::HRD::CWriter& Writer, const Data::CData& Value)
{
	if (Value.IsVoid()) Writer.Null();
	else if (Value.IsA<bool>()) Writer.Bool(Value.GetValue<bool>());
	else if (Value.IsA<int>()) Writer.Integer(Value.GetValue<int>());
	else if (Value.IsA<float>()) Writer.Real(Value.GetValue<float>());
	else if (Value.IsA<std::string>()) Writer.String(Value.GetValue<std::string>());
	else if (Value.IsA<CStrID>()) Writer.SingleQuotedString(Value.GetValue<CStrID>().ToString());
	else if (Value.IsA<float3>()) WriteVector(Writer, Value.GetValue<float3>().v);
	else if (Value.IsA<float4>()) WriteVector(Writer, Value.GetValue<float4>().v);
	else if (Value.IsA<Data::CDataArray>())
	{
		Writer.BeginArray();
		for (const auto& Element : Value.GetValue<Data::CDataArray>()) WriteData(Writer, Element);
		Writer.EndArray();
	}
	else if (Value.IsA<Data::CParams>())
	{
		Writer.BeginObject();
		WriteParams(Writer, Value.GetValue<Data::CParams>());
		Writer.EndObject();
	}
	else
	{
		assert(false && "WriteData() > HRD has no form for this type!");
		Writer.Null();
	}
}
//---------------------------------------------------------------------

static void WriteParams(DEM::HRD::CWriter& Writer, const Data::CParams& Params)
{
	for (const auto& [Key, Value] : Params)
	{
		Writer.Key(Key.ToString());
		WriteData(Writer, Value);
	}
}
//---------------------------------------------------------------------

bool SaveParamsToHRD(const char* pFileName, const Data::CParams& Params)
{
	DEM::HRD::CWriter Writer;
	WriteParams(Writer, Params);
	const std::string Text = Writer.Finish();

	// Don't replace a good file with a broken one if some string has a wrong encoding
	DEM::HRD::CIndex Index;
	if (!Index.Build(Text.c_str(), Text.size()))
	{
		std::cerr << DEM::HRD::DescribeError(pFileName, Text) + '\n';
		return false;
	}

	const auto Path = fs::path(pFileName);
	fs::create_directories(Path.parent_path());

	std::ofstream File(Path, std::ios_base::binary | std::ios_base::trunc);
	File.write(Text.data(), Text.size());
	return File.good();
}
//---------------------------------------------------------------------

/*
bool SaveParamsToPRM(const char* pFileName, const Data::CParams& Params)
{
	IO::PStream File = IOSrv->CreateStream(pFileName);
	if (!File || !File->Open(IO::SAM_WRITE)) return false;
	IO::CBinaryWriter Writer(*File);
	return Writer.WriteParams(Params);
}
//---------------------------------------------------------------------
*/

static bool WriteDataAsOfType(std::ostream& Stream, const Data::CData& Value, int TypeID, uint8_t ComponentCount)
{
	if (TypeID == INVALID_TYPE_ID)
	{
		WriteStream(Stream, Value);
	}
	else if (Value.GetTypeID() != TypeID)
	{
		// Conversion cases //!!!Need CType conversion!
		if (TypeID == DATA_TYPE_ID(float) && Value.IsA<int>())
			WriteStream(Stream, static_cast<float>(Value.GetValue<int>()));
		else if (TypeID == DATA_TYPE_ID(int) && Value.IsA<float>())
			WriteStream(Stream, static_cast<int>(Value.GetValue<float>()));
		else if (TypeID == DATA_TYPE_ID(int) && Value.IsA<bool>())
			WriteStream(Stream, static_cast<int>(Value.GetValue<bool>()));
		else if (TypeID == DATA_TYPE_ID(CStrID) && Value.IsA<std::string>())
			WriteStream(Stream, Value.GetValue<std::string>());
		else if (TypeID == DATA_TYPE_ID(std::string) && Value.IsA<CStrID>())
			WriteStream(Stream, Value.GetValue<CStrID>());
		else if (TypeID == DATA_TYPE_ID(float4) && Value.IsA<float3>())
		{
			assert(ComponentCount >= 1 && ComponentCount <= 3);
			Stream.write(reinterpret_cast<const char*>(&Value.GetValue<float3>().x), ComponentCount * sizeof(float));
		}
		else return false;
	}
	else if (TypeID == DATA_TYPE_ID(bool))
		WriteStream(Stream, Value.GetValue<bool>());
	else if (TypeID == DATA_TYPE_ID(int))
		WriteStream(Stream, Value.GetValue<int>());
	else if (TypeID == DATA_TYPE_ID(float))
		WriteStream(Stream, Value.GetValue<float>());
	else if (TypeID == DATA_TYPE_ID(std::string))
		WriteStream(Stream, Value.GetValue<std::string>());
	else if (TypeID == DATA_TYPE_ID(CStrID))
		WriteStream(Stream, Value.GetValue<CStrID>());
	else if (TypeID == DATA_TYPE_ID(float3))
	{
		assert(ComponentCount >= 1 && ComponentCount <= 3);
		Stream.write(reinterpret_cast<const char*>(&Value.GetValue<float3>().x), ComponentCount * sizeof(float));
	}
	else if (TypeID == DATA_TYPE_ID(float4))
	{
		assert(ComponentCount >= 1 && ComponentCount <= 4);
		Stream.write(reinterpret_cast<const char*>(&Value.GetValue<float4>().x), ComponentCount * sizeof(float));
	}
	else return false;

	return true;
}
//---------------------------------------------------------------------

bool SaveParamsByScheme(std::ostream& Stream, const Data::CParams& Params, const Data::CDataScheme& Scheme, const Data::CSchemeSet& SchemeSet, size_t* pElementsWritten)
{
	if (pElementsWritten) *pElementsWritten = 0;

	for (const auto& Rec : Scheme.Records)
	{
		const Data::CData* pPrmValue;
		if (!TryGetParam(pPrmValue, Params, Rec.ID))
		{
			if (Rec.Default.IsValid()) pPrmValue = &Rec.Default;
			else continue;
		}

		if (pElementsWritten) ++(*pElementsWritten);

		// Write Key or FourCC of current param
		if (Rec.FourCC)
		{
			WriteStream(Stream, Rec.FourCC);
		}
		else if (Rec.WriteKey)
		{
			WriteStream(Stream, Rec.ID);
		}

		// Write data (self)
		if (!pPrmValue->IsA<Data::CParams>() && !pPrmValue->IsA<Data::CDataArray>())
		{
			// Data (self) is not {} or [], write as of type
			if (!WriteDataAsOfType(Stream, *pPrmValue, Rec.TypeID, Rec.ComponentCount)) return false;
		}
		else 
		{
			// Data (self) is {} or [], get subscheme if declared
			const Data::CDataScheme* pSubScheme;
			if (Rec.SchemeID)
			{
				auto SubIt = SchemeSet.find(Rec.SchemeID);
				if (SubIt == SchemeSet.cend()) return false;
				pSubScheme = &SubIt->second;
			}
			else pSubScheme = Rec.Scheme.get();

			if (pPrmValue->IsA<Data::CParams>())
			{
				// Data (self) is {}
				const Data::CParams& PrmParams = pPrmValue->GetValue<Data::CParams>();

				// Write element count of self
				std::streampos CountPos;
				size_t CountWritten;
				if (Rec.WriteCount)
				{
					CountPos = Stream.tellp();
					CountWritten = PrmParams.size();
					WriteStream(Stream, static_cast<uint16_t>(CountWritten));
				}

				if (pSubScheme && Rec.ApplySchemeToSelf)
				{
					// Apply scheme on self
					size_t Count;
					if (!SaveParamsByScheme(Stream, PrmParams, *pSubScheme, SchemeSet, &Count)) return false;

					// Fix element count of self
					if (Rec.WriteCount && Count != CountWritten)
					{
						auto CurrPos = Stream.tellp();
						Stream.seekp(CountPos, std::ios_base::beg);
						WriteStream(Stream, static_cast<uint16_t>(Count));
						Stream.seekp(CurrPos, std::ios_base::beg);
					}
				}
				else
				{
					// Apply scheme on children, iterate over them one by one
					for (const auto& SubPrm : PrmParams)
					{
						// Write key (ID) of current child
						if (Rec.WriteChildKeys)
							WriteStream(Stream, SubPrm.first);

						// Save data of current child
						if (SubPrm.second.IsA<Data::CParams>())
						{
							// Current child is {}
							const Data::CParams& SubPrmParams = SubPrm.second.GetValue<Data::CParams>();

							// Write element count of current child
							if (Rec.WriteChildCount)
							{
								CountPos = Stream.tellp();
								CountWritten = PrmParams.size();
								WriteStream(Stream, static_cast<uint16_t>(CountWritten));
							}

							if (pSubScheme)
							{
								// FIXME: duplicated code! if all subschemes are processed with this,
								// move count writing into SaveParamsByScheme?

								// If subscheme is declared, write this child by subscheme and fix its element count
								size_t Count;
								if (!SaveParamsByScheme(Stream, SubPrmParams, *pSubScheme, SchemeSet, &Count)) return false;

								if (Rec.WriteCount && Count != CountWritten)
								{
									auto CurrPos = Stream.tellp();
									Stream.seekp(CountPos, std::ios_base::beg);
									WriteStream(Stream, static_cast<uint16_t>(Count));
									Stream.seekp(CurrPos, std::ios_base::beg);
								}
							}
							else
							{
								if (!WriteDataAsOfType(Stream, SubPrm.second, Rec.TypeID, Rec.ComponentCount)) return false;
							}
						}
						else if (SubPrm.second.IsA<Data::CDataArray>())
						{
							// Current child is []
							const Data::CDataArray& SubPrmArray = SubPrm.second.GetValue<Data::CDataArray>();

							// Write element count of current child
							if (Rec.WriteChildCount)
								WriteStream(Stream, static_cast<uint16_t>(SubPrmArray.size()));

							// Write array elements one-by-one
							for (const auto& Element : SubPrmArray)
								if (!WriteDataAsOfType(Stream, Element, Rec.TypeID, Rec.ComponentCount)) return false;
						}
						else
						{
							if (!WriteDataAsOfType(Stream, SubPrm.second, Rec.TypeID, Rec.ComponentCount)) return false;
						}
					}
				}
			}
			else // PDataArray
			{
				// Data (self) is []
				const Data::CDataArray& PrmArray = pPrmValue->GetValue<Data::CDataArray>();

				// Write element count of self
				if (Rec.WriteCount)
					WriteStream(Stream, static_cast<uint16_t>(PrmArray.size()));

				// Write array elements one-by-one
				for (const auto& Element : PrmArray)
				{
					if (pSubScheme && Element.IsA<Data::CParams>())
					{
						const Data::CParams& SubPrmParams = Element.GetValue<Data::CParams>();

						// Write element count of current child
						//!!!
						// NB: This may cause some problems. Need clarify behaviour of { [ { } ] } structure.
						if (Rec.WriteChildCount)
							WriteStream(Stream, static_cast<uint16_t>(SubPrmParams.size()));

						// If element is {} and subscheme is declared, save element by subscheme
						if (!SaveParamsByScheme(Stream, SubPrmParams, *pSubScheme, SchemeSet)) return false;
					}
					else
					{
						if (!WriteDataAsOfType(Stream, Element, Rec.TypeID, Rec.ComponentCount)) return false;
					}
				}
			}
		}
	}

	return true;
}
//---------------------------------------------------------------------

bool SaveParamsByScheme(const char* pFileName, const Data::CParams& Params, CStrID SchemeID, const Data::CSchemeSet& SchemeSet)
{
	auto It = SchemeSet.find(SchemeID);
	if (It == SchemeSet.cend()) return false;

	const Data::CDataScheme& Scheme = It->second;

	auto Path = fs::path(pFileName);

	fs::create_directories(Path.parent_path());

	std::ofstream File(Path, std::ios_base::binary | std::ios_base::trunc);
	if (!File) return false;

	return SaveParamsByScheme(File, Params, Scheme, SchemeSet);
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(Data::CData& Out, const Data::CParams& Params, const char* pKey)
{
	auto It = std::ranges::find(Params, CStrID(pKey), &DEM_RANGE_VAL(Params)::first);
	if (It == Params.cend()) return false;
	Out = It->second;
	return true;
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(const Data::CData*& Out, const Data::CParams& Params, const char* pKey)
{
	auto It = std::ranges::find(Params, CStrID(pKey), &DEM_RANGE_VAL(Params)::first);
	if (It == Params.cend())
	{
		Out = nullptr;
		return false;
	}
	Out = &It->second;
	return true;
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(const Data::CParams*& Out, const Data::CParams& Params, const char* pKey)
{
	auto It = std::ranges::find(Params, CStrID(pKey), &DEM_RANGE_VAL(Params)::first);
	if (It == Params.cend() || !It->second.IsA<Data::CParams>())
	{
		Out = nullptr;
		return false;
	}
	Out = &It->second.GetValue<Data::CParams>();
	return true;
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(const Data::CDataArray*& Out, const Data::CParams& Params, const char* pKey)
{
	auto It = std::ranges::find(Params, CStrID(pKey), &DEM_RANGE_VAL(Params)::first);
	if (It == Params.cend() || !It->second.IsA<Data::CDataArray>())
	{
		Out = nullptr;
		return false;
	}
	Out = &It->second.GetValue<Data::CDataArray>();
	return true;
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(const Data::CData*& Out, Data::CParams& Params, const char* pKey)
{
	return TryGetParam(Out, static_cast<const Data::CParams&>(Params), pKey);
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(const Data::CParams*& Out, Data::CParams& Params, const char* pKey)
{
	return TryGetParam(Out, static_cast<const Data::CParams&>(Params), pKey);
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(const Data::CDataArray*& Out, Data::CParams& Params, const char* pKey)
{
	return TryGetParam(Out, static_cast<const Data::CParams&>(Params), pKey);
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(Data::CData*& Out, Data::CParams& Params, const char* pKey)
{
	auto It = std::ranges::find(Params, CStrID(pKey), &DEM_RANGE_VAL(Params)::first);
	if (It == Params.end())
	{
		Out = nullptr;
		return false;
	}
	Out = &It->second;
	return true;
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(Data::CParams*& Out, Data::CParams& Params, const char* pKey)
{
	auto It = std::ranges::find(Params, CStrID(pKey), &DEM_RANGE_VAL(Params)::first);
	if (It == Params.end() || !It->second.IsA<Data::CParams>())
	{
		Out = nullptr;
		return false;
	}
	Out = &It->second.GetValue<Data::CParams>();
	return true;
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(Data::CDataArray*& Out, Data::CParams& Params, const char* pKey)
{
	auto It = std::ranges::find(Params, CStrID(pKey), &DEM_RANGE_VAL(Params)::first);
	if (It == Params.end() || !It->second.IsA<Data::CDataArray>())
	{
		Out = nullptr;
		return false;
	}
	Out = &It->second.GetValue<Data::CDataArray>();
	return true;
}
//---------------------------------------------------------------------

template<>
const bool TryGetParam(Data::CData& Out, Data::CParamsSorted& Params, const char* pKey)
{
	auto It = Params.find(CStrID(pKey));
	if (It == Params.cend()) return false;
	Out = It->second;
	return true;
}
//---------------------------------------------------------------------

}
