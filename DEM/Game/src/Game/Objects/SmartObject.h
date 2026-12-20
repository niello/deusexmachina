#pragma once
#include <Animation/TimelineTask.h>
#include <Game/Interaction/Zone.h>
#include <Data/Metadata.h>
#include <sol/forward.hpp>
#include <vector>
#include <map>

// Smart object asset describes a set of states, transitions between them,
// and interactions available over the object under different conditions.
// This asset is stateless, state is stored in CSmartObjectComponent.

// NB: vectors are sorted by ID where possible

//!!!FIXME: separate smart object and FSM?!

namespace DEM::Scripting
{
	class CScriptAsset;
}

namespace DEM::Game
{
using PSmartObject = Ptr<class CSmartObject>;
class CGameSession;

enum class ETransitionInterruptionMode : U8
{
	ResetToStart, // Current transition is aborted back to the outgoing state, then new transition starts
	RewindToEnd,  // Current transition is played to finish instantly, then new transition starts
	Proportional, // Current transition progress % is carried to the new transition, inverted if it is inverse of the current one
	Forbid,       // Current transition is kept, request is discarded
	Force,        // Cancel current transition and force-set requested state
	Wait          // Wait for current transition to end and then start requested one
};

struct CSmartObjectTransitionInfo
{
	CStrID                      TargetStateID;
	Anim::CTimelineTask         TimelineTask;
	ETransitionInterruptionMode InterruptionMode = ETransitionInterruptionMode::ResetToStart;
};

DEM_META_BEGIN(CSmartObjectTransitionInfo)
	DEM_FIELD(TargetStateID)
	DEM_FIELD(TimelineTask)
	DEM_FIELD(InterruptionMode)
DEM_META_END

struct CSmartObjectStateInfo
{
	CStrID              ID;
	Anim::CTimelineTask TimelineTask;

	// state logic object ptr (optional)

	std::vector<CSmartObjectTransitionInfo> Transitions;
};

DEM_META_BEGIN(CSmartObjectStateInfo)
	DEM_FIELD(ID)
	DEM_FIELD(TimelineTask)
	DEM_FIELD(Transitions, CAssociative{ .Key = "TargetStateID" }, CSorted{})
DEM_META_END

class CSmartObject : public DEM::Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

protected:

	CStrID                                           _ID;
	CStrID                                           _DefaultState;
	Resources::CResourceRef<Scripting::CScriptAsset> _Script;
	std::vector<CSmartObjectStateInfo>               _States;
	std::vector<CZone>                               _InteractionZones;
	std::map<CStrID, CFixedArray<CStrID>>            _InteractionOverrides;

	DEM_META_INTRUSIVE_BEGIN(CSmartObject)
		DEM_FIELD(_ID, Name("ID"))
		DEM_FIELD(_DefaultState, Name("DefaultState"))
		DEM_FIELD(_Script, Name("Script"))
		DEM_FIELD(_States, Name("States"), CAssociative{ .Key = "ID" }, CSorted{})
		DEM_FIELD(_InteractionZones, Name("Zones"))
		DEM_FIELD(_InteractionOverrides, Name("Overrides"))
	DEM_META_END

public:

	void                              OnPostLoad();

	bool                              InitInSession(CGameSession& Session) const;

	const CSmartObjectStateInfo*      FindState(CStrID ID) const;
	const CSmartObjectTransitionInfo* FindTransition(CStrID FromID, CStrID ToID) const;

	auto                              GetInteractionZoneCount() const { return _InteractionZones.size(); }
	const auto&                       GetInteractionZone(U8 ZoneIdx) const { return _InteractionZones[ZoneIdx]; }
	const CFixedArray<CStrID>*        GetInteractionOverrides(CStrID ID) const;

	sol::function                     GetScriptFunction(std::string_view Name) const;
	CStrID                            GetID() const { return _ID; }
	CStrID                            GetDefaultState() const { return _DefaultState; }
	const auto&                       GetStates() const { return _States; }
};

}
