#pragma once
#include <Data/Params.h>
#include <Data/DataArray.h>
#include <Math/Matrix44.h>
#include <variant>

namespace Data
{

template<typename F>
decltype(auto) CData::Visit(F Visitor) const
{
	switch (GetTypeID())
	{
		case CTypeID<bool>::TypeID: return Visitor(GetValue<bool>());
		case CTypeID<int>::TypeID: return Visitor(GetValue<int>());
		case CTypeID<float>::TypeID: return Visitor(GetValue<float>());
		case CTypeID<std::string>::TypeID: return Visitor(GetValue<std::string>());
		case CTypeID<CStrID>::TypeID: return Visitor(GetValue<CStrID>());
		case CTypeID<vector3>::TypeID: return Visitor(GetValue<vector3>());
		case CTypeID<vector4>::TypeID: return Visitor(GetValue<vector4>());
		case CTypeID<matrix44>::TypeID: return Visitor(GetValue<matrix44>());
		case CTypeID<PParams>::TypeID: return Visitor(GetValue<PParams>());
		case CTypeID<PDataArray>::TypeID: return Visitor(GetValue<PDataArray>());
		default: return Visitor(std::monostate{});
	}
}
//---------------------------------------------------------------------

}
