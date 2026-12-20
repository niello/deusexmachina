#include "ScriptAssetLoader.h"
#include <Scripting/ScriptAsset.h>
#include <Resources/ResourceManager.h>
#include <IO/Stream.h>
#include <Data/Buffer.h>

namespace Resources
{

CScriptAssetLoader::CScriptAssetLoader(CResourceManager& ResourceManager, sol::state& ScriptState)
	: CResourceLoader(ResourceManager)
	, _ScriptState(ScriptState)
{
}
//---------------------------------------------------------------------

const DEM::Core::CRTTI& CScriptAssetLoader::GetResultType() const
{
	return DEM::Core::RTTIOf<DEM::Scripting::CScriptAsset>;
}
//---------------------------------------------------------------------

DEM::Core::PObject CScriptAssetLoader::CreateResource(CStrID UID)
{
	const char* pOutSubId;
	Data::PBuffer Buffer;
	{
		IO::PStream Stream = _ResMgr.CreateResourceStream(UID.CStr(), pOutSubId, IO::SAP_SEQUENTIAL);
		if (!Stream || !Stream->IsOpened()) return nullptr;
		Buffer = Stream->ReadAll();
	}
	if (!Buffer) return nullptr;

	sol::environment Env(_ScriptState, sol::create, _ScriptState.globals());
	const std::string_view Source(static_cast<const char*>(Buffer->GetConstPtr()), Buffer->GetSize());
	auto Result = _ScriptState.script(Source, Env, std::string(UID.CStr()), sol::load_mode::any);
	if (!Result.valid())
	{
		::Sys::Error(Result.get<sol::error>().what());
		return nullptr;
	}

	return n_new(DEM::Scripting::CScriptAsset(std::move(Env)));
}
//---------------------------------------------------------------------

}
