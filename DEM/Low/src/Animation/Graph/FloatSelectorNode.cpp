#include "FloatSelectorNode.h"
#include <Animation/AnimationController.h>

namespace DEM::Anim
{

CFloatSelectorNode::CFloatSelectorNode(CStrID ParamID)
	: _ParamID(ParamID)
{
}
//---------------------------------------------------------------------

void CFloatSelectorNode::Init(CAnimationInitContext& Context)
{
	_ParamHandle = Context.Controller.GetParams().Find<float>(_ParamID);

	for (auto& Rec : _Variants)
		if (Rec.Variant.Node) Rec.Variant.Node->Init(Context);

	//if (_DefaultVariant.Node) _DefaultVariant.Node->Init(Context);

	CSelectorNodeBase::Init(Context);
}
//---------------------------------------------------------------------

CSelectorNodeBase::CVariant* CFloatSelectorNode::SelectVariant(CAnimationUpdateContext& Context)
{
	if (!_ParamHandle) return nullptr;
	const float Value = Context.Controller.GetParams().Get(_ParamHandle);

	// TODO: sort variants?
	for (auto& Rec : _Variants)
		if (Rec.From <= Value && Value < Rec.To)
			return &Rec.Variant;

	return nullptr;
}
//---------------------------------------------------------------------

void CFloatSelectorNode::AddVariant(PAnimGraphNode&& Node, float From, float To, float BlendTime, U32 InterruptionPriority)
{
	// TODO: sort variants? DEFAULT variant must be from -infinity to infinity and must be the last.
	_Variants.push_back({ { std::move(Node), BlendTime, InterruptionPriority }, From, To });
}
//---------------------------------------------------------------------

}
