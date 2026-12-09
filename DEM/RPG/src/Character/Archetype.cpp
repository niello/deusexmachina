#include "Archetype.h"
#include <Game/GameSession.h>

namespace DEM::RPG
{

static void LoadFormulaScript(CNumericStatDefinition* pDesc, sol::state& ScriptState, std::string_view StatName)
{
	if (pDesc && !pDesc->FormulaStr.empty())
	{
		// TODO: load() loads the chunk as a function but can't pass named arguments there (except by "x = ..."). What is the best way?
		auto Result = ScriptState.script("return function(Sheet) return {} end"_format(pDesc->FormulaStr));
		if (Result.valid())
			pDesc->Formula = Result;
		else
			::Sys::Error("CArchetype::OnPostLoad() > error loading stat '{}', formula '{}': {}"_format(StatName, pDesc->FormulaStr, Result.get<sol::error>().what()));
	}
}
//---------------------------------------------------------------------

void CArchetype::OnPostLoad(const Resources::CDataAssetLoaderHRD<DEM::RPG::CArchetype>& Loader)
{
	Loader.GetResourceManager().RegisterResource<CArchetype>(BaseArchetype);
	if (BaseArchetype) BaseArchetype->ValidateObject<CArchetype>();

	auto* pSession = static_cast<const Resources::CArchetypeLoader&>(Loader).GetSession();
	auto& ScriptState = pSession->GetScriptState();

	for (const auto& Field : DEM::Meta::FieldKeys<CArchetype, std::unique_ptr<CNumericStatDefinition>>)
		LoadFormulaScript((this->*Field.Ptr).get(), ScriptState, Field.Name);

	// TODO:
	// maybe cache fallback pointers from base, i.e. parent archetype (need Ptr instead of unique_ptr then)
}
//---------------------------------------------------------------------

}

namespace Resources
{

CArchetypeLoader::CArchetypeLoader(Resources::CResourceManager& ResourceManager, DEM::Game::CGameSession& Session)
	: CDataAssetLoaderHRD(ResourceManager)
	, _Session(&Session)
{
}
//---------------------------------------------------------------------

CArchetypeLoader::~CArchetypeLoader() = default;
//---------------------------------------------------------------------

}
