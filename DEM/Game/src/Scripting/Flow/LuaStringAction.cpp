#include "LuaStringAction.h"
#include <Game/GameSession.h>
#include <Scripting/ScriptFragmentCache.h>
#include <Core/Application.h>
#include <Scripting/Flow/FlowAsset.h>

namespace DEM::Flow
{

static const CStrID sidCode("Code");
static const CStrID sidCodeArgs("Vars");

void CLuaStringAction::Update(Flow::CUpdateContext& Ctx)
{
	if (const auto Code = Scripting::GetLuaCode(_pPrototype->Params->FindValue(sidCode)))
	{
		auto Result = Ctx.pSession->GetApp().ScriptFragments().Get(Code, sidCodeArgs, Scripting::ELuaFragmentKind::Statements)(&_pPlayer->GetVars());
		if (!Result.valid())
			return Throw(Ctx, Result.get<sol::error>().what(), false);
	}

	Goto(Ctx, GetFirstValidLink(*Ctx.pSession, _pPlayer->GetVars()));
}
//---------------------------------------------------------------------

}
