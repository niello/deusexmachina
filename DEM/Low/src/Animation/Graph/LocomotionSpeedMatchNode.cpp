#include "LocomotionSpeedMatchNode.h"
#include <Animation/AnimationController.h>
#include <Animation/Skeleton.h>

namespace DEM::Anim
{

CLocomotionSpeedMatchNode::CLocomotionSpeedMatchNode(PAnimGraphNode&& Subgraph, CStrID SpeedParamID, float MinRateScale, float MaxRateScale)
	: _Subgraph(std::move(Subgraph))
	, _SpeedParamID(SpeedParamID)
	, _MinRateScale(std::max(MinRateScale, 0.01f)) // Zero rate means "no locomotion" to blend spaces
	, _MaxRateScale(std::max(MaxRateScale, _MinRateScale))
{
}
//---------------------------------------------------------------------

void CLocomotionSpeedMatchNode::Init(CAnimationInitContext& Context)
{
	_SpeedParamHandle = _SpeedParamID ? Context.Controller.GetParams().Find<float>(_SpeedParamID) : HVar{};

	if (_Subgraph) _Subgraph->Init(Context);
}
//---------------------------------------------------------------------

void CLocomotionSpeedMatchNode::Update(CAnimationUpdateContext& Context, float dt)
{
	if (!_Subgraph) return;

	const float PrevSpeed = Context.LocomotionSpeed;
	const float PrevMinRateScale = Context.LocomotionMinRateScale;
	const float PrevMaxRateScale = Context.LocomotionMaxRateScale;

	if (_SpeedParamHandle)
	{
		Context.LocomotionSpeed = Context.Controller.GetParams().Get<float>(_SpeedParamHandle);

		// Gameplay speed is in world units and clip strides are in skeleton units, a scaled model makes longer steps.
		// Clip speed is measured along the forward axis of the skeleton space, so only scaling along it changes strides.
		if (const auto* pParent = Context.Target.GetNode(0)->GetParent())
			Context.LocomotionSpeed /= rtm::vector_length3(pParent->GetWorldMatrix().z_axis);
	}
	else
	{
		Context.LocomotionSpeed = -1.f;
	}
	Context.LocomotionMinRateScale = _MinRateScale;
	Context.LocomotionMaxRateScale = _MaxRateScale;

	_Subgraph->Update(Context, dt);

	Context.LocomotionSpeed = PrevSpeed;
	Context.LocomotionMinRateScale = PrevMinRateScale;
	Context.LocomotionMaxRateScale = PrevMaxRateScale;
}
//---------------------------------------------------------------------

void CLocomotionSpeedMatchNode::EvaluatePose(CPoseBuffer& Output)
{
	if (_Subgraph) _Subgraph->EvaluatePose(Output);
}
//---------------------------------------------------------------------

}
