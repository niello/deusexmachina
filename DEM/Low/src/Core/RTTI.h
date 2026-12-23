#pragma once
#include <Data/TypeName.h>
#include <Data/Hash.h>
#include <type_traits>

// Runtime type information of classes derived from CRTTIBaseClass, built at compile time. The name is Meta::TypeName,
// the parent is declared with DEM_RTTI in each class. Access it with RTTIOf<T>.
// Instances are created by CFactory, only for registered classes.

namespace DEM::Core
{

class CRTTI final
{
private:

	std::string_view Name;
	uint32_t         NameHash;
	const CRTTI*     pParent;
	size_t           InstanceSize;
	size_t           InstanceAlignment;

public:

	constexpr CRTTI(std::string_view ClassName, const CRTTI* pParentClass, size_t InstSize, size_t Alignment)
		: Name(ClassName)
		, NameHash(static_cast<uint32_t>(Utils::Hash(ClassName)))
		, pParent(pParentClass)
		, InstanceSize(InstSize)
		, InstanceAlignment(Alignment)
	{
	}

	constexpr std::string_view GetName() const { return Name; }
	constexpr uint32_t         GetNameHash() const { return NameHash; }
	constexpr const CRTTI*     GetParent() const { return pParent; }
	constexpr size_t           GetInstanceSize() const { return InstanceSize; }
	constexpr size_t           GetInstanceAlignment() const { return InstanceAlignment; }

	constexpr bool IsBaseOf(const CRTTI* pRTTI) const
	{
		for (; pRTTI; pRTTI = pRTTI->pParent)
			if (pRTTI == this) return true;
		return false;
	}

	constexpr bool IsDerivedFrom(const CRTTI& Other) const { return Other.IsBaseOf(this); }

	constexpr bool IsDerivedFrom(std::string_view OtherName) const
	{
		for (const CRTTI* pCurr = this; pCurr; pCurr = pCurr->pParent)
			if (pCurr->Name == OtherName) return true;
		return false;
	}

	constexpr bool IsDerivedFrom(uint32_t OtherNameHash) const
	{
		for (const CRTTI* pCurr = this; pCurr; pCurr = pCurr->pParent)
			if (pCurr->NameHash == OtherNameHash) return true;
		return false;
	}

	bool operator ==(const CRTTI& Other) const { return this == &Other; }
};

template<typename T> consteval CRTTI MakeRTTI();

// A variable outside the class, because a class is incomplete in initializers of its own static members
template<typename T> inline constexpr CRTTI RTTIOf = MakeRTTI<T>();

template<typename T>
consteval CRTTI MakeRTTI()
{
	// An inherited GetRTTI is a member of the base class, so this catches classes without their own DEM_RTTI
	static_assert(std::is_same_v<decltype(&T::GetRTTI), const CRTTI* (T::*)() const>, "Class has no RTTI of its own, add DEM_RTTI");

	using TParent = typename T::TRTTIParent;
	static_assert(std::is_void_v<TParent> || std::is_base_of_v<TParent, T>, "DEM_RTTI argument must be a base class");

	const CRTTI* pParent = nullptr;
	if constexpr (!std::is_void_v<TParent>) pParent = &RTTIOf<TParent>;
	return CRTTI(Meta::TypeName<T>(), pParent, sizeof(T), alignof(T));
}
//---------------------------------------------------------------------

}

#define DEM_RTTI(ParentClass) \
public: \
	using TRTTIParent = ParentClass; \
	virtual const DEM::Core::CRTTI* GetRTTI() const override { return &DEM::Core::RTTIOf<std::remove_cvref_t<decltype(*this)>>; } \
private:
