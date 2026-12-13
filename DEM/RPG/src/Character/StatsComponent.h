#pragma once
#include <Character/NumericStat.h>
#include <Character/BoolStat.h>
#include <Character/CharacterSheet.h>
#include <Resources/Resource.h>
#include <Data/Metadata.h>

// A set of creature stats for Shantara2 role system

namespace DEM::RPG
{
	class CArchetype;
}

namespace DEM::Sh2
{

struct CStatsComponent
{
	Resources::PResource Archetype;
	RPG::PCharacterSheet Sheet;

	RPG::CNumericStat Strength;
	RPG::CNumericStat Constitution;
	RPG::CNumericStat Dexterity;
	RPG::CNumericStat Perception;
	RPG::CNumericStat Erudition;
	RPG::CNumericStat Learnability;
	RPG::CNumericStat Charisma;
	RPG::CNumericStat Willpower;

	//!!!DBG TMP! here?
	//!!!can make BirthHP a simple int/float constant instead of a full CNumericStat? Probably could support it in __index of the Lua character sheet!
	//assign constants to Sheet (Ctx) class table as sol::property?
	RPG::CNumericStat BirthHP;

	//???MaxHP in destructible or in sheet? destructible could store only current HP, e.g. door needs no max HP?! what about repairing?
	//healing and repairing try to access the sheet? then the door can be repaired indefinitely because max HP is unknown?
	RPG::CNumericStat MaxHP;

	RPG::CBoolStat    CanMove;
	RPG::CBoolStat    CanInteract;
	RPG::CBoolStat    CanSpeak;

	std::map<CStrID, RPG::CBoolStat> TagImmunity;
};

DEM_META_BEGIN(CStatsComponent)
	DEM_FIELD(Archetype, Resources::CResourceType<RPG::CArchetype>{})
	DEM_FIELD(Strength)
	DEM_FIELD(Constitution)
	DEM_FIELD(Dexterity)
	DEM_FIELD(Perception)
	DEM_FIELD(Erudition)
	DEM_FIELD(Learnability)
	DEM_FIELD(Charisma)
	DEM_FIELD(Willpower)
	DEM_FIELD(BirthHP)
	DEM_FIELD(MaxHP)
	DEM_FIELD(CanMove)
	DEM_FIELD(CanInteract)
	DEM_FIELD(CanSpeak)
	DEM_FIELD(TagImmunity)
DEM_META_END

}
