#include <StdCfg.h>
#include "DEMShaderWrapper.h"

#include <Render/GPUDriver.h>
#include <Render/Effect.h>
#include <Render/Sampler.h>
#include <UI/CEGUI/DEMRenderer.h>
#include <UI/CEGUI/DEMTexture.h>

#include <CEGUI/ShaderParameterBindings.h>
#include <glm/gtc/type_ptr.hpp>

namespace CEGUI
{

CDEMShaderWrapper::CDEMShaderWrapper(Render::PGPUDriver GPU, Render::CEffect& Effect, Render::PSampler LinearSampler)
	: _GPU(GPU)
	, _Effect(&Effect)
	, _LinearSampler(LinearSampler)
{
}
//---------------------------------------------------------------------

CDEMShaderWrapper::~CDEMShaderWrapper() = default;
//---------------------------------------------------------------------

void CDEMShaderWrapper::setInputSet(BlendMode BlendMode, bool Clipped, bool Opaque)
{
	// TODO CEGUI: use small opaque white texture for not textured geometry for batching everything together?

	CStrID NewInputSet;
	if (_LinearSampler)
	{
		// Textured materials
		if (Opaque)
			NewInputSet = Clipped ? "TexturedOpaqueClippedUI"_sid : "TexturedOpaqueUnclippedUI"_sid;
		else if (BlendMode == BlendMode::RttPremultiplied)
			NewInputSet = Clipped ? "TexturedPremultipliedClippedUI"_sid : "TexturedPremultipliedUnclippedUI"_sid;
		else
			NewInputSet = Clipped ? "TexturedRegularClippedUI"_sid : "TexturedRegularUnclippedUI"_sid;
	}
	else
	{
		// Colored materials
		if (Opaque)
			NewInputSet = Clipped ? "ColoredOpaqueClippedUI"_sid : "ColoredOpaqueUnclippedUI"_sid;
		else if (BlendMode == BlendMode::RttPremultiplied)
			NewInputSet = Clipped ? "ColoredPremultipliedClippedUI"_sid : "ColoredPremultipliedUnclippedUI"_sid;
		else
			NewInputSet = Clipped ? "ColoredRegularClippedUI"_sid : "ColoredRegularUnclippedUI"_sid;
	}

	auto It = _TechCache.find(NewInputSet);
	if (It == _TechCache.cend())
	{
		const auto* pTech = _Effect->GetTechByInputSet(NewInputSet);
		n_assert_dbg(pTech);
		if (!pTech) return;

		Render::IResourceParam* pMainTextureParam = pTech->GetParamTable().GetResource("BoundTexture"_sid);
		Render::ISamplerParam* pLinearSamplerParam = pTech->GetParamTable().GetSampler("LinearSampler"_sid);
		Render::CShaderConstantParam WVPParam = pTech->GetParamTable().GetConstant("WVP"_sid);
		Render::CShaderConstantParam AlphaPercentageParam = pTech->GetParamTable().GetConstant("AlphaPercentage"_sid);

		CTechCache NewCache
		{
			pTech,
			pMainTextureParam,
			pLinearSamplerParam,
			WVPParam,
			AlphaPercentageParam,
			Render::CShaderParamStorage(pTech->GetParamTable(), *_GPU)
		};

		It = _TechCache.emplace(NewInputSet, std::move(NewCache)).first;
	}
	
	_pCurrCache = &It->second;

	// FIXME: no multipass support for now, CEGUI does multiple passes in its effects
	_GPU->SetRenderState(_pCurrCache->pTech->GetPasses()[0]);

	if (_pCurrCache && _pCurrCache->pLinearSamplerParam)
		_pCurrCache->pLinearSamplerParam->Apply(*_GPU, _LinearSampler.Get());
}
//---------------------------------------------------------------------

void CDEMShaderWrapper::prepareForRendering(const ShaderParameterBindings* shaderParameterBindings)
{
	if (!_pCurrCache || !_pCurrCache->pTech) return;

	const ShaderParameterBindings::ShaderParameterBindingsMap& paramMap = shaderParameterBindings->getShaderParameterBindings();
	for (auto&& param : paramMap)
	{
		// Default CEGUI texture. Hardcoded inside CEGUI as "texture0".
		if (param.first == "texture0")
		{
			if (_pCurrCache->pMainTextureParam)
			{
				const CEGUI::ShaderParameterTexture* pPrm = static_cast<const CEGUI::ShaderParameterTexture*>(param.second);
				const CEGUI::CDEMTexture* pTex = static_cast<const CEGUI::CDEMTexture*>(pPrm->d_parameterValue);
				_pCurrCache->pMainTextureParam->Apply(*_GPU, pTex->getTexture());
			}
			continue;
		}
		else if (param.first == "WVP") // Cached for faster access
		{
			if (_pCurrCache->WVPParam)
			{
				const CEGUI::ShaderParameterMatrix* pPrm = static_cast<const CEGUI::ShaderParameterMatrix*>(param.second);
				_pCurrCache->Storage.SetRawConstant(_pCurrCache->WVPParam, glm::value_ptr(pPrm->d_parameterValue), sizeof(glm::mat4));
			}
			continue;
		}
		else if (param.first == "AlphaPercentage") // Cached for faster access
		{
			if (_pCurrCache->AlphaPercentageParam)
			{
				const CEGUI::ShaderParameterFloat* pPrm = static_cast<const CEGUI::ShaderParameterFloat*>(param.second);
				_pCurrCache->Storage.SetFloat(_pCurrCache->AlphaPercentageParam, pPrm->d_parameterValue);
			}
			continue;
		}

		auto Const = _pCurrCache->pTech->GetParamTable().GetConstant(CStrID::Find(param.first.c_str()));
		if (!Const) continue;

		switch (param.second->getType())
		{
			case CEGUI::ShaderParamType::Matrix4X4:
			{
				const CEGUI::ShaderParameterMatrix* pPrm = static_cast<const CEGUI::ShaderParameterMatrix*>(param.second);
				_pCurrCache->Storage.SetRawConstant(Const, glm::value_ptr(pPrm->d_parameterValue), sizeof(glm::mat4));
				break;
			}
			case CEGUI::ShaderParamType::Float:
			{
				const CEGUI::ShaderParameterFloat* pPrm = static_cast<const CEGUI::ShaderParameterFloat*>(param.second);
				_pCurrCache->Storage.SetFloat(Const, pPrm->d_parameterValue);
				break;
			}
			case CEGUI::ShaderParamType::Int:
			{
				const CEGUI::ShaderParameterInt* pPrm = static_cast<const CEGUI::ShaderParameterInt*>(param.second);
				_pCurrCache->Storage.SetInt(Const, pPrm->d_parameterValue);
				break;
			}
			case CEGUI::ShaderParamType::Texture:
			{
				::Sys::Error("CDEMShaderWrapper::prepareForRendering() > CEGUI arbitrary texture not implemented\n");
				break;
			}
			default:
			{
				::Sys::Error("CDEMShaderWrapper::prepareForRendering() > unknown shader parameter type\n");
				break;
			}
		}
	}

	_pCurrCache->Storage.Apply();
}
//---------------------------------------------------------------------

}
