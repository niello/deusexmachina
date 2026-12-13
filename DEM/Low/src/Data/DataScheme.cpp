#include "DataScheme.h"
#include <Data/DataVisit.h>

namespace Data
{

bool CDataScheme::Init(const CParams& Desc)
{
	for (UPTR i = 0; i < Desc.GetCount(); ++i)
	{
		const CParam& Prm = Desc.Get(i);
		const auto* pValue = Prm.GetRawValue().As<PParams>();
		if (!pValue) FAIL;
		const CParams& Value = **pValue;
		
		CRecord Rec;

		Rec.ID = Prm.GetName();

		Rec.Flags.SetTo(WRITE_KEY, Value.Get<bool>(CStrID("WriteKey"), false));
		Rec.Flags.SetTo(WRITE_COUNT, Value.Get<bool>(CStrID("WriteCount"), true));
		Rec.Flags.SetTo(WRITE_CHILD_KEYS, Value.Get<bool>(CStrID("WriteChildKeys"), false));
		Rec.Flags.SetTo(WRITE_CHILD_COUNT, Value.Get<bool>(CStrID("WriteChildCount"), true));
		Rec.Flags.SetTo(APPLY_SCHEME_TO_SELF, Value.Get<bool>(CStrID("ApplySchemeToSelf"), false));

		std::string FourCC;
		if (Value.TryGet<std::string>(FourCC, CStrID("FourCC")))
			Rec.FourCC.FromString(FourCC.c_str());
		else Rec.FourCC = 0;

		Rec.pType = nullptr;
		CData* TypeIDVal;
		if (Value.TryGet(TypeIDVal, CStrID("Type")))
		{
			if (const auto* pTypeCode = TypeIDVal->As<int>())
			{
				Rec.pType = VisitTypeByCode(static_cast<uint8_t>(*pTypeCode), [](auto Type) -> const DEM::Meta::CTypeInfo*
				{
					using T = typename decltype(Type)::type;
					if constexpr (std::is_same_v<T, CVoid>) return nullptr;
					else return &DEM::Meta::TypeInfo<T>;
				});
			}
			else if (const auto* pTypeName = TypeIDVal->As<std::string>()) Rec.pType = FindValueType(*pTypeName);
			else Sys::Error("CDataScheme::Init -> Wrong type of TypeID param. Must be int or string.");
		}

		CData* SchemeVal;
		if (Value.TryGet(SchemeVal, CStrID("Scheme")))
		{
			if (const auto* pSchemeDesc = SchemeVal->As<PParams>())
			{
				Rec.Scheme = n_new(CDataScheme);
				if (!Rec.Scheme->Init(**pSchemeDesc)) FAIL;
			}
			else if (const auto* pSchemeID = SchemeVal->As<CStrID>()) Rec.SchemeID = *pSchemeID;
			else Sys::Error("CDataScheme::Init -> Wrong type of Scheme param. Must be params or strid.");
		}

		CParam* pDflt;
		if (Value.TryGet(pDflt, CStrID("Default")))
			Rec.Default = pDflt->GetRawValue();

		Records.push_back(std::move(Rec));
	}

	OK;
}
//---------------------------------------------------------------------

} //namespace Data
