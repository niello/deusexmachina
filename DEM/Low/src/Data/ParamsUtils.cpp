#include "ParamsUtils.h"

#include <Data/HRD/HRDErrors.h>
#include <Data/HRD/HRDReader.h>
#include <Data/HRD/HRDWriter.h>
#include <Data/DataScheme.h>
#include <Data/DataVisit.h>
#include <IO/IOServer.h>
#include <IO/BinaryReader.h>
#include <IO/BinaryWriter.h>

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

	template<typename T>
	bool Read(Data::CData& Out)
	{
		T Value;
		if (!Reader.Read(Value)) return false;
		Out = Value;
		return true;
	}

	bool ReadVector(Data::CData& Out)
	{
		const size_t Offset = Reader.GetOffset();
		EType Type;
		if (!Reader.BeginVector(Type)) return false;

		float v[17]; // One more than supported to detect longer vectors
		size_t Count = 0;
		if (Type == EType::Integer || Type == EType::Real)
			while (Count < std::size(v) && Reader.NextVectorElement())
				if (!Reader.Read(v[Count++])) return Fail("The number is too big for float", Reader.GetOffset());

		switch (Count)
		{
			case 3:  Out = vector3(v[0], v[1], v[2]); return true;
			case 4:  Out = vector4(v[0], v[1], v[2], v[3]); return true;
			case 16: Out = matrix44(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12], v[13], v[14], v[15]); return true;
			default: return Fail("Only vectors of 3, 4 and 16 numbers are supported", Offset);
		}
	}

	bool ReadValue(Data::CData& Out)
	{
		switch (Reader.PeekType())
		{
			case EType::Null: return Reader.ReadNull();
			case EType::Bool: return Read<bool>(Out);
			case EType::Real: return Read<float>(Out) || Fail("The number is too big for float", Reader.GetOffset());
			case EType::Integer:
			{
				// CData has no unsigned type, big values keep their bits
				int Value;
				if (!Reader.Read(Value) && !Reader.Read(reinterpret_cast<U32&>(Value)))
					return Fail("The number doesn't fit 32 bits", Reader.GetOffset());
				Out = Value;
				return true;
			}
			case EType::String:
			{
				std::string_view Value;
				Reader.Read(Value);
				Out = std::string(Value);
				return true;
			}
			case EType::SingleQuotedString:
			{
				std::string_view Value;
				Reader.Read(Value);
				Out = CStrID::Intern(Value);
				return true;
			}
			case EType::Vector: return ReadVector(Out);
			case EType::Array:
			{
				Data::PDataArray Array(n_new(Data::CDataArray));
				Out = Array;
				Reader.BeginArray();
				while (Reader.NextElement())
					if (!ReadValue(Array->emplace_back())) return false;
				return Reader.IsValid();
			}
			case EType::Object:
			{
				Data::PParams Object(n_new(Data::CParams));
				Out = Object;
				return Reader.BeginObject() && ReadObject(*Object);
			}
			default: return false;
		}
	}

	bool ReadObject(Data::CParams& Out)
	{
		std::string_view Key;
		while (Reader.NextKey(Key))
		{
			Data::CData Value;
			if (!ReadValue(Value)) return false;
			Out.Set(CStrID::Intern(Key), std::move(Value));
		}
		return Reader.IsValid();
	}
};

struct CParamsToHRD
{
	DEM::HRD::CWriter Writer;

	bool operator ()(const Data::CVoid&) { Writer.Null(); return true; }
	bool operator ()(const bool& Value) { Writer.Bool(Value); return true; }
	bool operator ()(const int& Value) { Writer.Integer(Value); return true; }
	bool operator ()(const float& Value) { Writer.Real(Value); return true; }
	bool operator ()(const std::string& Value) { Writer.String(Value); return true; }
	bool operator ()(const CStrID& Value) { Writer.SingleQuotedString(Value.ToStringView()); return true; }
	bool operator ()(const vector3& Value) { return Vector(Value.v); }
	bool operator ()(const vector4& Value) { return Vector(Value.v); }
	bool operator ()(const matrix44& Value) { return Vector({ &Value.m[0][0], 16 }); }
	bool operator ()(const Data::CBufferMalloc&) { return false; }

	bool operator ()(const Data::PDataArray& Value)
	{
		Writer.BeginArray();
		for (const auto& Element : *Value)
			if (!Data::Visit(Element, *this)) return false;
		Writer.EndArray();
		return true;
	}

	bool operator ()(const Data::PParams& Value)
	{
		Writer.BeginObject();
		if (!Pairs(*Value)) return false;
		Writer.EndObject();
		return true;
	}

	bool Vector(std::span<const float> Values)
	{
		Writer.BeginVector();
		for (const float Value : Values) Writer.Real(Value);
		Writer.EndVector();
		return true;
	}

	bool Pairs(const Data::CParams& Params)
	{
		for (const auto& Param : Params)
		{
			Writer.Key(Param.GetName().ToStringView());
			if (!Data::Visit(Param.GetRawValue(), *this)) return false;
		}
		return true;
	}
};

