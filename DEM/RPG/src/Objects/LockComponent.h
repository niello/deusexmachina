#pragma once
#include <Data/Metadata.h>
#include <Events/Signal.h>
#include <StdDEM.h>

// Adds a lock to the entity. Lock blocks some actions, like opening the door.
// Lock can be opened by key or lockpicked.

namespace DEM::RPG //???Shantara2?
{

struct CLockComponent
{
	//!!!TODO: serialize U8 to CData!
	int    Difficulty = 0; // Difficulty of lockpicking this lock
	int    Jamming = 0;    // Difficulty of repairing this jammed lock (zero unless jammed)

	CStrID KeyItemID;
	U32    KeyItemCount = 1;
	bool   KeyConsume = true;

	Events::CSignal<void(bool /*ByKey*/)> OnUnlocked;
};

DEM_META_BEGIN(CLockComponent)
	DEM_FIELD(Difficulty)
	DEM_FIELD(Jamming)
	DEM_FIELD(KeyItemID)
	DEM_FIELD(KeyItemCount)
	DEM_FIELD(KeyConsume)
DEM_META_END

}
