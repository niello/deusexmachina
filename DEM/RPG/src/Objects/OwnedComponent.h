#pragma once
#include <Game/ECS/Entity.h>
#include <Data/Metadata.h>

// Makes an entity belong to other entity (normally character or creature)
// and/or to factions. For faction membership use CSocialComponent.

namespace DEM::RPG
{

struct COwnedComponent
{
	Game::HEntity    Owner;
	std::set<CStrID> Factions;
};

DEM_META_BEGIN(COwnedComponent)
	DEM_FIELD(Owner)
	DEM_FIELD(Factions)
DEM_META_END

}