bool LoadParamsFromHRD(IO::IStream& Stream, std::string_view FileName, Data::CParams& Out)
{
	std::string Text(static_cast<size_t>(Stream.GetSize() - Stream.Tell()), '\0');
	if (Stream.Read(Text.data(), Text.size()) != Text.size()) return false;

	Out.Clear();

	std::string Error;
	DEM::HRD::CIndex Index;
	if (Index.Build(Text.c_str(), Text.size()))
	{
		CHRDToParams ToParams{ DEM::HRD::CReader<>(Index) };
		if (ToParams.ReadObject(Out)) return true;
		if (ToParams.pError) Error = DEM::HRD::FormatError(FileName, Text, ToParams.ErrorOffset, ToParams.pError);
	}

	::Sys::Log((Error.empty() ? DEM::HRD::DescribeError(FileName, Text) : Error) + '\n');
	return false;
}
//---------------------------------------------------------------------

Data::PParams LoadParamsFromHRD(const char* pFileName)
{
	IO::PStream File = IOSrv->CreateStream(pFileName, IO::SAM_READ, IO::SAP_SEQUENTIAL);
	if (!File || !File->IsOpened()) return nullptr;

	Data::PParams Params(n_new(Data::CParams()));
	return LoadParamsFromHRD(*File, pFileName, *Params) ? Params : nullptr;
}
//---------------------------------------------------------------------

Data::PParams LoadParamsFromPRM(const char* pFileName)
{
	IO::PStream File = IOSrv->CreateStream(pFileName, IO::SAM_READ, IO::SAP_SEQUENTIAL);
	if (!File || !File->IsOpened()) return nullptr;
	IO::CBinaryReader Reader(*File);

	Data::PParams Params = n_new(Data::CParams);
	return Reader.ReadParams(*Params) ? Params : nullptr;
}
//---------------------------------------------------------------------

Data::PParams LoadDescFromPRM(const char* pRootPath, const char* pRelativeFileName)
{
	Data::PParams Main = ParamsUtils::LoadParamsFromPRM((std::string(pRootPath) + pRelativeFileName).c_str());
	if (!Main) return nullptr;

	std::string BaseName;
	if (!Main->TryGet(BaseName, "_Base_"_sid)) return Main;

	if (BaseName == pRelativeFileName)
	{
		::Sys::Error("LoadDescFromPRM() > _Base_ can't be self!");
		return nullptr;
	}

	Data::PParams Params = LoadDescFromPRM(pRootPath, (BaseName + ".prm").c_str());
	if (!Params) return nullptr;

	Params->Merge(*Main, Data::Merge_AddNew | Data::Merge_Replace | Data::Merge_Deep); //!!!can specify merge flags in Desc!

	return Params;
}
//---------------------------------------------------------------------

bool LoadDataSerializationSchemesFromDSS(const char* pFileName, std::map<CStrID, Data::PDataScheme>& OutSchemes)
{
	Data::PParams SchemeDescs = ParamsUtils::LoadParamsFromHRD(pFileName);
	if (!SchemeDescs) FAIL;

	for (UPTR i = 0; i < SchemeDescs->GetCount(); ++i)
	{
		const Data::CParam& Prm = SchemeDescs->Get(i);
		if (!Prm.IsA<Data::PParams>()) FAIL;

		OutSchemes.erase(Prm.GetName());

		Data::PDataScheme Scheme = n_new(Data::CDataScheme);
		if (!Scheme->Init(*Prm.GetValue<Data::PParams>())) FAIL;
		OutSchemes.emplace(Prm.GetName(), Scheme);
	}

	OK;
}
//---------------------------------------------------------------------

bool SaveParamsToHRD(const char* pFileName, const Data::CParams& Params)
{
	CParamsToHRD ToHRD;
	if (!ToHRD.Pairs(Params)) return false;
	const std::string Text = ToHRD.Writer.Finish();

	// Don't replace a good file with a broken one if some string has a wrong encoding
	DEM::HRD::CIndex Index;
	if (!Index.Build(Text.c_str(), Text.size()))
	{
		::Sys::Log(DEM::HRD::DescribeError(pFileName, Text) + '\n');
		return false;
	}

	IO::PStream File = IOSrv->CreateStream(pFileName, IO::SAM_WRITE, IO::SAP_SEQUENTIAL);
	if (!File || !File->IsOpened()) return false;
	return File->Write(Text.data(), Text.size()) == Text.size();
}
//---------------------------------------------------------------------

bool SaveParamsToPRM(const char* pFileName, const Data::CParams& Params)
{
	IO::PStream File = IOSrv->CreateStream(pFileName, IO::SAM_WRITE, IO::SAP_SEQUENTIAL);
	if (!File || !File->IsOpened()) FAIL;
	IO::CBinaryWriter Writer(*File);
	return Writer.WriteParams(Params);
}
//---------------------------------------------------------------------

}

namespace Data
{

std::string ToString(const CParams& Value)
{
	ParamsUtils::CParamsToHRD ToHRD;
	return ToHRD.Pairs(Value) ? ToHRD.Writer.Finish() : std::string{};
}
//---------------------------------------------------------------------

}
