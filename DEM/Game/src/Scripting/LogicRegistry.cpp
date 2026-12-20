#include "LogicRegistry.h"
#include <Game/GameSession.h>
#include <Scripting/ScriptCondition.h>
#include <Scripting/ScriptAsset.h>
#include <Core/Application.h>
#include <Resources/Resource.h>
#include <Resources/ResourceManager.h>

namespace DEM::Game
{

static const Scripting::CScriptAsset* LoadScriptAsset(Resources::CResourceManager& ResMgr, CStrID ID)
{
	const auto Resource = ResMgr.RegisterResource<Scripting::CScriptAsset>(ID.CStr());
	return Resource ? Resource->ValidateObject<Scripting::CScriptAsset>() : nullptr;
}
//---------------------------------------------------------------------

CLogicRegistry::CLogicRegistry(Game::CGameSession& Owner)
	: _Session(Owner)
{
	// Register standard condition implementations
	RegisterCondition<CFalseCondition>(CFalseCondition::Type);
	RegisterCondition<CAndCondition>(CAndCondition::Type);
	RegisterCondition<COrCondition>(COrCondition::Type);
	RegisterCondition<CNotCondition>(CNotCondition::Type);
	RegisterCondition<CVarCmpConstCondition>(CVarCmpConstCondition::Type);
	RegisterCondition<CVarCmpVarCondition>(CVarCmpVarCondition::Type);
	RegisterCondition<CLuaStringCondition>(CLuaStringCondition::Type);
}
//---------------------------------------------------------------------

CLogicRegistry::~CLogicRegistry() = default;
//---------------------------------------------------------------------

CScriptCondition* CLogicRegistry::RegisterScriptedCondition(CStrID Type, CStrID ScriptAssetID)
{
	if (const auto* pScript = LoadScriptAsset(_Session.GetApp().ResourceManager(), ScriptAssetID))
	{
		auto It = _Conditions.insert_or_assign(Type, std::make_unique<CScriptCondition>(pScript->GetTable())).first;
		return static_cast<CScriptCondition*>(It->second.get());
	}

	return nullptr;
}
//---------------------------------------------------------------------

const CCommand& CLogicRegistry::RegisterScriptedCommand(CStrID Type, CStrID ScriptAssetID)
{
	if (const auto* pScript = LoadScriptAsset(_Session.GetApp().ResourceManager(), ScriptAssetID))
	{
		if (auto FnExecute = pScript->GetTable().get<sol::function>("Execute"))
		{
			auto [It, Inserted] = _Commands.insert_or_assign(Type,
				[FnExecute](CGameSession& Session, const Data::CParams* pParams, CGameVarStorage* pVars)
			{
				const auto Result = FnExecute(pParams, pVars);
				if (!Result.valid())
				{
					::Sys::Error(Result.get<sol::error>().what());
					return false;
				}

				//???SOL: why nil can't be negated? https://www.lua.org/pil/3.3.html
				const auto Type = Result.get_type();
				return (Type == sol::type::userdata) || (Type != sol::type::none && Type != sol::type::nil && Result);
			});
			return It->second;
		}
	}

	return NopCommand;
}
//---------------------------------------------------------------------

}
