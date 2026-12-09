#pragma once
#include <Data/Metadata.h>
#include <Game/ECS/Entity.h>
#include <sol/sol.hpp>

// A component that marks individual item stacks as equipped and holds their modifiers applied to the equipment owner.
// The only reason to have modifiers here is to hold strong references. This component is not persistent.

namespace DEM::RPG
{

struct CEquippedComponent
{
	Game::HEntity       OwnerID;
	sol::function       FnUpdateEquipped;
	//???std::vector<CStrID> ModifiedStats;
};

DEM_META_BEGIN(CEquippedComponent)
	DEM_META_FLAGS(NoSave)
DEM_META_END

}
