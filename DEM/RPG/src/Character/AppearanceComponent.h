#pragma once
#include <Data/Metadata.h>
#include <Data/Ptr.h>
#include <Resources/Resource.h>

// Character or creature appearance data for building a visual model

namespace Scene
{
	typedef Ptr<class CSceneNode> PSceneNode;
}

namespace DEM::RPG
{
class CAppearanceAsset;

struct CAppearanceComponent
{
	struct CLookPart
	{
		Scene::PSceneNode Node;
		Game::HEntity     SourceEntityID;
	};

	using CLookMap = std::map<std::pair<Resources::PResource, std::string>, CLookPart>;

	Data::PParams                                          Params; // FIXME: must not be shared!!!
	std::vector<Resources::CResourceRef<CAppearanceAsset>> AppearanceAssets;
	CLookMap                                               CurrentLook; // Not serialized
	std::set<Game::HEntity>                                CurrentAttachments; // Not serialized
};

DEM_META_BEGIN(CAppearanceComponent)
	DEM_FIELD(Params)
	DEM_FIELD(AppearanceAssets, Resources::CPreload{})
DEM_META_END

}
