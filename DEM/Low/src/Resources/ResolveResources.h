#pragma once
#include <Resources/Resource.h>
#include <Resources/ResourceManager.h>
#include <Data/Metadata.h>
#include <ranges>

// Deserialization reads only resource IDs. This pass registers them in the resource manager with types from
// CResourceType<T> attributes, also in nested described values, containers, optionals and unique_ptrs.

namespace Resources
{

namespace Detail
{

// Ptr is not followed, because its target is shared, and its owner resolves it
template<typename T> concept IsOwningNullable = DEM::Meta::IsUniquePtr<T> || DEM::Meta::IsOptional<T>;

// TVisited stop the search in a type containing itself, e.g. in a vector
template<typename T, typename... TVisited>
consteval bool ContainsResources()
{
	if constexpr (DEM::Meta::contains_type<T, TVisited...>())
	{
		return false;
	}
	else if constexpr (DEM::Meta::IsDescribed<T>)
	{
		bool Result = false;
		DEM::Meta::ForEachMember<T>([&Result](auto Member)
		{
			if constexpr (Member.IsField)
				Result = Result || Member.template FindAttr<CResourceTypeTag>() || ContainsResources<DEM::Meta::TMemberValue<decltype(Member)>, T, TVisited...>();
		});
		return Result;
	}
	else if constexpr (DEM::Meta::IsMap<T>)
		return ContainsResources<typename T::mapped_type, TVisited...>();
	else if constexpr (std::ranges::range<T>)
		return ContainsResources<std::ranges::range_value_t<T>, TVisited...>();
	else if constexpr (IsOwningNullable<T>)
		return ContainsResources<DEM::Meta::TPointee<T>, TVisited...>();
	else
		return false;
}

// Calls Fn for values stored in containers, optionals and unique_ptrs, or for the value itself
template<typename T, typename F>
void ForEachStored(T& Value, F&& Fn)
{
	if constexpr (DEM::Meta::IsMap<T>)
	{
		for (auto& [Key, Mapped] : Value)
			ForEachStored(Mapped, Fn);
	}
	else if constexpr (std::ranges::range<T>)
	{
		for (auto& Element : Value)
			ForEachStored(Element, Fn);
	}
	else if constexpr (IsOwningNullable<T>)
	{
		if (Value) ForEachStored(*Value, Fn);
	}
	else
	{
		Fn(Value);
	}
}

}

template<typename T>
constexpr bool HasResources = Detail::ContainsResources<T>();

template<typename T>
void ResolveResources(T& Object, CResourceManager& ResMgr)
{
	DEM::Meta::ForEachMember<T>([&Object, &ResMgr](auto Member)
	{
		constexpr auto* pAttr = Member.template FindAttr<CResourceTypeTag>();
		if constexpr (!Member.IsField)
		{
			static_assert(pAttr == nullptr, "CResourceType attribute must be on a field");
		}
		else if constexpr (pAttr != nullptr)
		{
			using TResource = typename std::remove_cvref_t<decltype(*pAttr)>::TResource;
			constexpr bool Preload = pAttr->Preload;
			Detail::ForEachStored(Member.Ref(Object), [&ResMgr]<typename TValue>(TValue& Value)
			{
				static_assert(std::is_same_v<TValue, PResource>, "CResourceType attribute must be on a PResource field or a container of them");
				ResMgr.RegisterResource<TResource>(Value);
				if constexpr (Preload)
					if (Value) Value->template ValidateObject<TResource>();
			});
		}
		else if constexpr (HasResources<DEM::Meta::TMemberValue<decltype(Member)>>)
		{
			Detail::ForEachStored(Member.Ref(Object), [&ResMgr]<typename TValue>(TValue& Value)
			{
				if constexpr (DEM::Meta::IsDescribed<TValue>) ResolveResources(Value, ResMgr);
			});
		}
	});
}

}
