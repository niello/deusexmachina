#include "StatusEffectLogic.h"
#include <Game/GameSession.h>
#include <Game/ECS/GameWorld.h>
#include <Character/StatsComponent.h>
#include <Character/CharacterStatLogic.h> // RemoveStatModifiers
#include <Scripting/LogicRegistry.h>
#include <Scripting/ScriptFragmentCache.h>
#include <Core/Application.h>
#include <Resources/ResourceManager.h>

namespace DEM::RPG
{

static void OnAggregatedMagnitudeChanged(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID);
static void OnSeparateMagnitudeChanged(Game::CGameSession& Session, CStatusEffectStack& Stack, CStatusEffectInstance& Instance, Game::HEntity OwnerID, float PrevMagnitude);

// Returns true if Src replaces Dest
static bool MergeValues(float& Dest, float Src, EStatusEffectNumMergePolicy Policy)
{
	switch (Policy)
	{
		case EStatusEffectNumMergePolicy::Sum:
		{
			Dest += Src;
			return false;
		}
		case EStatusEffectNumMergePolicy::Max:
		{
			if (Dest < Src)
			{
				Dest = Src;
				return true;
			}
			return false;
		}
		case EStatusEffectNumMergePolicy::Last:
		{
			Dest = Src;
			return true;
		}
	}

	return false;
}
//---------------------------------------------------------------------

static inline bool IsInstanceActive(const CStatusEffectInstance& Instance)
{
	return !Instance.SuspendBehaviourCounter && Instance.Magnitude > 0.f;
}
//---------------------------------------------------------------------

//???!!!store Vars in instance? not to rebuild each time
static void FillInstanceContext(Game::CGameVarStorage& Vars, const CStatusEffectInstance& Instance)
{
	Vars.Set("SourceCreature"_sid, Instance.SourceCreatureID);
	Vars.Set("SourceItemStack"_sid, Instance.SourceItemStackID);
	Vars.Set("SourceAbility"_sid, Instance.SourceAbilityID);
	Vars.Set("SourceStatusEffect"_sid, Instance.SourceStatusEffectID);

	// TODO: set tags to context?
}
//---------------------------------------------------------------------

static void RunBhvAggregated(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID,
	const CStatusEffectBehaviour& Bhv, Game::CGameVarStorage& Vars, float Magnitude)
{
	if (Magnitude <= 0.f) return;

	if (Stack.pAggregatedInstance)
		FillInstanceContext(Vars, *Stack.pAggregatedInstance);

	// TODO: pass and modify duration the same way? at least for separate?
	const auto MagnitudeHandle = Vars.Set("Magnitude"_sid, Magnitude);
	Game::ExecuteCommandList(Bhv.Commands, Session, &Vars);
	const float NewMagnitude = std::clamp(Vars.Get<float>(MagnitudeHandle, 0.f), 0.f, Stack.pEffectData->MaxAggregatedMagnitude);

	if (NewMagnitude != Magnitude)
	{
		if (NewMagnitude > Magnitude)
		{
			// Add to the newest active instance
			for (auto It = Stack.Instances.rbegin(); It != Stack.Instances.rend(); ++It)
			{
				auto& Instance = **It;
				if (IsInstanceActive(Instance))
				{
					Instance.Magnitude += (NewMagnitude - Magnitude);
					break;
				}
			}
		}
		else
		{
			// Subtract from oldest first
			float RemainingDiff = Magnitude - NewMagnitude;
			for (auto& Instance : Stack.Instances)
			{
				if (!IsInstanceActive(*Instance)) continue;

				if (Instance->Magnitude < RemainingDiff)
				{
					RemainingDiff -= Instance->Magnitude;
					Instance->Magnitude = 0.f;
				}
				else
				{
					Instance->Magnitude -= RemainingDiff;
					RemainingDiff = 0.f;
					break;
				}
			}

			// Can't happen because Magnitude is aggregated from active instances and NewMagnitude can't be < 0
			n_assert(RemainingDiff == 0.f);
		}

		OnAggregatedMagnitudeChanged(Session, Stack, OwnerID);
	}
}
//---------------------------------------------------------------------

static void RunBhvSeparate(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID,
	CStatusEffectInstance& Instance, const CStatusEffectBehaviour& Bhv, Game::CGameVarStorage& Vars)
{
	// Some behaviours may need to run on suspended or expired instances
	const float Magnitude = Instance.SuspendBehaviourCounter ? 0.f : Instance.Magnitude;

	FillInstanceContext(Vars, Instance);

	// TODO: pass and modify duration the same way?
	const auto MagnitudeHandle = Vars.Set("Magnitude"_sid, Magnitude);
	Game::ExecuteCommandList(Bhv.Commands, Session, &Vars);

	// The instance has already expired and can't be brought back. Magnitude changed by commands is not applied to it yet.
	if (Instance.Magnitude <= 0.f) return;

	const float NewMagnitude = std::max(Vars.Get<float>(MagnitudeHandle, 0.f), 0.f);

	if (NewMagnitude != Magnitude)
	{
		// Changing magnitude of a suspended instance is always a sign of an incorrect effect setup.
		// Commands see Magnitude 0 and can't resume suspended instances by altering it.
		n_assert(!Instance.SuspendBehaviourCounter);

		Instance.Magnitude = NewMagnitude;
		OnSeparateMagnitudeChanged(Session, Stack, Instance, OwnerID, Magnitude);
	}
}
//---------------------------------------------------------------------

static void RefreshModifiersWithMagnitude(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID, float Magnitude)
{
	auto* pWorld = Session.FindFeature<Game::CGameWorld>();
	if (!pWorld) return;

	auto* pStats = pWorld->FindComponent<Sh2::CStatsComponent>(OwnerID);
	if (!pStats) return;

	const auto EffectID = Stack.pEffectData->ID;

	Game::CGameVarStorage Vars;
	Vars.Set("StatusEffectOwner"_sid, OwnerID);
	Vars.Set("StatusEffectID"_sid, EffectID);
	Vars.Set("Magnitude"_sid, Magnitude);

	for (const auto& [StatID, Record] : Stack.ActiveMagnitudeStatModifiers)
	{
		auto* pStat = Meta::FindMember<CNumericStat>(*pStats, StatID);
		if (!pStat) continue;

		//???store sol::function in record instead of string?
		const float Value = Scripting::LuaCall<float>(Session.GetApp().ScriptFragments().Get(Record.FormulaStr, "Vars, Params"_sid), &Vars, Record.pParams);
		if (Value != Record.Value)
		{
			//!!!DBG TMP!
			const auto PrevValue = pStat->Get();

			// TODO: update existing modifier, don't send changed event if parameters are the same
			pStat->RemoveModifiers(EffectID);
			pStat->AddModifier(Record.Type, Value, EffectID, Record.Priority);

			//!!!DBG TMP!
			::Sys::Log("[SE] Effect '{}': Stat '{}' updated {} -> {}\n"_format(EffectID, StatID, PrevValue, pStat->Get()));
		}
	}
}
//---------------------------------------------------------------------

static void OnAggregatedMagnitudeChanged(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID)
{
	Stack.pAggregatedInstance = nullptr;

	float Magnitude = 0.f;
	for (const auto& Instance : Stack.Instances)
	{
		if (!IsInstanceActive(*Instance)) continue;

		if (Stack.pEffectData->MagnitudeAggregationPolicy == EStatusEffectNumMergePolicy::First)
		{
			Magnitude = Instance->Magnitude;
			break;
		}

		if (MergeValues(Magnitude, Instance->Magnitude, Stack.pEffectData->MagnitudeAggregationPolicy))
			Stack.pAggregatedInstance = Instance.get();
	}

	const float PrevMagnitude = std::exchange(Stack.AggregatedMagnitude, std::min(Magnitude, Stack.pEffectData->MaxAggregatedMagnitude));
	if (PrevMagnitude == Stack.AggregatedMagnitude) return;

	RefreshModifiersWithMagnitude(Session, Stack, OwnerID, Stack.AggregatedMagnitude);

	auto ItBhvs = Stack.pEffectData->Behaviours.find("OnMagnitudeChanged"_sid);
	if (ItBhvs != Stack.pEffectData->Behaviours.cend())
	{
		Game::CGameVarStorage Vars;
		Vars.Set("StatusEffectOwner"_sid, OwnerID);
		Vars.Set("StatusEffectID"_sid, Stack.pEffectData->ID);
		Vars.Set("PrevMagnitude"_sid, PrevMagnitude);

		// NB: an aggregated magnitude can change in subsequent commands
		for (const auto& Bhv : ItBhvs->second)
		{
			//!!!FIXME: duplicated Set, see inside RunBhvAggregated! needed for bhv condition!
			Vars.Set("Magnitude"_sid, Stack.AggregatedMagnitude);

			if (Game::EvaluateCondition(Bhv.Condition, Session, &Vars))
				RunBhvAggregated(Session, Stack, OwnerID, Bhv, Vars, Stack.AggregatedMagnitude);
		}
	}
}
//---------------------------------------------------------------------

static void OnSeparateMagnitudeChanged(Game::CGameSession& Session, CStatusEffectStack& Stack, CStatusEffectInstance& Instance, Game::HEntity OwnerID, float PrevMagnitude)
{
	const float NewMagnitude = Instance.SuspendBehaviourCounter ? 0.f : Instance.Magnitude;
	if (PrevMagnitude == NewMagnitude) return;

	RefreshModifiersWithMagnitude(Session, Stack, OwnerID, NewMagnitude);

	const auto& Effect = *Stack.pEffectData;
	auto ItBhvs = Effect.Behaviours.find("OnMagnitudeChanged"_sid);
	if (ItBhvs != Effect.Behaviours.cend())
	{
		Game::CGameVarStorage Vars;
		Vars.Set("StatusEffectOwner"_sid, OwnerID);
		Vars.Set("StatusEffectID"_sid, Effect.ID);
		Vars.Set("PrevMagnitude"_sid, PrevMagnitude);

		for (const auto& Bhv : ItBhvs->second)
		{
			// If the instance expired in previous commands, a nested call has already handled it
			if (NewMagnitude > 0.f && Instance.Magnitude <= 0.f) break;

			//!!!FIXME: duplicated Set, see inside RunBhvSeparate! needed for bhv condition!
			Vars.Set("Magnitude"_sid, NewMagnitude);

			if (Game::EvaluateCondition(Bhv.Condition, Session, &Vars))
				RunBhvSeparate(Session, Stack, OwnerID, Instance, Bhv, Vars);
		}
	}
}
//---------------------------------------------------------------------

static inline void OnMagnitudeChanged(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID, CStatusEffectInstance& Instance, float PrevValue)
{
	// Aggregated effects don't handle individual instance magnitude changes, only an aggregated value matters
	if (Stack.pEffectData->Aggregated)
		OnAggregatedMagnitudeChanged(Session, Stack, OwnerID);
	else
		OnSeparateMagnitudeChanged(Session, Stack, Instance, OwnerID, PrevValue);
}
//---------------------------------------------------------------------

bool Command_ApplyStatusEffect(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars)
{
	// Params are required because of an effect ID, vars - because of a target entity ID
	if (!pParams || !pVars) return false;

	auto* pWorld = Session.FindFeature<Game::CGameWorld>();
	if (!pWorld) return false;

	const CStrID ID = pParams->Get<CStrID>("ID"_sid, {});
	auto Rsrc = Session.GetApp().ResourceManager().RegisterResource<CStatusEffectData>(ID.CStr());
	if (!Rsrc) return false;

	const auto* pEffectData = Rsrc->ValidateObject<CStatusEffectData>();
	if (!pEffectData) return false;

	// TODO: use ResolveEntityID? to allow direct ID.
	const auto TargetVarID = pParams->Get<CStrID>("Target"_sid, "Target"_sid);
	const auto TargetEntityID = pVars->Get<Game::HEntity>(pVars->Find(TargetVarID), {});
	if (!TargetEntityID) return false;

	PStatusEffectInstance Instance(new CStatusEffectInstance());
	Instance->SourceCreatureID = pVars->Get<Game::HEntity>(pVars->Find("SourceCreature"_sid), {});
	Instance->SourceItemStackID = pVars->Get<Game::HEntity>(pVars->Find("SourceItemStack"_sid), {});
	Instance->SourceAbilityID = pVars->Get<CStrID>(pVars->Find("SourceAbility"_sid), {});
	Instance->SourceStatusEffectID = pVars->Get<CStrID>(pVars->Find("StatusEffectID"_sid), {});

	Data::CData TagsDesc;
	if (pParams->TryGet(TagsDesc, "Tags"_sid))
		ParamsFormat::Deserialize(TagsDesc, Instance->Tags);

	Data::CData ConditionDesc;
	if (pParams->TryGet(ConditionDesc, "ValidityCondition"_sid))
		ParamsFormat::Deserialize(ConditionDesc, Instance->ValidityCondition);

	Instance->Magnitude = Game::EvaluateCommandNumericValue(Session, pParams, pVars, "Magnitude"_sid, 1.f);
	Instance->RemainingTime = Game::EvaluateCommandNumericValue(Session, pParams, pVars, "Duration"_sid, STATUS_EFFECT_INFINITE);

	// NB: positive magnitude check is inside
	return AddStatusEffect(Session, *pWorld, TargetEntityID, *pEffectData, std::move(Instance));
}
//---------------------------------------------------------------------

bool Command_RemoveStatusEffects(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars)
{
	if (!pParams || !pVars) return false;

	auto* pWorld = Session.FindFeature<Game::CGameWorld>();
	if (!pWorld) return false;

	// TODO: use ResolveEntityID? to allow direct ID.
	const auto TargetVarID = pParams->Get<CStrID>("Target"_sid, "Target"_sid);
	const auto TargetEntityID = pVars->Get<Game::HEntity>(pVars->Find(TargetVarID), {});
	if (!TargetEntityID) return false;

	auto* pStatusEffectComponent = pWorld->FindOrAddComponent<CStatusEffectsComponent>(TargetEntityID);
	if (!pStatusEffectComponent) return false;

	if (const auto SourceStatusEffectVar = pParams->Get<CStrID>("SourceStatusEffect"_sid, {}))
	{
		if (const auto SourceStatusEffect = pVars->Get<CStrID>(pVars->Find(SourceStatusEffectVar), {}))
		{
			for (auto& [EffectID, Stack] : pStatusEffectComponent->Stacks)
			{
				for (size_t i = 0, Count = Stack.Instances.size(); i < Count; ++i)
				{
					auto* Instance = Stack.Instances[i].get();
					if (Instance->SourceStatusEffectID == SourceStatusEffect)
					{
						//!!!FIXME: CODE DUPLICATION!

						// Skip already expired instances
						if (Instance->Magnitude <= 0.f) continue;

						//!!!DBG TMP!
						::Sys::Log("[SE] Removed status effect instance '{}' on {}\n"_format(EffectID, TargetEntityID));

						const float PrevMagnitude = std::exchange(Instance->Magnitude, 0.f);

						if (!Instance->SuspendBehaviourCounter)
						{
							auto It = pStatusEffectComponent->Stacks.find(EffectID);
							if (It != pStatusEffectComponent->Stacks.cend())
								OnMagnitudeChanged(Session, It->second, TargetEntityID, *Instance, PrevMagnitude);
						}
					}
				}
			}

			return true;
		}
	}

	// TODO: (WithTags [...] WithoutTags [...]) / (ID [...])
	NOT_IMPLEMENTED;
	return false;
}
//---------------------------------------------------------------------

bool Command_ModifyStatusEffectMagnitude(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars)
{
	if (!pVars) return false;

	const auto MagnitudeHandle = pVars->Find("Magnitude"_sid);
	float Magnitude;
	if (!pVars->TryGet(MagnitudeHandle, Magnitude)) return false;

	const auto Amount = Game::EvaluateCommandNumericValue(Session, pParams, pVars, "Amount"_sid, 1.f);

	enum class EOp { Mul, Add, Set };
	const EOp Op = Game::EvaluateCommandValue(pParams, "Op"_sid, EOp::Add);
	switch (Op)
	{
		case EOp::Mul: Magnitude *= Amount; break;
		case EOp::Add: Magnitude += Amount; break;
		case EOp::Set: Magnitude = Amount; break;
	}

	//!!!DBG TMP!
	::Sys::Log("[SE] Command_ModifyStatusEffectMagnitude: {} -> {}\n"_format(pVars->Get<float>(MagnitudeHandle), Magnitude));

	pVars->Set(MagnitudeHandle, Magnitude);

	return true;
}
//---------------------------------------------------------------------

static bool MergeStatusEffectInstances(const CStatusEffectData& Effect, CStatusEffectInstance& Dest, CStatusEffectInstance& Src)
{
	if (Effect.SourceMergePolicy == EStatusEffectSetMergePolicy::FullMatch)
	{
		if (Dest.SourceCreatureID != Src.SourceCreatureID ||
			Dest.SourceItemStackID != Src.SourceItemStackID ||
			Dest.SourceAbilityID != Src.SourceAbilityID ||
			Dest.SourceStatusEffectID != Src.SourceStatusEffectID)
		{
			return false;
		}
	}

	if (Effect.TagMergePolicy == EStatusEffectSetMergePolicy::FullMatch && Dest.Tags != Src.Tags)
		return false;

	switch (Effect.SourceMergePolicy)
	{
		case EStatusEffectSetMergePolicy::All:
		{
			// Not exactly "All" but somewhat close
			if (!Dest.SourceCreatureID) Dest.SourceCreatureID = Src.SourceCreatureID;
			if (!Dest.SourceItemStackID) Dest.SourceItemStackID = Src.SourceItemStackID;
			if (!Dest.SourceAbilityID) Dest.SourceAbilityID = Src.SourceAbilityID;
			if (!Dest.SourceStatusEffectID) Dest.SourceStatusEffectID = Src.SourceStatusEffectID;
			break;
		}
		case EStatusEffectSetMergePolicy::Matching:
		{
			if (Dest.SourceCreatureID != Src.SourceCreatureID) Dest.SourceCreatureID = {};
			if (Dest.SourceItemStackID != Src.SourceItemStackID) Dest.SourceItemStackID = {};
			if (Dest.SourceAbilityID != Src.SourceAbilityID) Dest.SourceAbilityID = {};
			if (Dest.SourceStatusEffectID != Src.SourceStatusEffectID) Dest.SourceStatusEffectID = {};
			break;
		}
		case EStatusEffectSetMergePolicy::Last:
		{
			Dest.SourceCreatureID = Src.SourceCreatureID;
			Dest.SourceItemStackID = Src.SourceItemStackID;
			Dest.SourceAbilityID = Src.SourceAbilityID;
			Dest.SourceStatusEffectID = Src.SourceStatusEffectID;
			break;
		}
	}

	switch (Effect.TagMergePolicy)
	{
		case EStatusEffectSetMergePolicy::All:
		{
			Dest.Tags.merge(std::move(Src.Tags));
			break;
		}
		case EStatusEffectSetMergePolicy::Matching:
		{
			Algo::InplaceIntersection(Dest.Tags, Src.Tags);
			break;
		}
		case EStatusEffectSetMergePolicy::Last:
		{
			Dest.Tags = std::move(Src.Tags);
			break;
		}
	}

	MergeValues(Dest.RemainingTime, Src.RemainingTime, Effect.DurationMergePolicy);
	MergeValues(Dest.Magnitude, Src.Magnitude, Effect.MagnitudeMergePolicy);

	return true;
}
//---------------------------------------------------------------------

static void AddSuspensionFromTag(CStatusEffectInstance& Instance, CStrID Tag, const CStatusEffectData& Effect, const CStatusEffectsComponent& Component)
{
	auto It = Component.SuspendedTags.find(Tag);
	if (It == Component.SuspendedTags.cend()) return;

	if (It->second.Behaviour)
	{
		Instance.SuspendBehaviourCounter += It->second.Behaviour;
		if (Effect.SuspendBehaviourTags.contains(Tag))
			--Instance.SuspendBehaviourCounter;
	}

	if (It->second.Lifetime)
	{
		Instance.SuspendLifetimeCounter += It->second.Lifetime;
		if (Effect.SuspendLifetimeTags.contains(Tag))
			--Instance.SuspendLifetimeCounter;
	}
}
//---------------------------------------------------------------------

static void ToggleSuspensionFromEffect(Game::CGameSession& Session, CStatusEffectsComponent& Component, Game::HEntity OwnerID, const CStatusEffectData& Effect, bool Enable)
{
	const int32_t Mod = Enable ? 1 : -1;

	for (const CStrID Tag : Effect.SuspendBehaviourTags)
	{
		Component.SuspendedTags[Tag].Behaviour += Mod;

		for (auto& [ID, Stack] : Component.Stacks)
		{
			// An effect doesn't suspend itself
			if (Effect.ID == ID) continue;

			bool AggregatedMagnitudeChanged = false;
			const bool HasTag = Stack.pEffectData->Tags.contains(Tag);
			for (size_t i = 0, Count = Stack.Instances.size(); i < Count; ++i)
			{
				auto* Instance = Stack.Instances[i].get();
				if (!HasTag && !Instance->Tags.contains(Tag)) continue;

				const bool WasSuspended = Instance->SuspendBehaviourCounter;
				Instance->SuspendBehaviourCounter += Mod;
				const bool IsSuspended = Instance->SuspendBehaviourCounter;

				// Suspended instance magnitude is effectively 0, must treat suspension state changes as magnitude changes
				if (WasSuspended != IsSuspended && Instance->Magnitude > 0.f)
				{
					if (Stack.pEffectData->Aggregated)
						AggregatedMagnitudeChanged = true;
					else
						OnSeparateMagnitudeChanged(Session, Stack, *Instance, OwnerID, WasSuspended ? 0.f : Instance->Magnitude);
				}
			}

			if (AggregatedMagnitudeChanged)
				OnAggregatedMagnitudeChanged(Session, Stack, OwnerID);
		}
	}

	for (const CStrID Tag : Effect.SuspendLifetimeTags)
	{
		Component.SuspendedTags[Tag].Lifetime += Mod;

		for (auto& [ID, Stack] : Component.Stacks)
		{
			// An effect doesn't suspend itself
			if (Effect.ID == ID) continue;

			const bool HasTag = Stack.pEffectData->Tags.contains(Tag);
			for (auto& Instance : Stack.Instances)
				if (HasTag || Instance->Tags.contains(Tag))
					Instance->SuspendLifetimeCounter += Mod;
		}
	}
}
//---------------------------------------------------------------------

// These behaviours are executed on the stack level, without instances and magnitude
static void RunStackLevelBehaviour(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::CGameVarStorage& Vars, CStrID ID)
{
	auto& Effect = *Stack.pEffectData;
	auto ItBhvs = Effect.Behaviours.find(ID);
	if (ItBhvs == Effect.Behaviours.cend()) return;

	const auto StatusEffectIDHandle = Vars.Set("StatusEffectID"_sid, Effect.ID);
	Vars.Set("Magnitude"_sid, 0.f);

	for (const auto& Bhv : ItBhvs->second)
		if (Game::EvaluateCondition(Bhv.Condition, Session, &Vars))
			Game::ExecuteCommandList(Bhv.Commands, Session, &Vars);

	//???TODO: clear Vars from stack vars?
	Vars.Erase(StatusEffectIDHandle);
}
//---------------------------------------------------------------------

// Instances can be executing their commands right now, so they are not deleted until the next update
static void ExpireInstances(CStatusEffectStack& Stack)
{
	for (auto& Instance : Stack.Instances)
		Instance->Magnitude = 0.f;
}
//---------------------------------------------------------------------

bool AddStatusEffect(Game::CGameSession& Session, Game::CGameWorld& World, Game::HEntity TargetID, const CStatusEffectData& Effect, PStatusEffectInstance&& Instance)
{
	// Magnitude of each active instance must be greater than zero. Simply don't use magnitude value in formulas if you need not.
	// Infinite duration is STATUS_EFFECT_INFINITE, other values are treated as an explicit duration.
	if (Instance->Magnitude <= 0.f || Instance->RemainingTime <= 0.f) return false;

	auto* pStatusEffectComponent = World.FindOrAddComponent<CStatusEffectsComponent>(TargetID);
	if (!pStatusEffectComponent) return false;

	// Remove additional instance tags that duplicate common effect tags
	Algo::InplaceDifference(Instance->Tags, Effect.Tags);

	// Check for tag-based immunities
	if (auto* pStats = World.FindComponent<const Sh2::CStatsComponent>(TargetID))
	{
		for (const CStrID Tag : Effect.Tags)
		{
			auto It = pStats->TagImmunity.find(Tag);
			if (It != pStats->TagImmunity.cend() && It->second.Get())
				return false;
		}
		for (const CStrID Tag : Instance->Tags)
		{
			auto It = pStats->TagImmunity.find(Tag);
			if (It != pStats->TagImmunity.cend() && It->second.Get())
				return false;
		}
	}

	Game::CGameVarStorage Vars;
	Vars.Set("StatusEffectOwner"_sid, TargetID);
	FillInstanceContext(Vars, *Instance);
	if (!Game::EvaluateCondition(Instance->ValidityCondition, Session, &Vars)) return false;

	auto [ItStack, IsNewStack] = pStatusEffectComponent->Stacks.try_emplace(Effect.ID);
	auto& Stack = ItStack->second;

	n_assert_dbg(IsNewStack == Stack.Instances.empty());

	if (IsNewStack)
	{
		Stack.pEffectData = &Effect;

		// NB: a new stack is not in the list yet, and it is intentional
		ToggleSuspensionFromEffect(Session, *pStatusEffectComponent, TargetID, Effect, true);
	}
	else
	{
		// Try merging a new instance into an existing one if allowed
		if (Effect.AllowMerge)
		{
			for (auto& ExistingInstance : Stack.Instances)
			{
				// Skip already expired instances
				if (ExistingInstance->Magnitude <= 0.f) continue;

				const float PrevMagnitude = ExistingInstance->Magnitude;
				if (MergeStatusEffectInstances(Effect, *ExistingInstance, *Instance))
				{
					if (!ExistingInstance->SuspendBehaviourCounter)
						OnMagnitudeChanged(Session, Stack, TargetID, *ExistingInstance, PrevMagnitude);
					return true;
				}
			}
		}

		// Choose between existing and the new instance if the stacking policy requires it
		switch (Effect.StackPolicy)
		{
			// case EStatusEffectStackPolicy::Stack: do nothing, just add a new instance
			case EStatusEffectStackPolicy::Discard:
			{
				for (const auto& ExistingInstance : Stack.Instances)
					if (ExistingInstance->Magnitude > 0.f)
						return false;

				break;
			}
			case EStatusEffectStackPolicy::Replace:
			{
				ExpireInstances(Stack);
				break;
			}
			case EStatusEffectStackPolicy::KeepLongest:
			{
				for (const auto& ExistingInstance : Stack.Instances)
					if (ExistingInstance->Magnitude > 0.f && ExistingInstance->RemainingTime > Instance->RemainingTime)
						return false;

				ExpireInstances(Stack);
				break;
			}
			case EStatusEffectStackPolicy::KeepStrongest:
			{
				for (const auto& ExistingInstance : Stack.Instances)
					if (ExistingInstance->Magnitude > Instance->Magnitude)
						return false;

				ExpireInstances(Stack);
				break;
			}
		}
	}

	// Init suspension counters for a new instance according to currently suspended tags
	for (const CStrID Tag : Effect.Tags)
		AddSuspensionFromTag(*Instance, Tag, Effect, *pStatusEffectComponent);
	for (const CStrID Tag : Instance->Tags)
		AddSuspensionFromTag(*Instance, Tag, Effect, *pStatusEffectComponent);

	// Zero out magnitude when expiration condition is met. This effectively invalidates an instance.
	if (const auto* pConditions = Session.FindFeature<Game::CLogicRegistry>())
	{
		if (auto* pCondition = pConditions->FindCondition(Instance->ValidityCondition.Type))
		{
			const bool AllChangesCovered = pCondition->SubscribeRelevantEvents(Instance->ConditionSubs, { Instance->ValidityCondition, Session, &Vars },
				[pInstance = Instance.get(), &Session, &World, EffectID = Effect.ID, TargetID](std::unique_ptr<Game::CGameVarStorage>& EventVars)
			{
				// Skip already expired instances
				if (pInstance->Magnitude <= 0.f) return;

				if (!EventVars) EventVars = std::make_unique<Game::CGameVarStorage>();
				EventVars->Set("SourceCreature"_sid, pInstance->SourceCreatureID);
				EventVars->Set("SourceItemStack"_sid, pInstance->SourceItemStackID);

				if (!Game::EvaluateCondition(pInstance->ValidityCondition, Session, EventVars.get()))
				{
					const float PrevMagnitude = std::exchange(pInstance->Magnitude, 0.f);

					if (!pInstance->SuspendBehaviourCounter)
					{
						// NB: a component can be moved in memory, but it always exists while its instance is subscribed
						auto& Stacks = World.FindComponent<CStatusEffectsComponent>(TargetID)->Stacks;
						auto It = Stacks.find(EffectID);
						if (It != Stacks.cend())
							OnMagnitudeChanged(Session, It->second, TargetID, *pInstance, PrevMagnitude);
					}
				}
			});

			// Fall back to checking each frame
			if (!AllChangesCovered) Instance->ConditionSubs.clear();
		}
	}

	// Add a new instance
	Stack.Instances.push_back(std::move(Instance));

	//!!!DBG TMP!
	::Sys::Log("[SE] Applied status effect '{}' on {}\n"_format(Effect.ID, TargetID));

	if (IsNewStack)
		RunStackLevelBehaviour(Session, Stack, Vars, "OnAdded"_sid);

	// NB: must be called for a suspended-behaviour instance too, because it could replace an active one
	OnMagnitudeChanged(Session, Stack, TargetID, *Stack.Instances.back(), 0.f);

	return true;
}
//---------------------------------------------------------------------

void RunStatusEffectBehaviour(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID, const CStatusEffectBehaviour& Bhv, Game::CGameVarStorage& Vars)
{
	if (!Game::EvaluateCondition(Bhv.Condition, Session, &Vars)) return;

	if (Bhv.Params) Vars.Load(*Bhv.Params);

	if (Stack.pEffectData->Aggregated)
		RunBhvAggregated(Session, Stack, OwnerID, Bhv, Vars, Stack.AggregatedMagnitude);
	else
		for (size_t i = 0, Count = Stack.Instances.size(); i < Count; ++i)
			if (IsInstanceActive(*Stack.Instances[i]))
				RunBhvSeparate(Session, Stack, OwnerID, *Stack.Instances[i], Bhv, Vars);
}
//---------------------------------------------------------------------

static void RemoveExpiredInstances(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID, Game::CGameVarStorage& Vars)
{
	bool AggregatedMagnitudeChanged = false;
	for (size_t i = 0, Count = Stack.Instances.size(); i < Count; /**/)
	{
		auto& Instance = *Stack.Instances[i];
		if (Instance.Magnitude <= 0.f)
		{
			Stack.Instances.erase(Stack.Instances.begin() + i);
			--Count;
		}
		else if (Instance.ConditionSubs.empty() && !Game::EvaluateCondition(Instance.ValidityCondition, Session, &Vars))
		{
			// Must check condition that has no subscriptions each frame. If a part of a condition can't rely on signals, all subs are dropped.
			const float PrevMagnitude = std::exchange(Instance.Magnitude, 0.f);
			if (!Instance.SuspendBehaviourCounter)
			{
				if (Stack.pEffectData->Aggregated)
					AggregatedMagnitudeChanged = true;
				else
					OnSeparateMagnitudeChanged(Session, Stack, Instance, OwnerID, PrevMagnitude);
			}

			Stack.Instances.erase(Stack.Instances.begin() + i);
			--Count;
		}
		else
		{
			++i;
		}
	}

	if (AggregatedMagnitudeChanged)
		OnAggregatedMagnitudeChanged(Session, Stack, OwnerID);
}
//---------------------------------------------------------------------

static void TickInstanceRemainingTimes(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID, float dt, size_t Count)
{
	bool AggregatedMagnitudeChanged = false;
	for (size_t i = 0; i < Count; /**/)
	{
		auto& Instance = *Stack.Instances[i];
		if (!Instance.SuspendLifetimeCounter)
		{
			if (Instance.RemainingTime <= dt)
			{
				//!!!DBG TMP!
				::Sys::Log("[SE] Expired (timeout) status effect instance '{}' on {}\n"_format(Stack.pEffectData->ID, OwnerID));

				const float PrevMagnitude = std::exchange(Instance.Magnitude, 0.f);
				if (!Instance.SuspendBehaviourCounter)
				{
					if (Stack.pEffectData->Aggregated)
						AggregatedMagnitudeChanged = true;
					else
						OnSeparateMagnitudeChanged(Session, Stack, Instance, OwnerID, PrevMagnitude);
				}

				Stack.Instances.erase(Stack.Instances.begin() + i);
				--Count;
				continue;
			}

			Instance.RemainingTime -= dt;
		}

		Instance.Time += dt;
		++i;
	}

	if (AggregatedMagnitudeChanged)
		OnAggregatedMagnitudeChanged(Session, Stack, OwnerID);
}
//---------------------------------------------------------------------

static size_t CalcTimeTriggerActivationCount(float PrevTime, float dt, float Delay, float Period)
{
	const float NewTime = PrevTime + dt;
	const bool WaitFirstTick = ((!PrevTime && !Delay) || PrevTime < Delay);

	if (Period <= 0.f)
		return WaitFirstTick && Delay <= NewTime; // will return 1 or 0

	float NextTickTime = WaitFirstTick ? Delay : (PrevTime + Period - std::fmodf(PrevTime - Delay, Period));
	size_t TickCount = 0;
	while (NextTickTime <= NewTime)
	{
		++TickCount;
		NextTickTime += Period;
	}
	return TickCount;
}
//---------------------------------------------------------------------

static void RunOnTimeBehaviour(Game::CGameSession& Session, CStatusEffectStack& Stack, Game::HEntity OwnerID,
	const CStatusEffectBehaviour& Bhv, Game::CGameVarStorage& Vars, float dt, size_t Count)
{
	// Can't process OnTime trigger without params
	n_assert(Bhv.Params);
	if (!Bhv.Params) return;

	if (!Game::EvaluateCondition(Bhv.Condition, Session, &Vars)) return;

	Vars.Load(*Bhv.Params);

	const float Delay = Bhv.Params->Get<float>("Delay"_sid, 0.f);
	const float Period = Bhv.Params->Get<float>("Period"_sid, 0.f);

	if (Stack.pEffectData->Aggregated)
	{
		// Tick processing requires special aggregation logic
		float Magnitude = 0.f;
		for (size_t i = 0; i < Count; ++i)
		{
			const auto* Instance = Stack.Instances[i].get();
			if (!IsInstanceActive(*Instance)) continue;

			const auto ActivationCount = CalcTimeTriggerActivationCount(Instance->Time, dt, Delay, Period);
			if (!ActivationCount) continue;

			const float InstanceMagnitude = Instance->Magnitude * static_cast<float>(ActivationCount);

			if (Stack.pEffectData->MagnitudeAggregationPolicy == EStatusEffectNumMergePolicy::First)
			{
				Magnitude = InstanceMagnitude;
				break;
			}

			MergeValues(Magnitude, InstanceMagnitude, Stack.pEffectData->MagnitudeAggregationPolicy);
		}

		// NB: MaxAggregatedMagnitude is not applied here. Multiple ticks of the same instance may be aggregated.
		RunBhvAggregated(Session, Stack, OwnerID, Bhv, Vars, Magnitude);
	}
	else
	{
		for (size_t i = 0; i < Count; ++i)
		{
			auto* Instance = Stack.Instances[i].get();
			const auto ActivationCount = CalcTimeTriggerActivationCount(Instance->Time, dt, Delay, Period);
			for (size_t Tick = 0; Tick < ActivationCount && IsInstanceActive(*Instance); ++Tick)
				RunBhvSeparate(Session, Stack, OwnerID, *Instance, Bhv, Vars);
		}
	}
}
//---------------------------------------------------------------------

void UpdateStatusEffects(Game::CGameSession& Session, Game::CGameWorld& World, float dt)
{
	// Tick logic requires dt > 0, or the same tick might happen multiple times
	if (dt <= 0.f) return;

	World.ForEachComponent<CStatusEffectsComponent>([&Session, &World, dt](auto EntityID, CStatusEffectsComponent& StatusEffects)
	{
		//???!!!store Vars in stack? or even in instance? not to rebuild each time
		Game::CGameVarStorage Vars;
		Vars.Set("StatusEffectOwner"_sid, EntityID);

		//!!!FIXME: adding stacks in commands inside the loop can invalidate iteration!

		for (auto ItStack = StatusEffects.Stacks.begin(); ItStack != StatusEffects.Stacks.end(); /**/)
		{
			auto& [ID, Stack] = *ItStack;
			const auto& Effect = *Stack.pEffectData;

			Vars.Set("StatusEffectID"_sid, Effect.ID);

			// Remove instances expired by conditions or magnitude before further processing
			RemoveExpiredInstances(Session, Stack, EntityID, Vars);

			// Time starts to pass for instances added by the commands below only from the next update
			if (const size_t Count = Stack.Instances.size())
			{
				// Trigger OnTime behaviours on this stack
				auto ItBhvs = Effect.Behaviours.find("OnTime"_sid);
				if (ItBhvs != Effect.Behaviours.cend())
					for (const auto& Bhv : ItBhvs->second)
						RunOnTimeBehaviour(Session, Stack, EntityID, Bhv, Vars, dt, Count);

				// Advance instance time and remove instances expired by time
				TickInstanceRemainingTimes(Session, Stack, EntityID, dt, Count);
			}

			// Remove totally expired status effect stacks
			if (Stack.Instances.empty())
			{
				//!!!DBG TMP!
				::Sys::Log("[SE] Removed status effect '{}' on {}\n"_format(Effect.ID, EntityID));

				// NB: effects spawned by this effect are not removed, use validity condition for it
				RunStackLevelBehaviour(Session, Stack, Vars, "OnRemoved"_sid);
				RemoveStatModifiers(World, EntityID, Effect.ID);
				ItStack = StatusEffects.Stacks.erase(ItStack);
				ToggleSuspensionFromEffect(Session, StatusEffects, EntityID, Effect, false);
			}
			else
			{
				++ItStack;
			}
		}
	});
}
//---------------------------------------------------------------------

bool AddNumericStatModifierFromStatusEffect(DEM::Game::CGameSession& Session, const Data::CParams& Params, DEM::Game::CGameVarStorage& Vars, CStrID EffectID)
{
	auto* pWorld = Session.FindFeature<Game::CGameWorld>();
	if (!pWorld) return false;

	const auto OwnerID = Vars.Get<Game::HEntity>(Vars.Find("StatusEffectOwner"_sid), {});
	if (!OwnerID) return false;

	const CStrID StatID = Params.Get<CStrID>("Stat"_sid, {});
	if (!StatID) return false;

	auto* pStats = pWorld->FindComponent<Sh2::CStatsComponent>(OwnerID);
	if (!pStats) return false;

	auto* pStatusEffects = pWorld->FindComponent<CStatusEffectsComponent>(OwnerID);
	if (!pStatusEffects) return false;

	auto ItStack = pStatusEffects->Stacks.find(EffectID);
	if (ItStack == pStatusEffects->Stacks.cend()) return false;
	auto& Stack = ItStack->second;

	// Multi-instance effects without aggregation can't manage modifiers because all instances share the same source ID
	n_assert(Stack.pEffectData->Aggregated || std::count_if(Stack.Instances.cbegin(), Stack.Instances.cend(), [](const auto& Instance) { return Instance->Magnitude > 0.f; }) <= 1);

	const auto Priority = static_cast<U16>(Params.Get<int>("Priority"_sid, 0));
	const auto Value = Game::EvaluateCommandNumericValue(Session, &Params, &Vars, "Value"_sid, 1.f);
	const auto Type = Game::EvaluateCommandValue(&Params, "Type"_sid, EModifierType::Add);

	//???get from CCharacterSheet instead of metadata? need to improve stat architecture!
	auto* pStat = Meta::FindMember<CNumericStat>(*pStats, StatID);
	if (!pStat) return false;

	//!!!DBG TMP!
	const auto PrevValue = pStat->Get();

	// TODO: update existing modifier, don't send changed event if parameters are the same
	pStat->RemoveModifiers(EffectID);
	pStat->AddModifier(Type, Value, EffectID, Priority);

	//!!!DBG TMP!
	::Sys::Log("[SE] Effect '{}': Stat '{}' modified {} -> {}\n"_format(EffectID, StatID, PrevValue, pStat->Get()));

	const auto Formula = Scripting::GetLuaCode(Params.FindValue("Value"_sid));
	if (Formula && Formula.ToStringView().find("Vars.Magnitude") != std::string_view::npos)
		Stack.ActiveMagnitudeStatModifiers.insert_or_assign(StatID, CStatusEffectStack::CStatModifier{ Formula, &Params, Type, Value, Priority });
	else
		Stack.ActiveMagnitudeStatModifiers.erase(StatID);

	return true;
}
//---------------------------------------------------------------------

}
