#pragma once
#include <Resources/ResourceLoader.h>

// Loads a Lua script from the source or binary file

namespace sol
{
	class state;
}

namespace Resources
{

class CScriptAssetLoader: public CResourceLoader
{
protected:

	sol::state& _ScriptState;

public:

	CScriptAssetLoader(CResourceManager& ResourceManager, sol::state& ScriptState);

	virtual const DEM::Core::CRTTI& GetResultType() const override;
	virtual DEM::Core::PObject      CreateResource(CStrID UID) override;
};

typedef Ptr<CScriptAssetLoader> PScriptAssetLoaderLoader;

}
