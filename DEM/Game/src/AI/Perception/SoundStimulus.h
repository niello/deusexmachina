#pragma once
#include <Game/ECS/Entity.h>
#include <Data/Metadata.h>

// Character AI state

namespace DEM::AI
{

struct CSoundStimulus
{
	Game::HEntity EntityID;
	vector3       Position;
	float         Intensity = 1.f;
	// types (tags)
};

DEM_META_BEGIN(CSoundStimulus)
DEM_META_END

}
