#pragma once
#include <Resources/Resource.h>
#include <Data/Metadata.h>

// Enables talking with this entity

namespace DEM::RPG
{

struct CTalkingComponent
{
	Resources::PResource Asset; // CFlowAsset
};

DEM_META_BEGIN(CTalkingComponent)
	DEM_FIELD(Asset)
DEM_META_END

}
