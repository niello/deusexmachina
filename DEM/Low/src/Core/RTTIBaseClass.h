#pragma once
#include <Core/RTTI.h>

// Base class for all RTTI-capable classes. Implements RTTI root and all necessary methods for type checking.

namespace DEM::Core
{

class CRTTIBaseClass
{
public:

	using TRTTIParent = void;

	virtual ~CRTTIBaseClass() = default;

	virtual const CRTTI* GetRTTI() const { return &RTTIOf<CRTTIBaseClass>; }

	template<typename T>
	bool               IsExactly() const { return IsExactly(RTTIOf<std::remove_cv_t<T>>); }
	template<typename... T>
	bool               IsAnyOfExactly() const { return (IsExactly<T>() || ...); }
	bool               IsExactly(const CRTTI& RTTI) const { return GetRTTI() == &RTTI; }
	bool               IsExactly(std::string_view Name) const { return GetRTTI()->GetName() == Name; }
	bool               IsExactly(uint32_t NameHash) const { return GetRTTI()->GetNameHash() == NameHash; }
	template<typename T>
	bool               IsA() const { return IsA(RTTIOf<std::remove_cv_t<T>>); }
	template<typename... T>
	bool               IsAnyOf() const { return (IsA<T>() || ...); }
	bool               IsA(const CRTTI& RTTI) const { return GetRTTI()->IsDerivedFrom(RTTI); }
	bool               IsA(std::string_view Name) const { return GetRTTI()->IsDerivedFrom(Name); }
	bool               IsA(uint32_t NameHash) const { return GetRTTI()->IsDerivedFrom(NameHash); }
	template<typename T>
	T*                 As() { return IsA<T>() ? static_cast<T*>(this) : nullptr; }
	template<typename T>
	const T*           As() const { return IsA<T>() ? static_cast<const T*>(this) : nullptr; }
	std::string_view   GetClassName() const { return GetRTTI()->GetName(); }
	uint32_t           GetClassNameHash() const { return GetRTTI()->GetNameHash(); }
};

}
