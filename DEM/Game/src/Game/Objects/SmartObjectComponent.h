#pragma once
#include <Game/Interaction/Zone.h>
#include <Resources/Resource.h>
#include <Animation/Timeline/TimelinePlayer.h>
#include <Animation/Timeline/TimelineTrack.h> // For inlined destructor CSmartObjectComponent -> CTimelinePlayer
#include <Events/Signal.h>
#include <Data/Metadata.h>
#include <Scripting/SolGame.h>

// Smart object instance that can switch between different states and offer available interactions

namespace DEM::Game
{
class CSmartObject;

struct CSmartObjectComponent
{
	DEM::Anim::CTimelinePlayer            Player;

	Resources::CResourceRef<CSmartObject> Asset;
	CFixedArray<CZone>                    Zones; // Per-entity interaction zones

	CStrID                                CurrState;
	CStrID                                NextState;
	CStrID                                RequestedState;
	bool                                  Force = false; // Force-set requested state immediately?

	sol::function                         UpdateScript; // Cache for faster per-frame access

	// Args are: our entity, state before, state after
	Events::CSignal<void(HEntity, CStrID, CStrID)> OnTransitionStart;
	Events::CSignal<void(HEntity, CStrID, CStrID)> OnTransitionCancel;
	Events::CSignal<void(HEntity, CStrID, CStrID)> OnStateChanged;

	//???transition progress / current state timer (one multipurpose time float)? or inside timeline player?
	//!!!NB: if time is in TL in player, must save/return prev time, not curr, or some TL part may be skipped on game reload!

	//CStrID GetAssetID() const { return Asset ? Asset->GetUID() : CStrID::Empty; }

	// get current time - from player (transition time / full time in state since enter)
	// get duration - transition duration / one state loop duration
};

DEM_META_BEGIN(CSmartObjectComponent)
	DEM_FIELD(Asset)
	DEM_FIELD(Zones)
	DEM_FIELD(CurrState)
DEM_META_END

}
