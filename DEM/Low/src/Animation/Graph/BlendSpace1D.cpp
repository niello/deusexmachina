#include "BlendSpace1D.h"
#include <Animation/AnimationController.h>
#include <Animation/SkeletonInfo.h>
#include <Math/Math.h>

namespace DEM::Anim
{

CBlendSpace1D::CBlendSpace1D(CStrID ParamID, float SmoothTime)
	: _ParamID(ParamID)
	, _Filter(SmoothTime)
{
}
//---------------------------------------------------------------------

void CBlendSpace1D::Init(CAnimationInitContext& Context)
{
	_ParamHandle = Context.Controller.GetParams().Find<float>(_ParamID);

	if (!_Samples.empty())
	{
		for (auto& Sample : _Samples)
			Sample.Source->Init(Context);

		// Call after initializing sources, letting them to contribute to SkeletonInfo
		if (Context.SkeletonInfo && _Samples.size() > 1)
			_TmpPose.SetSize(Context.SkeletonInfo->GetNodeCount());
	}
}
//---------------------------------------------------------------------

void CBlendSpace1D::Update(CAnimationUpdateContext& Context, float dt)
{
	if (_Samples.empty() || !_ParamHandle) return;

	const float RawInput = Context.Controller.GetParams().Get<float>(_ParamHandle);
	const float Input = _Filter.Update(RawInput, dt);

	//???use cache if input parameter didn't change?

	const auto It = std::lower_bound(_Samples.cbegin(), _Samples.cend(), Input,
		[](const auto& Elm, float Val) { return Elm.Value < Val; });

	if (It == _Samples.cbegin() || (It != _Samples.cend() && n_fequal(It->Value, Input, SAMPLE_MATCH_TOLERANCE)))
	{
		_pFirst = It->Source.get();
		_pSecond = nullptr;
		_BlendFactor = 0.f;
	}
	else
	{
		const auto PrevIt = std::prev(It);
		if (n_fequal(PrevIt->Value, Input, SAMPLE_MATCH_TOLERANCE) || (It == _Samples.cend() && PrevIt->Value < Input))
		{
			_pFirst = PrevIt->Source.get();
			_pSecond = nullptr;
			_BlendFactor = 0.f;
		}
		else
		{
			//!!!???TODO: check if samples reference the same animation with the same speed etc!? or blend speeds?
			_pFirst = PrevIt->Source.get();
			_pSecond = It->Source.get();
			_BlendFactor = (Input - PrevIt->Value) / (It->Value - PrevIt->Value);
		}
	}

	CAnimGraphNode* const Nodes[2] = { _pFirst, _pSecond };
	const float Weights[2] = { 1.f - _BlendFactor, _BlendFactor };
	float DtScales[2];
	_CycleRate = CalcLocomotionCycleRate(Context, Nodes, Weights, DtScales, _pSecond ? 2 : 1);

	// Gameplay speed is matched once per branch, children must not repeat it
	const float PrevLocomotionSpeed = Context.LocomotionSpeed;
	if (_CycleRate > 0.f) Context.LocomotionSpeed = -1.f;

	// The first updated locomotion clip becomes the phase leader, so update the heavier sample first, like in 2D
	if (_pSecond && _BlendFactor > 0.5f)
	{
		_pSecond->Update(Context, dt * DtScales[1]);
		_pFirst->Update(Context, dt * DtScales[0]);
	}
	else
	{
		_pFirst->Update(Context, dt * DtScales[0]);
		if (_pSecond) _pSecond->Update(Context, dt * DtScales[1]);
	}

	Context.LocomotionSpeed = PrevLocomotionSpeed;

	//::Sys::DbgOut("***CBlendSpace1D: time %lf, input %lf, ipol (%d-%d) %lf\n", _NormalizedTime, Input,
	//	std::distance(_Samples.cbegin(), PrevIt), std::distance(_Samples.cbegin(), It), BlendFactor);
}
//---------------------------------------------------------------------

void CBlendSpace1D::EvaluatePose(CPoseBuffer& Output)
{
	if (!_pFirst) return;

	_pFirst->EvaluatePose(Output);

	if (!_pSecond) return;

	Output *= (1.f - _BlendFactor);

	_pSecond->EvaluatePose(_TmpPose);
	Output.Accumulate(_TmpPose, _BlendFactor);

	Output.NormalizeRotations();
}
//---------------------------------------------------------------------

float CBlendSpace1D::GetAnimationLengthScaled() const
{
	if (_CycleRate > 0.f) return 1.f / _CycleRate;
	if (!_pFirst) return 0.f;
	if (!_pSecond) return _pFirst->GetAnimationLengthScaled();
	return _pFirst->GetAnimationLengthScaled() * (1.f - _BlendFactor) +
		_pSecond->GetAnimationLengthScaled() * _BlendFactor;
}
//---------------------------------------------------------------------

float CBlendSpace1D::GetLocomotionStride() const
{
	if (!_pFirst) return 0.f;
	if (!_pSecond) return _pFirst->GetLocomotionStride();
	return _pFirst->GetLocomotionStride() * (1.f - _BlendFactor) + _pSecond->GetLocomotionStride() * _BlendFactor;
}
//---------------------------------------------------------------------

// NB: sample value must be different from neighbours at least by SAMPLE_MATCH_TOLERANCE
bool CBlendSpace1D::AddSample(PAnimGraphNode&& Source, float Value)
{
	if (!Source) return false;

	auto It = _Samples.cend();
	if (!_Samples.empty())
	{
		It = std::lower_bound(_Samples.cbegin(), _Samples.cend(), Value,
			[](const auto& Elm, float Val) { return Elm.Value < Val; });

		// Check if the value is the same as upper
		if (It != _Samples.cend() && n_fequal(It->Value, Value, SAMPLE_MATCH_TOLERANCE)) return false;

		// Check if the value is the same as lower
		if (It != _Samples.cbegin() && n_fequal(std::prev(It)->Value, Value, SAMPLE_MATCH_TOLERANCE)) return false;
	}

	_Samples.insert(It, { std::move(Source), Value });
	return true;
}
//---------------------------------------------------------------------

}
