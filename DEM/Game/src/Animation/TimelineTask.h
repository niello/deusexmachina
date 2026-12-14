#pragma once
#include <Resources/Resource.h>
#include <Game/ECS/Entity.h>
#include <Data/Params.h>
#include <Data/Metadata.h>

// Timeline task is a description enough for the timeline player to play
// a timeline asset and to output results into appropriate receivers

namespace DEM::Game
{
	class CGameWorld;
}

namespace DEM::Anim
{
class CTimelinePlayer;
class CTimelineTrack;

struct CTimelineTask
{
	Resources::CResourceRef<CTimelineTrack> Timeline;
	Data::PParams                           Outputs;
	float                                   Speed = 1.f;
	float                                   StartTime = 0.f;
	float                                   EndTime = 1.f; //???use absolute or relative time here?
	U32                                     LoopCount = 0;
};

DEM_META_BEGIN(CTimelineTask)
	DEM_FIELD(Timeline, Resources::CPreload{})
	DEM_FIELD(Outputs)
	DEM_FIELD(Speed)
	DEM_FIELD(StartTime)
	DEM_FIELD(EndTime)
	DEM_FIELD(LoopCount)
DEM_META_END

bool LoadTimelineTaskIntoPlayer(CTimelinePlayer& Player, Game::CGameWorld& World, Game::HEntity Owner, const CTimelineTask& Task, const CTimelineTask* pPrevTask = nullptr);

}
