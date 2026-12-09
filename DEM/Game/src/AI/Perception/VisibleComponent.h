#pragma once
#include <Data/Metadata.h>

// This component makes an entity visible to CVisionSensor

namespace DEM::AI
{

struct CVisibleComponent
{
	float Visibility = 1.f;
	// TODO: move to RPG and store last detection check time and value here?
};

DEM_META_BEGIN(CVisibleComponent)
	DEM_FIELD(Visibility)
DEM_META_END

}
