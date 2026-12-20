#pragma once
#include <Resources/Resource.h>
#include <Game/ECS/Entity.h>
#include <Data/Metadata.h>

// Allows an item to serve as a lockpick

namespace DEM::Scripting
{
	class CScriptAsset;
}

namespace DEM::RPG
{

class CItemList;

struct CGeneratedComponent {}; // TODO: can move to a separate header, "generated" flag is pretty universal, can be reused e.g. with enemies

struct CVendorComponent
{
	Game::HEntity                                    ContainerID;
	Resources::CResourceRef<CItemList>               ItemGeneratorAsset;
	Resources::CResourceRef<CItemList>               CurrencyListAsset;
	Resources::CResourceRef<Scripting::CScriptAsset> Script;
	U32                                              RegenerationPeriod = 0;
	U32                                              LastGenerationTimestamp = 0;
	U32                                              Money = 0;
	U32                                              MinGeneratedMoney = 0;
	U32                                              MaxGeneratedMoney = 0;
	std::optional<float>                             BuyFromVendorCoeff;
	std::optional<float>                             SellToVendorCoeff;
};

DEM_META_BEGIN(CVendorComponent)
	DEM_FIELD(ContainerID)
	DEM_FIELD(ItemGeneratorAsset, Resources::CPreload{})
	DEM_FIELD(CurrencyListAsset, Resources::CPreload{})
	DEM_FIELD(Script)
	DEM_FIELD(RegenerationPeriod)
	DEM_FIELD(LastGenerationTimestamp)
	DEM_FIELD(Money)
	DEM_FIELD(MinGeneratedMoney)
	DEM_FIELD(MaxGeneratedMoney)
	DEM_FIELD(BuyFromVendorCoeff)
	DEM_FIELD(SellToVendorCoeff)
DEM_META_END

}
