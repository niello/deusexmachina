#pragma once
#include <Animation/Skeleton.h>
#include <Animation/AnimationController.h>
#include <Data/Metadata.h>

// Animation component plays a single animation clip on the entity scene hierarchy

namespace DEM::Game
{

struct CAnimationComponent
{
	Anim::CSkeleton            Output;
	Anim::CAnimationController Controller;

	CStrID  ClipID;
	std::string RelTargetPath; // FIXME: use std::string, CData must use it too then
	float   Speed = 1.f;
	float   CurrTime = 0.f;
	bool    Looped = false;
	bool    Play = true;
};

DEM_META_BEGIN(CAnimationComponent)
	DEM_FIELD(ClipID)
	DEM_FIELD(RelTargetPath)
	DEM_FIELD(Speed)
	DEM_FIELD(CurrTime)
	DEM_FIELD(Looped)
	DEM_FIELD(Play)
DEM_META_END

}
