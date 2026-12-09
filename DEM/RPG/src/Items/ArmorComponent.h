#pragma once
#include <Data/Metadata.h>
#include <Combat/Damage.h>

// Armor stats for an item

namespace DEM::RPG
{

struct CArmorComponent
{
	// Need to apply/remove modifiers for equipped instances
	static constexpr bool Signals = true;

	std::map<CStrID, CZoneDamageAbsorptionMod> Absorption;
};

DEM_META_BEGIN(CArmorComponent)
	DEM_FIELD(Absorption)
DEM_META_END

}
