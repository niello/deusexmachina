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
	Resources::CResourceRef<Flow::CFlowAsset> Asset;
};

DEM_META_BEGIN(CTalkingComponent)
	DEM_FIELD(Asset)
DEM_META_END

}
