#pragma once
#include <Scene/SceneNode.h>
#include <Data/Metadata.h>
#include <Math/Math.h>

// A vision sensor component is able to detect vision stimuli, i.e. visible objects

namespace DEM::AI
{

struct CVisionSensorComponent
{
	// Calculated from serializable properties
	Scene::PSceneNode Node;
	float             PerfectRadiusSq = 0.f;
	float             MaxRadiusSq = 0.f;
	float             CosHalfPerfectFOV = 1.f;
	float             CosHalfMaxFOV = 1.f;

	float             PerfectRadius = 10.f;
	float             MaxRadius = 30.f;
	float             PerfectFOV = 60.f;
	float             MaxFOV = 120.f;
	std::string       NodePath;
};

DEM_META_BEGIN(CVisionSensorComponent)
	DEM_FIELD(PerfectRadius)
	DEM_FIELD(MaxRadius)
	DEM_FIELD(PerfectFOV)
	DEM_FIELD(MaxFOV)
	DEM_FIELD(NodePath)
DEM_META_END

}
