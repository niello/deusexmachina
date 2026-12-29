#include "ScriptCondition.h"
#include <Events/Connection.h>

namespace DEM::Game
{

CScriptCondition::CScriptCondition(sol::table ScriptAsset)
	: _FnEvaluate(ScriptAsset.get<sol::function>("Evaluate"))
	, _FnGetText(ScriptAsset.get<sol::function>("GetText"))
	, _FnSubscribeRelevantEvents(ScriptAsset.get<sol::function>("SubscribeRelevantEvents"))
{
}
//---------------------------------------------------------------------

bool CScriptCondition::Evaluate(const CConditionContext& Ctx) const
{
	return Scripting::LuaCall(_FnEvaluate, Ctx.Condition.Params, Ctx.pVars);
}
//---------------------------------------------------------------------

void CScriptCondition::GetText(std::string& Out, const CConditionContext& Ctx) const
{
	Out.append(Scripting::LuaCall<std::string>(_FnGetText, Ctx.Condition.Params, Ctx.pVars));
}
//---------------------------------------------------------------------

bool CScriptCondition::SubscribeRelevantEvents(std::vector<Events::CConnection>& OutSubs, const CConditionContext& Ctx, const FEventCallback& Callback) const
{
	if (!Callback) return false;

	const auto PrevSubCount = OutSubs.size();

	Scripting::LuaCall<void>(_FnSubscribeRelevantEvents, OutSubs, Ctx.Condition.Params, Ctx.pVars, [Callback](sol::stack_object Arg)
	{
		if (Arg.is<sol::nil_t>())
		{
			std::unique_ptr<CGameVarStorage> NoVars;
			Callback(NoVars);
		}
		else if (Arg.is<std::unique_ptr<CGameVarStorage>>())
		{
			Callback(Arg.as<std::unique_ptr<CGameVarStorage>&>());
		}
		else
		{
			::Sys::Error("SubscribeRelevantEvents Lua callback must be called with no arg, nil or a result of CGameVarStorage.new_unique()");
		}
	});

	// A script may find nothing to subscribe to, e.g. when an entity has no required component
	return OutSubs.size() > PrevSubCount;
}
//---------------------------------------------------------------------

}
