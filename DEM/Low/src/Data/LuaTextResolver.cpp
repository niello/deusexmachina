#include "LuaTextResolver.h"
#include <Scripting/ScriptFragmentCache.h>
#include <Scripting/SolLow.h>

namespace /*DEM::*/Data
{
static const CStrID sidTokenArgs("Vars");

bool CLuaTextResolver::ResolveToken(std::string_view In, CStringAppender Out)
{
	auto Result = _Fragments.Get(CStrID(In.substr(1, In.size() - 2)), sidTokenArgs)(_Vars);
	if (!Result.valid()) return false;

	const auto Type = Result.get_type();
	if (Type == sol::type::none || Type == sol::type::nil) return false;

	sol::state_view State(_Vars.lua_state());
	DEM::Scripting::ObjectToString(Result.get<sol::object>(), State, [&Out](std::string_view Str) { Out.Append(Str); });
	return true;
}
//---------------------------------------------------------------------

}
