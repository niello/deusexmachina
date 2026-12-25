#include "RenderStateDesc.h"

#include <Render/Shader.h>

namespace Render
{

void CRenderStateDesc::SetDefaults()
{
	Flags.ResetTo(Rasterizer_CullBack |
				  Rasterizer_DepthClipEnable |
				  DS_DepthEnable |
				  DS_DepthWriteEnable);

	VertexShader.Reset();
	HullShader.Reset();
	DomainShader.Reset();
	GeometryShader.Reset();
	PixelShader.Reset();

	DepthBias = 0.f;
	DepthBiasClamp = 0.f;
	SlopeScaledDepthBias = 0.f;

	DepthFunc = Cmp_Less;
	StencilReadMask = 0xff;
	StencilWriteMask = 0xff;
	StencilFrontFace.StencilFunc = Cmp_Always;
	StencilFrontFace.StencilPassOp = StencilOp_Keep;
	StencilFrontFace.StencilFailOp = StencilOp_Keep;
	StencilFrontFace.StencilDepthFailOp = StencilOp_Keep;
	StencilBackFace.StencilFunc = Cmp_Always;
	StencilBackFace.StencilPassOp = StencilOp_Keep;
	StencilBackFace.StencilFailOp = StencilOp_Keep;
	StencilBackFace.StencilDepthFailOp = StencilOp_Keep;
	StencilRef = 0;

	BlendFactorRGBA[0] = 0.f;
	BlendFactorRGBA[1] = 0.f;
	BlendFactorRGBA[2] = 0.f;
	BlendFactorRGBA[3] = 0.f;
	SampleMask = 0xffffffff;

	for (int i = 0; i < 8; ++i)
	{
		CRTBlend& RTB = RTBlend[i];
		RTB.SrcBlendArg = BlendArg_One;
		RTB.DestBlendArg = BlendArg_Zero;
		RTB.BlendOp = BlendOp_Add;
		RTB.SrcBlendArgAlpha = BlendArg_One;
		RTB.DestBlendArgAlpha = BlendArg_Zero;
		RTB.BlendOpAlpha = BlendOp_Add;
		RTB.WriteMask = 0x0f;
	}

	AlphaTestRef = 0;
	AlphaTestFunc = Cmp_Always;
}
//---------------------------------------------------------------------

/*
	RDesc.DepthBias = Desc.Get("DepthBias"_sid, 0);
	RDesc.DepthBiasClamp = Desc.Get("DepthBiasClamp"_sid, 0.f);
	RDesc.SlopeScaledDepthBias = Desc.Get("SlopeScaledDepthBias"_sid, 0.f);
	RDesc.DepthClipEnable = Desc.Get("DepthClip"_sid, true);
	RDesc.ScissorEnable = Desc.Get("ScissorTest"_sid, true);
	RDesc.MultisampleEnable = Desc.Get("Multisampling"_sid, true);
	RDesc.AntialiasedLineEnable = Desc.Get("AntialiasedLines"_sid, true);

	ID3D11RasterizerState* pRState = nullptr;
	if (FAILED(pD3DDevice->CreateRasterizerState(&RDesc, &pRState))) goto ProcessFailure;

	D3D11_DEPTH_STENCIL_DESC DSDesc;
	DSDesc.DepthEnable = Desc.Get("DepthEnable"_sid, true);
	//D3D11_DEPTH_WRITE_MASK DepthWriteMask;
	//D3D11_COMPARISON_FUNC DepthFunc;
	DSDesc.StencilEnable = Desc.Get("StencilEnable"_sid, true);
	//UINT8 StencilReadMask;
	//UINT8 StencilWriteMask;
	//D3D11_DEPTH_STENCILOP_DESC FrontFace;
	//D3D11_DEPTH_STENCILOP_DESC BackFace;

	ID3D11DepthStencilState* pDSState = nullptr;
	if (FAILED(pD3DDevice->CreateDepthStencilState(&DSDesc, &pDSState))) goto ProcessFailure;

	D3D11_BLEND_DESC BDesc;
	BDesc.IndependentBlendEnable = Desc.Get("IndependentBlendPerTarget"_sid, false);
	BDesc.AlphaToCoverageEnable = Desc.Get("AlphaToCoverage"_sid, false);
	if (BDesc.IndependentBlendEnable)
	{
		// CDataArray of sub-descs
		// Init desc, use default values when unspecified
		//!!!AVOID DUPLICATE CODE!
		//BOOL BlendEnable;
		//D3D11_BLEND SrcBlend;
		//D3D11_BLEND DestBlend;
		//D3D11_BLEND_OP BlendOp;
		//D3D11_BLEND SrcBlendAlpha;
		//D3D11_BLEND DestBlendAlpha;
		//D3D11_BLEND_OP BlendOpAlpha;
		//UINT8 RenderTargetWriteMask;
	}
	else
	{
		BDesc.RenderTarget[0].BlendEnable = Desc.Get("BlendEnable"_sid, false);
		// Init desc, use default values when unspecified
		//!!!AVOID DUPLICATE CODE!
		//BOOL BlendEnable;
		//D3D11_BLEND SrcBlend;
		//D3D11_BLEND DestBlend;
		//D3D11_BLEND_OP BlendOp;
		//D3D11_BLEND SrcBlendAlpha;
		//D3D11_BLEND DestBlendAlpha;
		//D3D11_BLEND_OP BlendOpAlpha;
		//UINT8 RenderTargetWriteMask;
	}
*/

}