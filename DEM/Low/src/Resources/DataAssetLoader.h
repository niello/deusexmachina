#pragma once
#include <Resources/ResourceLoader.h>

// Loads a resource from HRD data, which is read from a file or is inline in another asset, see CInlineAssetCreator

namespace Data
{
	class CParams;
}

namespace Resources
{
typedef Ptr<class CDataAssetLoader> PDataAssetLoader;

class CDataAssetLoader : public CResourceLoader
{
	DEM_RTTI(IResourceCreator);

public:

	explicit CDataAssetLoader(CResourceManager& ResourceManager) : CResourceLoader(ResourceManager) {}

	virtual DEM::Core::PObject CreateResource(CStrID UID) override final;
	virtual DEM::Core::PObject CreateFromParams(const Data::CParams& Params) = 0;
};

}
