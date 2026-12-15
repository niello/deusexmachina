#pragma once
#include <Data/Data.h>
#include <Data/Ptr.h>
#include <tuple>

// Types of values in params and data arrays: the data model shared by HRD and PRM files, Lua and the tools.
// The types must be complete where a value is visited, Data/DataVisit.h includes them all.

class vector3;
class vector4;
class matrix44;

namespace Data
{
class CStringID;
}

using CStrID = Data::CStringID;

namespace Data
{
class CParams;
class CDataArray;
class CBufferMalloc;
typedef Ptr<CParams> PParams;
typedef Ptr<CDataArray> PDataArray;
}

namespace DEM::Meta
{
template<> inline constexpr bool IsComparedByPointee<Data::PParams> = true;
template<> inline constexpr bool IsComparedByPointee<Data::PDataArray> = true;
}

namespace Data
{

// Visitors get it for a void value, a value of an unlisted type or an unknown code
struct CVoid {};

template<typename T, uint8_t TCode, DEM::Meta::CFixedString TName>
struct CValueType
{
	using TValue = T;
	static constexpr uint8_t          Code = TCode;
	static constexpr std::string_view Name = TName.View();
};

// Code is the type tag in PRM files, never change one. Name is the type in HRD schemes.
using TValueTypes = std::tuple<
	CValueType<bool, 1, "bool">,
	CValueType<int, 2, "int">,
	CValueType<float, 3, "float">,
	CValueType<std::string, 4, "string">,
	CValueType<CStrID, 5, "strid">,
	CValueType<vector4, 7, "vector4">,
	CValueType<matrix44, 8, "matrix">,
	CValueType<CBufferMalloc, 9, "buffer">,
	CValueType<PDataArray, 10, "array">,
	CValueType<PParams, 11, "params">,
	CValueType<vector3, 16, "vector3">>; //???need or completely replace with vector4 for CData uses?

// PRM type tag of a void value
constexpr uint8_t VoidValueCode = 0xff;

template<typename TList, size_t I> using TEntryAt = std::tuple_element_t<I, TList>;
template<typename TList> using TEntryIndices = std::make_index_sequence<std::tuple_size_v<TList>>;

namespace Detail
{

template<typename TList, typename T, size_t... I>
consteval size_t FindEntryIndex(std::index_sequence<I...>)
{
	size_t Index = sizeof...(I);
	((std::is_same_v<T, typename TEntryAt<TList, I>::TValue> ? (Index = I) : 0), ...);
	return Index;
}
//---------------------------------------------------------------------

template<typename TList, size_t I, typename F>
decltype(auto) Visit(const CData& Value, F& Visitor)
{
	if constexpr (I == std::tuple_size_v<TList>)
		return Visitor(CVoid{});
	else
	{
		using T = typename TEntryAt<TList, I>::TValue;
		if (Value.IsA<T>()) return Visitor(Value.GetValue<T>());
		return Visit<TList, I + 1>(Value, Visitor);
	}
}
//---------------------------------------------------------------------

template<typename TList, size_t I, typename F>
decltype(auto) VisitTypeByCode(uint8_t Code, F& Fn)
{
	if constexpr (I == std::tuple_size_v<TList>)
		return Fn(std::type_identity<CVoid>{});
	else
	{
		using TEntry = TEntryAt<TList, I>;
		if (Code == TEntry::Code) return Fn(std::type_identity<typename TEntry::TValue>{});
		return VisitTypeByCode<TList, I + 1>(Code, Fn);
	}
}
//---------------------------------------------------------------------

}

template<typename T, typename TList = TValueTypes> constexpr size_t ValueTypeIndex = Detail::FindEntryIndex<TList, T>(TEntryIndices<TList>{});
template<typename T, typename TList = TValueTypes> concept IsValueType = ValueTypeIndex<T, TList> < std::tuple_size_v<TList>;
template<typename T, typename TList = TValueTypes> requires IsValueType<T, TList>
constexpr uint8_t ValueTypeCode = TEntryAt<TList, ValueTypeIndex<T, TList>>::Code;

// Value types StringUtils::ToString has an exact overload for. Checking the call instead would accept a Ptr through bool.
template<typename T>
concept HasStringForm = IsValueType<T> && !std::is_same_v<T, PParams> && !std::is_same_v<T, PDataArray> && !std::is_same_v<T, CBufferMalloc>;

// A chain of type pointer compares, measured faster than a jump table on the type name hash
template<typename TList = TValueTypes, typename F>
decltype(auto) Visit(const CData& Value, F&& Visitor)
{
	return Detail::Visit<TList, 0>(Value, Visitor);
}
//---------------------------------------------------------------------

template<typename TList = TValueTypes, typename F>
decltype(auto) VisitTypeByCode(uint8_t Code, F&& Fn)
{
	return Detail::VisitTypeByCode<TList, 0>(Code, Fn);
}
//---------------------------------------------------------------------

template<typename TList = TValueTypes>
const DEM::Meta::CTypeInfo* FindValueType(std::string_view Name)
{
	return [Name]<size_t... I>(std::index_sequence<I...>)
	{
		const DEM::Meta::CTypeInfo* pFound = nullptr;
		((Name == TEntryAt<TList, I>::Name ? (pFound = &DEM::Meta::TypeInfo<typename TEntryAt<TList, I>::TValue>) : nullptr), ...);
		return pFound;
	}(TEntryIndices<TList>{});
}
//---------------------------------------------------------------------

}
