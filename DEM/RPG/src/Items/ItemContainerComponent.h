#pragma once
#include <Data/Metadata.h>

// Makes an entity able to contain items

namespace DEM::RPG
{

struct CItemContainerComponent
{
	std::vector<Game::HEntity> Items;
	float                      MaxVolume = -1.f;
	bool                       Temporary = false; // Destroy entity when becomes empty
};

DEM_META_BEGIN(CItemContainerComponent)
	DEM_FIELD(Items)
	DEM_FIELD(MaxVolume)
	DEM_FIELD(Temporary)
DEM_META_END

}
