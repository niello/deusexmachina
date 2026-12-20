#pragma once
#include <Resources/Resource.h>
#include <Resources/ResourceManager.h>
#include <Resources/DataAssetLoaderHRD.h>
#include <Data/SerializeToParams.h>
#include <Data/Metadata.h>
#include <sol/sol.hpp>

// An archetype is a set of rules that defines specifics of a type of an RPG entity,
// typically a character or a creature. These specifics may include presence and limits
// of certain stats, formulas for secondary stats, list of body parts or hit zones etc.

namespace Resources
{
	class CArchetypeLoader;
}

namespace DEM::Scripting
{
	class CScriptFragmentCache;
}

namespace DEM::RPG
{

enum class ERoundingRule : U8
{
	None,
	Floor,
	Ceil,
	Nearest
};

struct CNumericStatDefinition
{
	sol::function Formula; //???!!!can / should cache here?
	CStrID        FormulaStr;
	float         DefaultBaseValue = 0.f;
	float         MinBaseValue = std::numeric_limits<float>::lowest();
	float         MaxBaseValue = std::numeric_limits<float>::max();
	float         MinFinalValue = std::numeric_limits<float>::lowest();
	float         MaxFinalValue = std::numeric_limits<float>::max();
	ERoundingRule RoundingRule = ERoundingRule::None;
};

DEM_META_BEGIN(CNumericStatDefinition)
	DEM_FIELD(FormulaStr)
	DEM_FIELD(DefaultBaseValue)
	DEM_FIELD(MinBaseValue)
	DEM_FIELD(MaxBaseValue)
	DEM_FIELD(MinFinalValue)
	DEM_FIELD(MaxFinalValue)
	DEM_FIELD(RoundingRule)
DEM_META_END

struct CBoolStatDefinition
{
	bool DefaultValue = false;
	// no formula, can't come up with an idea of its usage now
	// inverted name for scripts and facade value getter - for cases like IsNotCursed -> IsCursed
};

DEM_META_BEGIN(CBoolStatDefinition)
	DEM_FIELD(DefaultValue)
DEM_META_END

class CArchetype : public DEM::Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

public:

	Resources::CResourceRef<CArchetype>     BaseArchetype;

	std::unique_ptr<CNumericStatDefinition> Strength;
	std::unique_ptr<CNumericStatDefinition> Constitution;
	std::unique_ptr<CNumericStatDefinition> Dexterity;
	std::unique_ptr<CNumericStatDefinition> Perception;
	std::unique_ptr<CNumericStatDefinition> Erudition;
	std::unique_ptr<CNumericStatDefinition> Learnability;
	std::unique_ptr<CNumericStatDefinition> Charisma;
	std::unique_ptr<CNumericStatDefinition> Willpower;

	std::unique_ptr<CNumericStatDefinition> MaxHP;
	std::unique_ptr<CNumericStatDefinition> DamageAbsorption; // for now a single definition for all, limits them to the same default value

	std::unique_ptr<CBoolStatDefinition>    CanMove;
	std::unique_ptr<CBoolStatDefinition>    CanInteract;
	std::unique_ptr<CBoolStatDefinition>    CanSpeak;

	std::set<CStrID>                        TagImmunity;

	std::set<CStrID>                        HitZones;

	void OnPostLoad(const Resources::CDataAssetLoaderHRD<DEM::RPG::CArchetype>& Loader);
};

using PArchetype = Ptr<CArchetype>;

DEM_META_BEGIN(CArchetype)
	DEM_FIELD(BaseArchetype, Resources::CPreload{})
	DEM_FIELD(Strength)
	DEM_FIELD(Constitution)
	DEM_FIELD(Dexterity)
	DEM_FIELD(Perception)
	DEM_FIELD(Erudition)
	DEM_FIELD(Learnability)
	DEM_FIELD(Charisma)
	DEM_FIELD(Willpower)
	DEM_FIELD(MaxHP)
	DEM_FIELD(DamageAbsorption)
	DEM_FIELD(CanMove)
	DEM_FIELD(CanInteract)
	DEM_FIELD(CanSpeak)
	DEM_FIELD(TagImmunity)
	DEM_FIELD(HitZones)
DEM_META_END

}

namespace Resources
{

class CArchetypeLoader : public Resources::CDataAssetLoaderHRD<DEM::RPG::CArchetype>
{
protected:

	DEM::Scripting::CScriptFragmentCache& _ScriptFragments;

public:

	explicit CArchetypeLoader(Resources::CResourceManager& ResourceManager, DEM::Scripting::CScriptFragmentCache& ScriptFragments);
	virtual ~CArchetypeLoader() override;

	DEM::Scripting::CScriptFragmentCache& GetScriptFragments() const { return _ScriptFragments; }
};

}
