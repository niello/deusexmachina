#include "AnimGraphNode.h"
#include <Animation/AnimationController.h>

namespace DEM::Anim
{

float CalcLocomotionCycleRate(const CAnimationUpdateContext& Context, CAnimGraphNode* const* ppNodes, const float* pWeights, float* pOutDtScales, size_t Count)
{
	float SpeedSum = 0.f;
	float StrideSum = 0.f;
	for (size_t i = 0; i < Count; ++i)
	{
		const float Stride = ppNodes[i]->GetLocomotionStride();

		// NB: negative length means reverse playback. The node applies its own sign to dt, so the scale must be positive.
		const float CycleLength = (Stride > 0.f) ? std::abs(ppNodes[i]->GetAnimationLengthScaled()) : 0.f;
		pOutDtScales[i] = CycleLength;
		if (CycleLength <= 0.f) continue;

		const float WeightedStride = pWeights[i] * Stride;
		SpeedSum += WeightedStride / CycleLength;
		StrideSum += WeightedStride;
	}

	if (StrideSum <= 0.f)
	{
		std::fill(pOutDtScales, pOutDtScales + Count, 1.f);
		return 0.f;
	}

	const float NaturalRate = SpeedSum / StrideSum;
	const float Rate = (Context.LocomotionSpeed < 0.f) ? NaturalRate : std::clamp(Context.LocomotionSpeed / StrideSum, NaturalRate * Context.LocomotionMinRateScale, NaturalRate * Context.LocomotionMaxRateScale);

	for (size_t i = 0; i < Count; ++i)
		pOutDtScales[i] = (pOutDtScales[i] > 0.f) ? pOutDtScales[i] * Rate : 1.f;

	return Rate;
}
//---------------------------------------------------------------------

}
