#pragma once
#include <Data/Metadata.h>
#include <StdDEM.h>

// Common item properties

namespace DEM::RPG
{

struct CItemComponent
{
	CStrID      WorldModelID;
	CStrID      WorldPhysicsID;
	CStrID      UIIcon;
	std::string UIName;
	float       Weight = 0.f;
	float       Volume = 0.f;
	U32         Price = 0;
	bool        AlwaysShowCount = false;
};

DEM_META_BEGIN(CItemComponent)
	DEM_FIELD(WorldModelID)
	DEM_FIELD(WorldPhysicsID)
	DEM_FIELD(UIIcon)
	DEM_FIELD(UIName)
	DEM_FIELD(Weight)
	DEM_FIELD(Volume)
	DEM_FIELD(Price)
	DEM_FIELD(AlwaysShowCount)
DEM_META_END

struct CCurrencyComponent {}; // A simple flag component for currencies (items with an always stable price)

}
