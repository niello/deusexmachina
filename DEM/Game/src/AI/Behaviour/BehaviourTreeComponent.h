#pragma once
#include <AI/Behaviour/BehaviourTreePlayer.h>
#include <Resources/Resource.h>
#include <Data/Metadata.h>

// Character AI thinking component implemented using a behaviour tree

namespace DEM::AI
{

struct CBehaviourTreeComponent
{
	// For player stopping
	static constexpr bool Signals = true;

	Resources::CResourceRef<CBehaviourTreeAsset> Asset;
	CBehaviourTreePlayer                         Player;
};

DEM_META_BEGIN(CBehaviourTreeComponent)
	DEM_FIELD(Asset)
DEM_META_END

}
