#pragma once
#include <Game/ECS/Entity.h>
#include <Data/Metadata.h>

// Item stack consists of some count of exactly equal items.
// Stack can reference a prototype entity to avoid cloning item components per stack.
// Components different from the prototype are attached to the stack entity. A stack
// is detached from a prototype only when some prototype components are removed from it.

namespace DEM::RPG
{

struct CItemStackComponent
{
	// For disabling collision on equipped stacks
	static constexpr bool Signals = true;

	Game::HEntity Prototype;
	U32           Count = 1;
	U16           Modified = 0; // To optimize out deep comparison when stacking
};

DEM_META_BEGIN(CItemStackComponent)
	DEM_FIELD(Prototype)
	DEM_FIELD(Count)
	DEM_FIELD(Modified)
DEM_META_END

}
