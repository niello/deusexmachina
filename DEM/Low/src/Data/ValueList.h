#pragma once
#include <array>
#include <cstddef>
#include <type_traits>
#include <utility>

// Aggregate list of values of different types, used instead of std::tuple, which is much more expensive to instantiate
// in MSVC. Also usable in constant expressions and as a member of literal types.

namespace DEM::Meta
{

template<size_t I, typename T>
struct CValueLeaf
{
	T Value;
};

template<typename TIndices, typename... T> struct CValueListImpl;

template<size_t... I, typename... T>
struct CValueListImpl<std::index_sequence<I...>, T...> : CValueLeaf<I, T>...
{
	static constexpr size_t Count = sizeof...(T);
};

template<typename... T>
using CValueList = CValueListImpl<std::index_sequence_for<T...>, T...>;

template<size_t I, typename T>
constexpr const T& GetAt(const CValueLeaf<I, T>& Leaf) { return Leaf.Value; }

template<bool... Selected>
consteval auto MakeSelectedIndices()
{
	constexpr bool IsSelected[] = { Selected..., false };
	std::array<size_t, (size_t{ Selected } + ... + 0)> Result{};
	size_t K = 0;
	for (size_t I = 0; I < sizeof...(Selected); ++I)
		if (IsSelected[I]) Result[K++] = I;
	return Result;
}

template<auto Indices, typename TList, size_t... K>
constexpr auto SelectAt(std::index_sequence<K...>, const TList& List)
{
	return CValueList<std::remove_cvref_t<decltype(GetAt<Indices[K]>(List))>...>{ { GetAt<Indices[K]>(List) }... };
}

// A list of copies of the items at positions from Indices, e.g. from MakeSelectedIndices<Predicate<TItems>...>()
template<auto Indices, typename... TItems>
constexpr auto SelectItems(const TItems&... Items)
{
	if constexpr (Indices.empty())
		return CValueList<>{};
	else
		return SelectAt<Indices>(std::make_index_sequence<Indices.size()>{}, CValueList<const TItems&...>{ { Items }... });
}

}
