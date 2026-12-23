#include "Factory.h"

namespace DEM::Core
{

CFactory& CFactory::Instance()
{
	static CFactory Singleton;
	return Singleton;
}
//---------------------------------------------------------------------

void CFactory::Register(const CRTTI& RTTI, TCreateFunc pCreate, TCreateInplaceFunc pCreateInplace)
{
	const bool IsNew = NameHashToClass.emplace(RTTI.GetNameHash(), CClass{ &RTTI, pCreate, pCreateInplace }).second;
	n_assert2(IsNew, "Class is already registered or its name hash collides with a registered class: {}"_format(RTTI.GetName()));
}
//---------------------------------------------------------------------

const CFactory::CClass* CFactory::FindClass(std::string_view ClassName) const
{
	const CClass* pClass = FindClass(static_cast<uint32_t>(Utils::Hash(ClassName)));
	return (pClass && pClass->pRTTI->GetName() == ClassName) ? pClass : nullptr;
}
//---------------------------------------------------------------------

const CFactory::CClass* CFactory::FindClass(uint32_t ClassNameHash) const
{
	auto It = NameHashToClass.find(ClassNameHash);
	return (It == NameHashToClass.cend()) ? nullptr : &It->second;
}
//---------------------------------------------------------------------

const CRTTI* CFactory::GetRTTI(std::string_view ClassName) const
{
	const CClass* pClass = FindClass(ClassName);
	return pClass ? pClass->pRTTI : nullptr;
}
//---------------------------------------------------------------------

const CRTTI* CFactory::GetRTTI(uint32_t ClassNameHash) const
{
	const CClass* pClass = FindClass(ClassNameHash);
	return pClass ? pClass->pRTTI : nullptr;
}
//---------------------------------------------------------------------

CRTTIBaseClass* CFactory::Create(const CRTTI& RTTI) const
{
	const CClass* pClass = FindClass(RTTI.GetNameHash());
	n_assert_dbg(pClass && pClass->pRTTI == &RTTI);
	return pClass ? pClass->pCreate() : nullptr;
}
//---------------------------------------------------------------------

CRTTIBaseClass* CFactory::Create(const CRTTI& RTTI, void* pMemAddr) const
{
	const CClass* pClass = FindClass(RTTI.GetNameHash());
	n_assert_dbg(pClass && pClass->pRTTI == &RTTI);
	return pClass ? pClass->pCreateInplace(pMemAddr) : nullptr;
}
//---------------------------------------------------------------------

}
