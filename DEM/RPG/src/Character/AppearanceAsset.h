#pragma once
#include <Core/Object.h>
#include <Data/Metadata.h>
#include <Data/Params.h>
#include <Resources/Resource.h>

// Stores settings for building a character appearance from parts

namespace Scene
{
	class CSceneNode;
}

namespace DEM::RPG
{

class CAppearanceAsset : public DEM::Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

public:

	struct CVisualPartVariant
	{
		Resources::PResource Asset;
		Data::PParams        Conditions;
	};

	struct CVisualPart
	{
		std::vector<CStrID>             BodyParts;
		std::vector<CVisualPartVariant> Variants;
		std::optional<std::string>      RootBonePath;
	};

	std::vector<CVisualPart> Visuals;
};

using PAppearanceAsset = Ptr<CAppearanceAsset>;

DEM_META_BEGIN(CAppearanceAsset::CVisualPartVariant)
	DEM_FIELD(Asset, Resources::CResourceType<Scene::CSceneNode>{})
	DEM_FIELD(Conditions)
DEM_META_END

DEM_META_BEGIN(CAppearanceAsset::CVisualPart)
	DEM_FIELD(BodyParts)
	DEM_FIELD(Variants)
	DEM_FIELD(RootBonePath)
DEM_META_END

DEM_META_BEGIN(CAppearanceAsset)
	DEM_FIELD(Visuals)
DEM_META_END

}
