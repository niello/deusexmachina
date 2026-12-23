#pragma once
#include <Data/Metadata.h>

// Rules shared by all serialization formats

namespace DEM::Serialization
{

// Read-only members can't be loaded, so they are never saved
template<typename TMember> constexpr bool IsSaved = TMember::CanWrite && !TMember::Has(Meta::NoSave);

template<typename T> concept IsDiffedByMembers = Meta::IsDescribed<T> && !(Meta::TypeFlags<T> & Meta::NoDiff);

// Described types are compared by saved members, arrays and ranges of them by elements, other values with operator ==
template<typename T, typename U>
bool SerializesEqually(const T& a, const U& b)
{
	if constexpr (std::is_same_v<T, U> && Meta::IsDescribed<T>)
	{
		bool Result = true;
		Meta::ForEachMember<T>([&Result, &a, &b](auto Member)
		{
			if constexpr (IsSaved<decltype(Member)>)
				Result = Result && SerializesEqually(Member.Get(a), Member.Get(b));
		});
		return Result;
	}
	else if constexpr (std::is_same_v<T, U> && (std::is_array_v<T> || requires { requires Meta::IsDescribed<Meta::TRangeValue<T>>; }))
	{
		using TElement = Meta::TRangeValue<T>;
		if constexpr (std::is_array_v<TElement> || Meta::IsDescribed<TElement>)
			return std::equal(std::begin(a), std::end(a), std::begin(b), std::end(b), SerializesEqually<TElement, TElement>);
		else
			return std::equal(std::begin(a), std::end(a), std::begin(b), std::end(b)); // The STL uses memcmp where it gives the same result
	}
	else if constexpr (std::is_same_v<T, U>)
	{
		return Meta::AreValuesEqual(a, b);
	}
	else
	{
		return a == b;
	}
}

}
