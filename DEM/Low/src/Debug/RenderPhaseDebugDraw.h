#pragma once
#include <Frame/RenderPhase.h>

// Frame rendering phase that draws debug elements

namespace Render
{
	typedef Ptr<class CEffect> PEffect;
}

namespace Frame
{

class CRenderPhaseDebugDraw: public CRenderPhase
{
	DEM_RTTI(Frame::CRenderPhase);

private:

	CStrID          RenderTargetID;
	Render::PEffect Effect;

public:

	virtual ~CRenderPhaseDebugDraw() override;

	virtual bool Init(CRenderPath& Owner, CGraphicsResourceManager& GfxMgr, CStrID PhaseName, const Data::CParams& Desc) override;
	virtual bool Render(CView& View) override;
};

}
