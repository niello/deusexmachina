#pragma once
#include <AI/Behaviour/BehaviourTreeAsset.h>

// A BT decorator that monitors the closes AI actor and writes its ID to the blackboard

namespace DEM::AI
{

class CBehaviourTreeSelectClosestActor : public CBehaviourTreeNodeBase
{
	DEM_RTTI(CBehaviourTreeNodeBase);

protected:

	struct CInstanceData
	{
		U32   FactsVersion = 0;
		float TimeToNextUpdate = 0.f;
	};

	CStrID _DestBBKey;
	U16    _DestKeyIndex = INVALID_INDEX_T<U16>;
	float  _Period = 1.5f; // seconds between updates

	DEM_META_INTRUSIVE_BEGIN(CBehaviourTreeSelectClosestActor)
		DEM_FIELD(_DestBBKey, Name("DestBBKey"))
		DEM_FIELD(_Period, Name("Period"))
	DEM_META_END

	void DoSelection(const CBehaviourTreeContext& Ctx, CInstanceData& Data) const;

public:

	virtual void                      Init(const Data::CParams* pParams, std::vector<CStrID>& BBKeys) override;
	virtual size_t                    GetInstanceDataSize() const override;
	virtual size_t                    GetInstanceDataAlignment() const override;

	virtual std::pair<EBTStatus, U16> TraverseFromParent(U16 SelfIdx, U16 SkipIdx, const CBehaviourTreeContext& Ctx) const override { return { EBTStatus::Succeeded, SelfIdx + 1 }; }
	virtual EBTStatus                 Activate(std::byte* pData, const CBehaviourTreeContext& Ctx) const override;
	virtual void                      Deactivate(std::byte* pData, const CBehaviourTreeContext& Ctx) const override;
	virtual std::pair<EBTStatus, U16> Update(U16 SelfIdx, std::byte* pData, float dt, const CBehaviourTreeContext& Ctx) const override;
};

}
