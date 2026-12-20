#include "Archetype.h"
#include <Scripting/ScriptFragmentCache.h>

namespace DEM::RPG
{

static void LoadFormulaScript(CNumericStatDefinition* pDesc, Scripting::CScriptFragmentCache& ScriptFragments, std::string_view StatName)
{
	if (pDesc && pDesc->FormulaStr)
		pDesc->Formula = ScriptFragments.Compile(std::string("local Sheet = ...; return ") + pDesc->FormulaStr.CStr(), std::string(StatName));
}
//---------------------------------------------------------------------

void CArchetype::OnPostLoad(const Resources::CDataAssetLoaderHRD<DEM::RPG::CArchetype>& Loader)
{
	auto& ScriptFragments = static_cast<const Resources::CArchetypeLoader&>(Loader).GetScriptFragments();

	for (const auto& Field : DEM::Meta::FieldKeys<CArchetype, std::unique_ptr<CNumericStatDefinition>>)
		LoadFormulaScript((this->*Field.Ptr).get(), ScriptFragments, Field.Name);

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
