#pragma once
#include <Data/Metadata.h>
#include <Items/ItemUtils.h>

// Tracks changes in equipment, including equipping and unequipping items as long as
// changes in a set of components attached to the equipped item.
// This component is not persistent.

namespace DEM::RPG
{

struct CEquipmentChangesComponent
{
	struct CRecord
	{
		CStrID       PrevSlot;
		CStrID       NewSlot;
		EItemStorage PrevStorage = EItemStorage::None;
		EItemStorage NewStorage = EItemStorage::None;
	};

	std::map<Game::HEntity, CRecord> Records;
};

DEM_META_BEGIN(CEquipmentChangesComponent)
	DEM_META_FLAGS(NoSave)
DEM_META_END

}
