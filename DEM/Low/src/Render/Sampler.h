#pragma once
#include <Core/Object.h>

// Sampler state describes how texture will be sampled in shaders

namespace Render
{

class CSampler: public DEM::Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

public:

};

typedef Ptr<CSampler> PSampler;

}
