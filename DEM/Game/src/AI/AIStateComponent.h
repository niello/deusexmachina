#pragma once
#include <AI/Perception/Perception.h>
#include <AI/Blackboard.h>
#include <Data/Metadata.h>

// Character AI state

namespace DEM::AI
{

struct CAIStateComponent
{
	CBlackboard                  Blackboard;
	std::vector<CSensedStimulus> NewStimuli;
	std::vector<CSensedStimulus> Facts;
	size_t                       FactWithSourceCount = 0;
};

DEM_META_BEGIN(CAIStateComponent)
DEM_META_END

}
