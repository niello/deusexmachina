#pragma once
#include <Data/Metadata.h>
#include <Combat/Damage.h>

// An entity with a destructible component will be logically destroyed (killed) when it runs out of HP

namespace DEM::RPG
{

struct CDestructibleComponent
{
	int                                         HP = 0;
	std::map<CStrID, CZoneDamageAbsorptionStat> DamageAbsorption;

	Events::CSignal<void(int)>         OnHit;
	Events::CSignal<void(EDamageType)> OnDestroyed;

	// TODO: damage resistances and immunities. here or in a separate component with hit zones?
};

DEM_META_BEGIN(CDestructibleComponent)
	DEM_FIELD(HP)
	DEM_FIELD(DamageAbsorption)
DEM_META_END

}
