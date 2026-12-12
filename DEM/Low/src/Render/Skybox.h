#pragma once
#include <Render/Renderable.h>
#include <Render/Mesh.h>

// Skybox is a piece of generated geometry that draws backgroung of a scene (typically sky)

namespace Render
{

class CSkybox: public IRenderable
{
	DEM_RTTI(Render::IRenderable);

public:

	PMaterial Material;
	PMesh     Mesh;
	U32       ShaderTechIndex = INVALID_INDEX_T<U32>;
	U32       TfmVersion = 0;
};

typedef Ptr<CSkybox> PSkybox;

}
