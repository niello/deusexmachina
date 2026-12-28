#include "BehaviourTreeCondition.h"
#include <AI/Behaviour/BehaviourTreePlayer.h>
#include <AI/AIStateComponent.h>
#include <AI/Parameter.h>
#include <Game/GameSession.h>
#include <Game/ECS/GameWorld.h>
#include <Scripting/LogicRegistry.h>
#include <Data/SerializeToParams.h>

namespace DEM::AI
{

// FIXME: move to condition system! Need session for ICondition resolving?!
//        Pass session or CLogicRegistry into loader on its registration? And move it to CAppStateLoading::Load()!
static void EnumerateUsedContextKeys(const Game::CConditionData& Condition, std::vector<CStrID>& Out)
{
	// TODO: scripted conditions must report their keys. NEED session for Lua! and ICondition::EnumerateUsedContextKeys.
	if (Condition.Type == Game::CVarCmpVarCondition::Type)
	{
		Out.push_back(Condition.Params->Get<CStrID>("Left"_sid));
		Out.push_back(Condition.Params->Get<CStrID>("Right"_sid));
	}
	else if (Condition.Type == Game::CVarCmpConstCondition::Type)
	{
		Out.push_back(Condition.Params->Get<CStrID>("Left"_sid));
	}
	else if (Condition.Type == Game::CAndCondition::Type || Condition.Type == Game::COrCondition::Type || Condition.Type == Game::CNotCondition::Type)
	{
		for (const auto& Param : *Condition.Params)
			EnumerateUsedContextKeys(Param.GetRawValue().GetValue<Game::CConditionData>(), Out);
	}
}
//---------------------------------------------------------------------

void CBehaviourTreeCondition::Init(const Data::CParams* pParams, std::vector<CStrID>& BBKeys)
{
	if (!pParams) return;

	ParamsFormat::Deserialize(*pParams, *this);

	if (_OverrideLowerPriority && _Condition.Type)
	{
		// Gather context (blackboard) keys used by the conditon to subscribe on their changes
		std::vector<CStrID> UsedKeys;
		UsedKeys.reserve(16);
		EnumerateUsedContextKeys(_Condition, UsedKeys);
		_UsedBBKeys.reserve(UsedKeys.size());
		for (const auto Key : UsedKeys)
			if (Key) _UsedBBKeys.push_back(AddBlackboardKey(BBKeys, Key));
		std::sort(_UsedBBKeys.begin(), _UsedBBKeys.end());
		_UsedBBKeys.erase(std::unique(_UsedBBKeys.begin(), _UsedBBKeys.end()), _UsedBBKeys.end());
		_UsedBBKeys.shrink_to_fit();
	}
}
//---------------------------------------------------------------------

void CBehaviourTreeCondition::OnTreeStarted(U16 SelfIdx, CBehaviourTreePlayer& Player) const
{
	// No additional initialization required
	if (!_OverrideLowerPriority) return;

	const auto* pConditions = Player.GetSession()->FindFeature<Game::CLogicRegistry>();
	if (!pConditions) return;

	auto* pCondition = pConditions->FindCondition(_Condition.Type);
	if (!pCondition) return;

	auto* pWorld = Player.GetSession()->FindFeature<Game::CGameWorld>();
	if (!pWorld) return;

	auto* pBrain = pWorld->FindComponent<const CAIStateComponent>(Player.GetActorID());
	if (!pBrain) return;

	//!!!FIXME: here and in quests must ensure that composite conditions subscribe correctly! now it seems that they don't!
	const auto PrevSubCount = Player.Subscriptions().size();
	// FIXME: the player is stored in a component and may be moved when the component storage grows, then "Player" becomes invalid!
	pCondition->SubscribeRelevantEvents(Player.Subscriptions(), { _Condition, *Player.GetSession(), &pBrain->Blackboard.GetStorage() },
		[&Player, SelfIdx](std::unique_ptr<Game::CGameVarStorage>& EventVars)
	{
		// New active node may be found before this node is reached, don't waste time on a potentially unneeded condition check here
		Player.RequestEvaluation(SelfIdx);
	});

	for (const auto Key : _UsedBBKeys)
		Player.EvaluateOnBlackboardChange(Key, SelfIdx);

	if (_UsedBBKeys.empty() && PrevSubCount == Player.Subscriptions().size())
	{
		// FIXME: _OverrideLowerPriority=true conditions without events and keys must be updated each BT cycle? E.g. LuaString.
	}
}
//---------------------------------------------------------------------

std::pair<EBTStatus, U16> CBehaviourTreeCondition::TraverseFromParent(U16 SelfIdx, U16 SkipIdx, const CBehaviourTreeContext& Ctx) const
{
	// TODO: if condition is async, return SelfIdx to request activation. Maybe a separate type is needed for async conditions not to clutter logic.
	//???Game::EvaluateConditionAsync? When not supported, will return result immediately. Or not needed and for async can use action decorators with request success check?

	if (Game::EvaluateCondition(_Condition, Ctx.Session, &Ctx.pBrain->Blackboard.GetStorage()))
		return { EBTStatus::Succeeded, SelfIdx + 1 }; // NB: report immediate success if there is no child
	else
		return { EBTStatus::Failed, SkipIdx };
}
//---------------------------------------------------------------------

}
