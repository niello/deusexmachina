#pragma once
#include <Combat/Damage.h>
#include <Scripting/CommandList.h>
#include <Data/Metadata.h>

// Weapon is typically an item component which makes it capable of attacking targets and inflicting damage

namespace DEM::RPG
{

struct CDamageData
{
	EDamageType Type = EDamageType::Bludgeoning;
	uint8_t     x = 1;
	uint8_t     y = 1;
	int8_t      z = 0;
};

DEM_META_BEGIN(CDamageData)
	DEM_FIELD(Type)
	DEM_FIELD(x)
	DEM_FIELD(y)
	DEM_FIELD(z)
DEM_META_END

struct CWeaponComponent
{
	//!!!TODO: damage as a command in a list? will be hard to show stats and precalc damage?
	CDamageData        Damage;
	Game::CCommandList OnHit;
	float              Range = 1.f;   // World units (meters)
	float              Period = 1.f;  // Seconds
	bool               Big = false;
};

DEM_META_BEGIN(CWeaponComponent)
	DEM_FIELD(Damage)
	DEM_FIELD(OnHit)
	DEM_FIELD(Range)
	DEM_FIELD(Period)
	DEM_FIELD(Big)
DEM_META_END

}
