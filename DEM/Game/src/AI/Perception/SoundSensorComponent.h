#pragma once
#include <Data/Metadata.h>

// A sensor that registers sound stimuli

namespace DEM::AI
{

struct CSoundSensorComponent
{
	float IntensityThreshold = 0.f;
	// node path & radius? or use collision shape of the host?
};

DEM_META_BEGIN(CSoundSensorComponent)
	DEM_FIELD(IntensityThreshold)
DEM_META_END

}
