#pragma once
#include <AI/Behaviour/BehaviourTreeAsset.h>
#include <AI/Parameter.h>

// A BT action that selects a random point on the navmesh in a radius and sets it to the blackboard

namespace DEM::AI
{

class CBehaviourTreeSelectRandomPosition : public CBehaviourTreeNodeBase
{
	DEM_RTTI(CBehaviourTreeNodeBase);

protected:

	CParameterEx<rtm::vector4f, CStrID, Game::HEntity> _From; // not set - actor pos, entity - its pos, vector - explicit pos, StrID - ID of the nav. region
	CParameter<float>                                  _Radius = 10.f;
	CStrID                                             _DestBBKey;
	U16                                                _DestKeyIndex = INVALID_INDEX_T<U16>;

	DEM_META_INTRUSIVE_BEGIN(CBehaviourTreeSelectRandomPosition)
		DEM_FIELD(_From, Name("From"))
		DEM_FIELD(_Radius, Name("Radius"))
		DEM_FIELD(_DestBBKey, Name("DestBBKey"))
	DEM_META_END

public:

	virtual void      Init(const Data::CParams* pParams, std::vector<CStrID>& BBKeys) override;

	virtual EBTStatus Activate(std::byte* pData, const CBehaviourTreeContext& Ctx) const override;
};

}
