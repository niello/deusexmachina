#pragma once
#include <Animation/Graph/AnimGraphNode.h>
#include <Data/StringID.h>
#include <Data/VarStorage.h> // for HVar

// Makes locomotion cadence in the underlying subgraph match gameplay speed, so that feet don't slide.
// An empty parameter ID disables matching requested by outer nodes, e.g. for root motion driven locomotion.

namespace DEM::Anim
{
using PLocomotionSpeedMatchNode = std::unique_ptr<class CLocomotionSpeedMatchNode>;

class CLocomotionSpeedMatchNode : public CAnimGraphNode
{
protected:

	PAnimGraphNode _Subgraph;
	CStrID         _SpeedParamID;
	HVar           _SpeedParamHandle;
	float          _MinRateScale;
	float          _MaxRateScale;

public:

	CLocomotionSpeedMatchNode(PAnimGraphNode&& Subgraph, CStrID SpeedParamID, float MinRateScale = 0.5f, float MaxRateScale = 2.f);

	virtual void  Init(CAnimationInitContext& Context) override;
	virtual void  Update(CAnimationUpdateContext& Context, float dt) override;
	virtual void  EvaluatePose(CPoseBuffer& Output) override;

	virtual float GetAnimationLengthScaled() const override { return _Subgraph ? _Subgraph->GetAnimationLengthScaled() : 0.f; }
	virtual float GetLocomotionStride() const override { return _Subgraph ? _Subgraph->GetLocomotionStride() : 0.f; }
	virtual bool  IsActive() const override { return _Subgraph && _Subgraph->IsActive(); }
};

}
