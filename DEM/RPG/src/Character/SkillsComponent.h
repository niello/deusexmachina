#pragma once
#include <Data/Metadata.h>
#include <StdDEM.h>

// A set of character skills for Shantara2 role system

namespace DEM::Sh2
{

struct CSkillsComponent
{
	//!!!TODO: serialize U8 to CData!
	int Lockpicking = 0; // TODO: need base stat table somewhere to map Lockpicking -> Dexterity
	int Mechanics = 0;
};

DEM_META_BEGIN(CSkillsComponent)
	DEM_FIELD(Lockpicking)
	DEM_FIELD(Mechanics)
DEM_META_END

}
