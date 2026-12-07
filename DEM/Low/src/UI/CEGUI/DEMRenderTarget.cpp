#include "DEMRenderTarget.h"

#include <Render/GPUDriver.h>
#include <UI/CEGUI/DEMGeometryBuffer.h>
#include <glm/gtc/matrix_transform.hpp>

namespace CEGUI
{

CDEMRenderTarget::CDEMRenderTarget(CDEMRenderer& owner):
	d_owner(owner)
{
}
//---------------------------------------------------------------------

void CDEMRenderTarget::activate()
{
	if (!d_matrixValid)
		updateMatrix();

	const Render::CViewport VP
	{
		.Left = static_cast<float>(d_area.left()),
		.Top = static_cast<float>(d_area.top()),
		.Width = static_cast<float>(d_area.getWidth()),
		.Height = static_cast<float>(d_area.getHeight()),
		.MinDepth = 0.0f,
		.MaxDepth = 1.0f
	};
	d_owner.getGPUDriver()->SetViewport(0, &VP);

	d_owner.setViewProjectionMatrix(RenderTarget::d_matrix);

	RenderTarget::activate();
}
//---------------------------------------------------------------------

void CDEMRenderTarget::updateMatrix() const
{
	RenderTarget::updateMatrix(RenderTarget::createViewProjMatrixForDirect3D()); // FIXME: get handedness from GPU
}
//---------------------------------------------------------------------

}
