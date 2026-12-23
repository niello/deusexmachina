#include "Archetype.h"
#include <Scripting/ScriptFragmentCache.h>

namespace DEM::RPG
{
static const CStrID sidFormulaArgs("Sheet");

static void LoadFormulaScript(CNumericStatDefinition* pDesc, Scripting::CScriptFragmentCache& ScriptFragments)
{
	if (pDesc && pDesc->FormulaStr)
		pDesc->Formula = ScriptFragments.Get(pDesc->FormulaStr, sidFormulaArgs);
}
//---------------------------------------------------------------------

void CArchetype::OnPostLoad(const Resources::CDataAssetLoaderHRD<DEM::RPG::CArchetype>& Loader)
{
	auto& ScriptFragments = static_cast<const Resources::CArchetypeLoader&>(Loader).GetScriptFragments();

	for (const auto& Field : DEM::Meta::FieldKeys<CArchetype, std::unique_ptr<CNumericStatDefinition>>)
		LoadFormulaScript((this->*Field.Ptr).get(), ScriptFragments);

	// TODO:
	// maybe cache fallback pointers from base, i.e. parent archetype (need Ptr instead of unique_ptr then)
}
//---------------------------------------------------------------------

}

namespace Resources
{

CArchetypeLoader::CArchetypeLoader(Resources::CResourceManager& ResourceManager, DEM::Scripting::CScriptFragmentCache& ScriptFragments)
	: CDataAssetLoaderHRD(ResourceManager)
	, _ScriptFragments(ScriptFragments)
{
}
//---------------------------------------------------------------------

CArchetypeLoader::~CArchetypeLoader() = default;
//---------------------------------------------------------------------

}
