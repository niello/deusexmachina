#pragma once
#include <Scripting/Condition.h>
#include <Resources/Resource.h>
#include <Data/Metadata.h>

// An objective of a player and its character. Can be started and then completed with different outcomes.

namespace DEM::Scripting
{
	class CScriptAsset;
}

namespace DEM::RPG
{

struct CQuestOutcomeData
{
	std::string                            UIDesc;
	Game::CConditionData                   Condition;
	std::vector<CStrID>                    StartQuests;
	std::vector<std::pair<CStrID, CStrID>> EndQuests; // Quest -> Outcome
	// Reward

	// For Lua binding compilation
	bool operator ==(const CQuestOutcomeData& Other) const noexcept { return UIDesc == Other.UIDesc; }
};

DEM_META_BEGIN(CQuestOutcomeData)
	DEM_FIELD(UIDesc)
	DEM_FIELD(Condition)
	DEM_FIELD(StartQuests)
	DEM_FIELD(EndQuests)
DEM_META_END

struct CQuestData
{
	CStrID                                            ParentID;
	std::string                                       UIName;
	std::string                                       UIDesc;
	std::vector<CStrID>                               StartQuests;
	std::vector<std::pair<CStrID, CStrID>>            EndQuests; // Quest -> Outcome
	std::vector<std::pair<CStrID, CQuestOutcomeData>> Outcomes; // Order is important
	Resources::CResourceRef<Scripting::CScriptAsset>  Script;
	// Requirements

	size_t FindOutcomeIndex(CStrID ID) const
	{
		for (size_t i = 0; i < Outcomes.size(); ++i)
			if (Outcomes[i].first == ID)
				return i;
		return std::numeric_limits<size_t>::max();
	}

	const CQuestOutcomeData* FindOutcome(CStrID ID) const
	{
		const auto OutcomeIndex = FindOutcomeIndex(ID);
		return (OutcomeIndex < Outcomes.size()) ? &Outcomes[OutcomeIndex].second : nullptr;
	}
};

DEM_META_BEGIN(CQuestData)
	DEM_FIELD(ParentID)
	DEM_FIELD(UIName)
	DEM_FIELD(UIDesc)
	DEM_FIELD(StartQuests)
	DEM_FIELD(EndQuests)
	DEM_FIELD(Outcomes)
	DEM_FIELD(Script)
DEM_META_END

}
