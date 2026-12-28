#pragma once
#include <AI/Behaviour/BehaviourTreeAsset.h>
#include <Scripting/Condition.h>

// A BT decorator that checks a condition and either passes execution to its child or returns failure to the parent

namespace DEM::AI
{

class CBehaviourTreeCondition : public CBehaviourTreeNodeBase
{
	DEM_RTTI(CBehaviourTreeNodeBase);

protected:

	Game::CConditionData _Condition;
	std::vector<U16>     _UsedBBKeys;
	bool                 _OverrideLowerPriority = true;

	DEM_META_INTRUSIVE_BEGIN(CBehaviourTreeCondition)
		DEM_FIELD(_Condition, Name("Condition"))
		DEM_FIELD(_OverrideLowerPriority, Name("OverrideLowerPriority"))
	DEM_META_END

public:

	virtual void Init(const Data::CParams* pParams, std::vector<CStrID>& BBKeys) override;

	virtual void                      OnTreeStarted(U16 SelfIdx, CBehaviourTreePlayer& Player) const override;
	virtual std::pair<EBTStatus, U16> TraverseFromParent(U16 SelfIdx, U16 SkipIdx, const CBehaviourTreeContext& Ctx) const override;
};

}
