#pragma once
#include <Resources/Resource.h>
#include <Data/Metadata.h>

// Enables talking with this entity

namespace DEM::Flow
{
	class CFlowAsset;
}

namespace DEM::RPG
{

struct CTalkingComponent
{
	Resources::PResource Asset;
};

DEM_META_BEGIN(CTalkingComponent)
	DEM_FIELD(Asset, Resources::CResourceType<Flow::CFlowAsset>{})
DEM_META_END

}
