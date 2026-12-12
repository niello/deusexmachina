#pragma once
#include <System/System.h>
#include <Core/RTTI.h>
#include <new>
#include <unordered_map>

// Creates RTTI-enabled objects by class name, its hash or RTTI. Classes must be registered explicitly, which
// generates their creation functions.

namespace DEM::Core
{
class CRTTIBaseClass;

class CFactory
{
public:

	using TCreateFunc = CRTTIBaseClass* (*)();
	using TCreateInplaceFunc = CRTTIBaseClass* (*)(void* pMemAddr);

protected:

	struct CClass
	{
		const CRTTI*       pRTTI;
		TCreateFunc        pCreate;
		TCreateInplaceFunc pCreateInplace;
	};

	// Keys are already hashes, std::hash would only add latency
	struct CIdentityHash { size_t operator()(uint32_t Key) const noexcept { return Key; } };

	std::unordered_map<uint32_t, CClass, CIdentityHash> NameHashToClass;

	CFactory() = default;
	CFactory(const CFactory&) = delete;
	CFactory(CFactory&&) = delete;
	CFactory& operator =(const CFactory&) = delete;
	CFactory& operator =(CFactory&&) = delete;

	template<typename T> static CRTTIBaseClass* CreateInstance() { return new T(); }
	template<typename T> static CRTTIBaseClass* CreateInstanceInplace(void* pMemAddr) { return new (pMemAddr) T(); }

	const CClass* FindClass(std::string_view ClassName) const;
	const CClass* FindClass(uint32_t ClassNameHash) const;

	template<class T> static T* CreateAs(const CClass* pClass)
	{
		return (pClass && pClass->pRTTI->IsDerivedFrom(RTTIOf<T>)) ? static_cast<T*>(pClass->pCreate()) : nullptr;
	}

public:

	static CFactory& Instance();

	template<typename... T>
	void            Register()
	{
		(Register(RTTIOf<T>, &CreateInstance<T>, &CreateInstanceInplace<T>), ...);
	}
	void            Register(const CRTTI& RTTI, TCreateFunc pCreate, TCreateInplaceFunc pCreateInplace);
	const CRTTI*    GetRTTI(std::string_view ClassName) const;
	const CRTTI*    GetRTTI(uint32_t ClassNameHash) const;
	CRTTIBaseClass* Create(const CRTTI& RTTI) const;
	CRTTIBaseClass* Create(const CRTTI& RTTI, void* pMemAddr) const;

	template<class T> T* Create(std::string_view ClassName) const
	{
		T* pObj = CreateAs<T>(FindClass(ClassName));
		n_assert2_dbg(pObj, "No factory type or not a subclass: {}"_format(ClassName));
		return pObj;
	}

	template<class T> T* Create(uint32_t ClassNameHash) const
	{
		T* pObj = CreateAs<T>(FindClass(ClassNameHash));
		n_assert2_dbg(pObj, "No factory type or not a subclass: {:08X}"_format(ClassNameHash));
		return pObj;
	}
};

}
