#pragma once
#include <Resources/Resource.h>
#include <Resources/ResourceManager.h>
#include <Data/Metadata.h>
#include <ranges>

// Deserialization has no resource manager. This pass registers resources referenced with CResourceRef and sets loaders
// of inline assets, also in nested described values, containers, optionals and unique_ptrs, and loads ones with CPreload.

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
	if constexpr (IsResourceRef<T>)
	{
		return true;
	}
	else if constexpr (DEM::Meta::contains_type<T, TVisited...>())
	{
		return false;
	}
	else if constexpr (DEM::Meta::IsDescribed<T>)
	{
		bool Result = false;
		DEM::Meta::ForEachMember<T>([&Result](auto Member)
		{
			if constexpr (Member.IsField)
				Result = Result || ContainsResources<DEM::Meta::TMemberValue<decltype(Member)>, T, TVisited...>();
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
		using TMemberValue = DEM::Meta::TMemberValue<decltype(Member)>;
		constexpr bool Preload = !!Member.template FindAttr<CPreload>();
		static_assert(!Preload || HasResources<TMemberValue>, "CPreload attribute must be on a field of resource references");

		if constexpr (!HasResources<TMemberValue>) return;
		else if constexpr (!Member.IsField) static_assert(Member.IsField, "Resource references can be resolved only in fields");
		else
		{
			Detail::ForEachStored(Member.Ref(Object), [&ResMgr]<typename TValue>(TValue& Value)
			{
				if constexpr (IsResourceRef<TValue>)
				{
					using TResource = typename TValue::TResource;
					if (auto* pInline = Value.GetInlineCreator())
					{
						// Inline params are in the same form as an HRD file contents
						if (auto Loader = ResMgr.GetDefaultCreatorFor<TResource>("hrd"))
							pInline->SetLoader(std::move(Loader));
						else
							Value = {};
					}
					else
					{
						PResource Resource = Value.GetResource();
						ResMgr.RegisterResource<TResource>(Resource);
						Value = TValue(std::move(Resource));
					}
					if constexpr (Preload) Value.ValidateObject();
				}
				else if constexpr (DEM::Meta::IsDescribed<TValue>)
				{
					static_assert(!Preload, "CPreload attribute must be on a field of resource references, not of described values with them");
					ResolveResources(Value, ResMgr);
				}
			});
		}
	});
}

}
