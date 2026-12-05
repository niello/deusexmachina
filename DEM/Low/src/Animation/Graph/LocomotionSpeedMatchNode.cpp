#include "LocomotionSpeedMatchNode.h"
#include <Animation/AnimationController.h>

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

	Context.LocomotionSpeed = _SpeedParamHandle ? Context.Controller.GetParams().Get<float>(_SpeedParamHandle) : -1.f;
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
