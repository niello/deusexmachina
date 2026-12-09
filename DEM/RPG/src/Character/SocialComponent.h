#pragma once
#include <Data/Metadata.h>
#include <map>

// Social stats for NPC

namespace DEM::RPG
{

struct CSocialComponent
{
	float                       Disposition = 0.f;
	std::set<CStrID>            Factions;
	std::map<CStrID, float>     FactionDispositonCoeffs;
	std::map<CStrID, float>     TraitDispositonCoeffs;
};

DEM_META_BEGIN(CSocialComponent)
	DEM_FIELD(Disposition)
	DEM_FIELD(Factions)
	DEM_FIELD(FactionDispositonCoeffs)
	DEM_FIELD(TraitDispositonCoeffs)
DEM_META_END

}
