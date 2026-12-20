#include "GameSession.h"
#include <Core/Application.h>

namespace DEM::Game
{

void CGameSession::RegisterScriptAPI(sol::state& State)
{
	//???does index work with polymorphic types?
	//!!!it doesn't, so session API is not very useful, at least FindFeature, becaus it requires us to
	//get RTTI and write switch-case for every derived type, which is stupid.
	State.new_usertype<CGameSession>("CGameSession"
		, sol::meta_function::index, [](CGameSession& Self, sol::stack_object Key) { return sol::object(Self._ScriptFields[Key]); }
		, "FindFeature", sol::overload(
			static_cast<Core::CRTTIBaseClass* (CGameSession::*)(const char*) const>(&CGameSession::FindFeature)
			, static_cast<Core::CRTTIBaseClass* (CGameSession::*)(CStrID) const>(&CGameSession::FindFeature))
		);
}
//---------------------------------------------------------------------

CGameSession::CGameSession(Core::CApplication& App)
	: _App(App)
{
	auto& ScriptState = _App.ScriptState();
	n_assert_dbg(!ScriptState["Session"].valid());

	_ScriptFields = ScriptState.create_table();
	ScriptState["Session"] = this;
}
//---------------------------------------------------------------------

CGameSession::~CGameSession()
{
	// Release Lua objects of the session before collecting garbage
	_FeaturesByName.clear(); //???unregister features from Lua one by one, don't leave dangling pointer even for a moment?
	_Features.clear();

	auto& ScriptState = _App.ScriptState();
	_ScriptFields = sol::nil;
	ScriptState["Session"] = sol::nil;
	ScriptState.collect_garbage();
}
//---------------------------------------------------------------------

}
