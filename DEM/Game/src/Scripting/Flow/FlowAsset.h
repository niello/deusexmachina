#pragma once
#include <Scripting/Flow/FlowCommon.h>
#include <Scripting/Condition.h>
#include <Core/Object.h>
#include <Data/Metadata.h>

// Reusable and stateless asset representing a node based Flow script.
// Flow consists of actions linked with links which may be conditionally disabled.

namespace DEM::Flow
{

struct CFlowLink
{
	Game::CConditionData Condition;
	U32                  DestID = EmptyActionID;
	bool                 YieldToNextFrame = false;
};

DEM_META_BEGIN(CFlowLink)
	DEM_FIELD(Condition)
	DEM_FIELD(DestID)
	DEM_FIELD(YieldToNextFrame)
DEM_META_END

struct CFlowActionData
{
	CStrID                 ClassName; //TODO: use FourCC?! or register class names in a factory as CStrIDs?!
	Data::PParams          Params;
	std::vector<CFlowLink> Links;
	U32                    ID = EmptyActionID;
};

DEM_META_BEGIN(CFlowActionData)
	DEM_FIELD(ClassName)
	DEM_FIELD(Params)
	DEM_FIELD(Links)
	DEM_FIELD(ID)
DEM_META_END

class CFlowAsset : public DEM::Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

protected:

	std::vector<CFlowActionData> _Actions;
	Game::CGameVarStorage        _VarStorage;
	U32                          _DefaultStartActionID = EmptyActionID;

	DEM_META_INTRUSIVE_BEGIN(CFlowAsset)
		DEM_FIELD(_Actions, Name("Actions"), CSorted{ .Key = "ID" })
		DEM_FIELD(_VarStorage, Name("Vars"))
		DEM_FIELD(_DefaultStartActionID, Name("StartActionID"))
	DEM_META_END

public:

	void OnPostLoad()
	{
		n_assert_dbg(_DefaultStartActionID == EmptyActionID || FindAction(_DefaultStartActionID));

		// Check that all IDs are unique and not empty, and links lead to existing actions
		for (size_t i = 0; i < _Actions.size(); ++i)
		{
			n_assert_dbg(_Actions[i].ID != DEM::Flow::EmptyActionID);
			n_assert_dbg(i == 0 || _Actions[i - 1].ID != _Actions[i].ID);
			for (const auto& Link : _Actions[i].Links)
				n_assert_dbg(Link.DestID == EmptyActionID || FindAction(Link.DestID));
		}
	}

	const CFlowActionData* FindAction(U32 ID) const
	{
		auto It = std::ranges::lower_bound(_Actions, ID, {}, &CFlowActionData::ID);
		return (It == _Actions.cend() || (*It).ID != ID) ? nullptr : &(*It);
	}

	bool HasAction(CStrID ClassName) const
	{
		return std::ranges::find(_Actions, ClassName, &CFlowActionData::ClassName) != _Actions.cend();
	}

	U32 GetDefaultStartActionID() const { return _DefaultStartActionID; }
	auto& GetDefaultVarStorage() const { return _VarStorage; }
};

using PFlowAsset = Ptr<CFlowAsset>;

}
