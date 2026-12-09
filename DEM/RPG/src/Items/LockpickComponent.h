#pragma once
#include <Data/Metadata.h>
#include <StdDEM.h>

// Allows an item to serve as a lockpick

namespace DEM::Sh2
{

struct CLockpickComponent
{
	int Modifier = 0;
};

DEM_META_BEGIN(CLockpickComponent)
	DEM_FIELD(Modifier)
DEM_META_END

}
