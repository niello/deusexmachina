#pragma once
#include <Data/Metadata.h>
#include <Data/FixedOrderMap.h>
#include <Resources/Resource.h>
#include <Scripting/CommandList.h>

// Generic equippable settings. They override implicit equipment rules like 'all weapons can be equipped to hands'.

namespace DEM::RPG
{
class CAppearanceAsset;

struct CEquippableComponent
{
	CStrID                                                 ScriptAssetID;
	std::vector<Resources::CResourceRef<CAppearanceAsset>> AppearanceAssets;
	CFixedOrderMap<CStrID, U32>                            Slots;        // A list of slot types blocked by this entity when equipped, with count for each type
	U32                                                    MaxStack = 1; // Maximum count of these items in the equipment slot
	Game::CCommandList                                     OnEquip;
};

DEM_META_BEGIN(CEquippableComponent)
	DEM_FIELD(Slots)
	DEM_FIELD(MaxStack)
	DEM_FIELD(ScriptAssetID)
	DEM_FIELD(AppearanceAssets, Resources::CPreload{})
	DEM_FIELD(OnEquip)
DEM_META_END

}
