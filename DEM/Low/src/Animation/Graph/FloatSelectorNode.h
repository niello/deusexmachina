#pragma once
#include <Animation/Graph/SelectorNodeBase.h>
#include <Data/StringID.h>
#include <Data/VarStorage.h> // for TVar

// Animation graph node that selects a subnode based on a float value being in range [From; To)

namespace DEM::Anim
{
using PFloatSelectorNode = std::unique_ptr<class CFloatSelectorNode>;

class CFloatSelectorNode : public CSelectorNodeBase
{
protected:

	struct CRecord
	{
		CVariant Variant;
		float    From;
		float    To;
	};

	CStrID               _ParamID;
	TVar<float>          _ParamHandle; // Cached for fast access

	std::vector<CRecord> _Variants;

	virtual CVariant* SelectVariant(CAnimationUpdateContext& Context) override;

public:

	CFloatSelectorNode(CStrID ParamID);

	virtual void Init(CAnimationInitContext& Context) override;

	void AddVariant(PAnimGraphNode&& Node, float From, float To, float BlendTime = 0.f, U32 InterruptionPriority = 0);
};

}
