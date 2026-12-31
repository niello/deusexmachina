#pragma once
#include <Core/Object.h>
#include <Game/ECS/Entity.h>
#include <Scripting/Condition.h>
#include <Scripting/CommandList.h>
#include <Data/Metadata.h>

// An effect that affects character stats or state

namespace DEM::RPG
{
constexpr float STATUS_EFFECT_INFINITE = std::numeric_limits<float>::infinity();

using PStatusEffectInstance = std::unique_ptr<struct CStatusEffectInstance>;
enum class EModifierType : U8;

enum class EStatusEffectNumMergePolicy : U8
{
	Sum,   // Sum of 2 values
	Max,   // Maximum of 2 values
	First, // Older value
	Last   // Newer value
};

enum class EStatusEffectSetMergePolicy : U8
{
	All,      // Set union (both subsets)
	Matching, // Set intersection (only equal elements)
	First,    // Older value
	Last,     // Newer value
	FullMatch // If values are not equal, merging fails
};

enum class EStatusEffectStackPolicy : U8
{
	Stack,        // Add a new instance
	Discard,      // Discard new instance
	Replace,      // Discard existing instances
	KeepLongest,  // Keep an instance with greater remaining duration
	KeepStrongest // Keep an instance with greater magnitude
};

struct CStatusEffectBehaviour
{
	Data::PParams        Params;
	Game::CConditionData Condition;
	Game::CCommandList   Commands;
};

DEM_META_BEGIN(CStatusEffectBehaviour)
	DEM_FIELD(Params)
	DEM_FIELD(Condition)
	DEM_FIELD(Commands)
DEM_META_END

class CStatusEffectData : public Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

public:

	CStrID           ID;
	std::set<CStrID> Tags;
	std::set<CStrID> SuspendBehaviourTags; // What effect must temporarily stop affecting the world
	std::set<CStrID> SuspendLifetimeTags;  // What effects must temporarily stop counting time to expire

	std::map<CStrID, std::vector<CStatusEffectBehaviour>> Behaviours;
	// - parametrized, like Health < 0.25 * TargetSheet.MaxHP
	// - if trigger is condition, it can subscribe an event with existing mechanism! or is trigger / condition a decorator too?
	// - trigger that has no event to react must be checked every frame? is it one of trigger types?
	//!!!need a list of trigger types (IDs)! Maybe use vector indexed by enum? Skip where command list is empty. How to deserialize?! Key = enum element name!
	//!!!try using command list in weapon/attack/ability/equipment first!

	// Stacking and aggregation parameters
	EStatusEffectStackPolicy    StackPolicy = EStatusEffectStackPolicy::Stack;
	EStatusEffectNumMergePolicy MagnitudeAggregationPolicy = EStatusEffectNumMergePolicy::Sum;
	float                       MaxAggregatedMagnitude = std::numeric_limits<float>::max(); //???apply to instances when no aggregation?
	bool                        Aggregated = true;

	// Merging parameters
	EStatusEffectNumMergePolicy MagnitudeMergePolicy = EStatusEffectNumMergePolicy::Sum;
	EStatusEffectNumMergePolicy DurationMergePolicy = EStatusEffectNumMergePolicy::Sum;
	EStatusEffectSetMergePolicy SourceMergePolicy = EStatusEffectSetMergePolicy::FullMatch;
	EStatusEffectSetMergePolicy TagMergePolicy = EStatusEffectSetMergePolicy::FullMatch;
	//float                       MaxInstanceDuration = STATUS_EFFECT_INFINITE;
	bool                        AllowMerge = true;

	// is hostile, is source known to target - or per command list or even per command? e.g. attack may not be a status effect but may use commands?
	// - each command can be hostile or not depending on the actual effect
	// - effect-applying command delegates hostility to the child effect, and it can apply it even at "on started/applied"
	//???use tags?

	// show in UI, icon, text with named param placeholders etc
	// UI name, desc, tooltip, possibly with hyperlinks

	//???precalculated CGameVarStorage context for commands? Can use same merge policy as tags, just rename it.

	void OnPostLoad()
	{
		Tags.insert(ID);
	}
};

DEM_META_BEGIN(CStatusEffectData)
	DEM_FIELD(ID)
	DEM_FIELD(Tags)
	DEM_FIELD(SuspendBehaviourTags)
	DEM_FIELD(SuspendLifetimeTags)
	DEM_FIELD(Behaviours)
	DEM_FIELD(StackPolicy)
	DEM_FIELD(MagnitudeAggregationPolicy)
	DEM_FIELD(MaxAggregatedMagnitude)
	DEM_FIELD(Aggregated)
	DEM_FIELD(MagnitudeMergePolicy)
	DEM_FIELD(DurationMergePolicy)
	DEM_FIELD(SourceMergePolicy)
	DEM_FIELD(TagMergePolicy)
	DEM_FIELD(AllowMerge)
DEM_META_END

struct CStatusEffectInstance
{
	Game::HEntity                    SourceCreatureID;
	Game::HEntity                    SourceItemStackID;
	CStrID                           SourceAbilityID;
	CStrID                           SourceStatusEffectID;        // An effect must be applied by another "parent"/"source" effect

	std::set<CStrID>                 Tags;                        // Instances can have additional tags besides effect (stack) tags

	Game::CConditionData             ValidityCondition;           // As soon as it is false, an instance expires
	std::vector<Events::CConnection> ConditionSubs;

	float                            RemainingTime = STATUS_EFFECT_INFINITE;
	float                            Time = 0.f;
	float                            Magnitude = 0.f;             // When it drops to zero, an instance expires

	U8                               SuspendBehaviourCounter = 0; // While > 0, behaviours are not triggered and magnitude isn't contributed to the stack
	U8                               SuspendLifetimeCounter = 0;  // While > 0, an instance doesn't expire by time, but its behaviours still run, including OnTime

	//???position where an effect was applied, if applicable. E.g. for periodic blood leaking VFX. or custom var storage?
	//!!!in a custom var storage could store most of context info - sources etc!
};

struct CStatusEffectStack
{
	struct CStatModifier
	{
		CStrID               FormulaStr; //!!!could cache sol::function!
		const Data::CParams* pParams;
		EModifierType        Type;
		float                Value;
		U16                  Priority;
	};

	const CStatusEffectData*           pEffectData = nullptr; //???strong ptr? if resource, must have refcount anyway
	std::vector<PStatusEffectInstance> Instances; // Pointer to an instance must be stable, it can be captured in condition callbacks. Commands can add instances during iteration.
	std::map<CStrID, CStatModifier>    ActiveMagnitudeStatModifiers;
	float                              AggregatedMagnitude = 0.f;
	const CStatusEffectInstance*       pAggregatedInstance = nullptr; // None when aggregated from multiple instances

	//???precalculated CGameVarStorage context for commands?
};

struct CStatusEffectsComponent
{
	struct CSuspendCounters
	{
		uint32_t Behaviour = 0;
		uint32_t Lifetime = 0;
	};

	std::map<CStrID, CStatusEffectStack> Stacks;
	std::map<CStrID, CSuspendCounters>   SuspendedTags;

	CStatusEffectsComponent() = default;
	CStatusEffectsComponent(CStatusEffectsComponent&&) noexcept = default;
	CStatusEffectsComponent& operator =(CStatusEffectsComponent&&) noexcept = default;
};

}
