#pragma once
#include <Resources/Resource.h>
#include <Scripting/Condition.h>
#include <Data/Metadata.h>

// Item list us used for random or conditional generation of items

namespace DEM::Game
{
	class CGameSession;
}

namespace DEM::RPG
{
struct CItemComponent;
class CItemList;

struct CItemListRecord
{
	CStrID                            ItemTemplateID;
	Resources::CResourceRef<CItemList> SubList; //!!!TODO: need an inline asset loading support! ID vs CParams!
	Game::CConditionData              Condition;
	U32                               RandomWeight = 1; // only for randomly evaluated lists
	U32                               MinCount = 1;
	U32                               MaxCount = 1;
	bool                              SingleEvaluation = false; // if true, a SubList will be evaluated once, and the result will be multiplied by Count
};

DEM_META_BEGIN(CItemListRecord)
	DEM_FIELD(ItemTemplateID)
	DEM_FIELD(SubList, Resources::CPreload{})
	DEM_FIELD(Condition)
	DEM_FIELD(RandomWeight)
	DEM_FIELD(MinCount)
	DEM_FIELD(MaxCount)
	DEM_FIELD(SingleEvaluation)
DEM_META_END

struct CItemLimits
{
	std::optional<U32>   Count;
	std::optional<U32>   Cost;
	std::optional<float> Weight;
	std::optional<float> Volume;
};

DEM_META_BEGIN(CItemLimits)
	DEM_FIELD(Count)
	DEM_FIELD(Cost)
	DEM_FIELD(Weight)
	DEM_FIELD(Volume)
DEM_META_END

struct CItemStackData
{
	Game::HEntity         EntityID;
	const CItemComponent* pItem = nullptr;
	U32                   Count = 0;
};

class CItemList : public DEM::Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

protected:

	static bool EvaluateRecord(const CItemListRecord& Record, Game::CGameSession& Session, std::map<CStrID, CItemStackData>& Out, U32 Mul, CItemLimits& Limits);
	void EvaluateInternal(Game::CGameSession& Session, std::map<CStrID, CItemStackData>& Out, U32 Mul, CItemLimits& Limits) const;

public:

	std::vector<CItemListRecord> Records;

	std::optional<U32>           RecordLimit;
	CItemLimits                  ItemLimit;
	bool                         Random = true; // true - choose randomy, false - add one by one

	// TODO: decouple list and limits? and random flag too? they are generation params. Sub-lists will still need them. Support inline list assets?
	void Evaluate(Game::CGameSession& Session, std::map<CStrID, CItemStackData>& Out, const CItemLimits& Limits, U32 Mul = 1) const;
	void Evaluate(Game::CGameSession& Session, std::map<CStrID, CItemStackData>& Out, U32 Mul = 1) const { Evaluate(Session, Out, ItemLimit, Mul); }

	void OnPostLoad();
};

DEM_META_BEGIN(CItemList)
	DEM_FIELD(Records)
	DEM_FIELD(RecordLimit)
	DEM_FIELD(ItemLimit)
	DEM_FIELD(Random)
DEM_META_END

}
