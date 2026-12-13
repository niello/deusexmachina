#include "InteractionManager.h"
#include <Game/Interaction/Interaction.h>
#include <Game/Interaction/InteractionContext.h>
#include <Game/Objects/SmartObject.h>
#include <Game/Objects/SmartObjectComponent.h>
#include <Game/ECS/GameWorld.h>
#include <Data/SerializeToParams.h>

namespace DEM::Game
{

struct CInteractionToolDesc
{
	std::string                   Icon;
	std::string                   Name;
	std::string                   Description;
	std::vector<CStrID>           Interactions;
	std::map<CStrID, std::string> Conditions; // Interaction ID to a Lua expression of Actors and Target
};

DEM_META_BEGIN(CInteractionToolDesc)
	DEM_FIELD(Icon)
	DEM_FIELD(Name)
	DEM_FIELD(Description)
	DEM_FIELD(Interactions)
	DEM_FIELD(Conditions)
DEM_META_END

CInteractionManager::CInteractionManager(CGameSession& Owner)
	: _Session(Owner)
{
	//???right here or call methods from other CPPs? Like CTargetInfo::ScriptInterface(sol::state_view Lua)
	//!!!needs definition of pointer types!
	// TODO: add traits for HEntity, add bindings for vector3 and CSceneNode
	_Session.GetScriptState().new_usertype<CTargetInfo>("CTargetInfo"
		, "Entity", &CTargetInfo::Entity
		//, "Node", &CTargetInfo::pNode
		, "Point", &CTargetInfo::Point
		); // there is also &CTargetInfo::Valid

	_Session.GetScriptState().new_usertype<CInteractionContext>("CInteractionContext"
		, "Tool", &CInteractionContext::Tool
		, "Source", &CInteractionContext::Source
		, "Actors", &CInteractionContext::Actors
		, "CandidateTarget", &CInteractionContext::CandidateTarget
		, "Targets", &CInteractionContext::Targets
		//, "Commands", &CInteractionContext::Commands
		, "Enqueue", &CInteractionContext::Enqueue
		, "ResetStack", &CInteractionContext::ResetStack
		);
}
//---------------------------------------------------------------------

CInteractionManager::~CInteractionManager() = default;
//---------------------------------------------------------------------

bool CInteractionManager::RegisterTool(CStrID ID, CInteractionTool&& Tool)
{
	auto It = _Tools.find(ID);
	if (It == _Tools.cend())
		_Tools.emplace(ID, std::move(Tool));
	else
		It->second = std::move(Tool);

	return true;
}
//---------------------------------------------------------------------

bool CInteractionManager::RegisterTool(CStrID ID, const Data::CParams& Params)
{
	CInteractionToolDesc Desc;
	DEM::ParamsFormat::Deserialize(Params, Desc);

	CInteractionTool Tool;
	Tool.IconID = std::move(Desc.Icon);
	Tool.Name = std::move(Desc.Name);
	Tool.Description = std::move(Desc.Description);

	// FIXME: tags not here, in actor abilities?!
	//Data::PDataArray Tags;
	//if (Params.TryGet<Data::PDataArray>(Tags, CStrID("Tags")))
	//	for (const auto& TagData : *Tags)
	//		Tool.Tags.insert(CStrID(TagData.GetValue<std::string>().CStr()));

	for (const CStrID InteractionID : Desc.Interactions)
	{
		// TODO: use ICondition?!
		// TODO: pushes the compiled chunk as a Lua function on top of the stack,
		// need to save anywhere in this Tool's table?
		sol::function ConditionFunc;
		auto ItCondition = Desc.Conditions.find(InteractionID);
		if (ItCondition != Desc.Conditions.cend())
		{
			auto LoadedCondition = _Session.GetScriptState().load("local Actors, Target = ...; return " + ItCondition->second, (std::string(ID.CStr()) + InteractionID.CStr()).c_str());
			if (LoadedCondition.valid())
				ConditionFunc = LoadedCondition;
			else
				::Sys::Error(LoadedCondition.get<sol::error>().what());
		}

		Tool.Interactions.emplace_back(InteractionID, std::move(ConditionFunc));
	}

	return RegisterTool(ID, std::move(Tool));
}
//---------------------------------------------------------------------

bool CInteractionManager::RegisterInteraction(CStrID ID, PInteraction&& Interaction, CStrID SmartObjectID)
{
	if (!Interaction/* || !Interaction->GetMaxTargetCount()*/) return false;

	auto& Map = _Interactions[SmartObjectID];

	auto It = Map.find(ID);
	if (It == Map.cend())
		Map.emplace(ID, std::move(Interaction));
	else
		It->second = std::move(Interaction);

	return true;
}
//---------------------------------------------------------------------

const CInteractionTool* CInteractionManager::FindTool(CStrID ID) const
{
	auto It = _Tools.find(ID);
	return (It == _Tools.cend()) ? nullptr : &It->second;
}
//---------------------------------------------------------------------

// Returns found tool only if it is available in a context
const CInteractionTool* CInteractionManager::FindAvailableTool(CStrID ID, const CInteractionContext& Context) const
{
	auto pTool = FindTool(ID);
	if (!pTool) return nullptr;

	//???!!!check Condition too?!
	for (const auto& [InteractionID, Condition] : pTool->Interactions)
	{
		auto pInteraction = FindInteraction(InteractionID);
		if (pInteraction && pInteraction->IsAvailable(_Session, Context)) return pTool;
	}

	return nullptr;
}
//---------------------------------------------------------------------

const CInteraction* CInteractionManager::FindInteraction(CStrID ID, CStrID SmartObjectID) const
{
	if (!ID) return nullptr;

	// Search for an interaction with the specified smart object
	if (SmartObjectID)
	{
		auto ItMap = _Interactions.find(SmartObjectID);
		if (ItMap != _Interactions.cend())
		{
			auto It = (*ItMap).second.find(ID);
			if (It != (*ItMap).second.cend()) return It->second.get();
		}
	}

	// Search for a global interaction
	auto ItMap = _Interactions.find(CStrID::Empty);
	if (ItMap != _Interactions.cend())
	{
		auto It = (*ItMap).second.find(ID);
		if (It != (*ItMap).second.cend()) return It->second.get();
	}

	return nullptr;
}
//---------------------------------------------------------------------

bool CInteractionManager::SelectTool(CInteractionContext& Context, CStrID ToolID, HEntity Source) const
{
	if (Context.Tool == ToolID) return true;

	if (!FindAvailableTool(ToolID, Context)) return false;

	Context.Tool = ToolID;
	Context.Source = Source;
	ResetCandidateInteraction(Context);

	return false;
}
//---------------------------------------------------------------------

void CInteractionManager::ResetTool(CInteractionContext& Context) const
{
	Context.Tool = CStrID::Empty;
	Context.Source = {};
	ResetCandidateInteraction(Context);
}
//---------------------------------------------------------------------

void CInteractionManager::ResetCandidateInteraction(CInteractionContext& Context) const
{
	Context.Interaction = CStrID::Empty;
	Context.SmartObjectID = CStrID::Empty;
	Context.Targets.clear();
}
//---------------------------------------------------------------------

bool CInteractionManager::UpdateCandidateInteraction(CInteractionContext& Context) const
{
	ZoneScoped;

	if (Context.Interaction)
	{
		// If we already started selecting targets, interaction remains selected if only it doesn't become invalid
		if (!Context.Targets.empty())
		{
			// Validate interaction itself
			if (auto pInteraction = FindInteraction(Context.Interaction, Context.SmartObjectID))
			{
				// Check main condition. Validate selected targets, their state might change.
				if (pInteraction->IsAvailable(_Session, Context) && pInteraction->AreSelectedTargetsValid(_Session, Context)) return true;
			}
		}

		ResetCandidateInteraction(Context);
	}

	//!!!TODO: single iact "tool" - use iact ID, don't reset to default tool. Need to check if iact with ID exists!

	// Find current tool by ID. If not found, reset the tool to default.
	auto pTool = FindTool(Context.Tool);
	if (!pTool)
	{
		if (Context.Tool != _DefaultTool)
		{
			Context.Tool = _DefaultTool;
			Context.Source = {};
			pTool = FindTool(Context.Tool);
		}

		if (!pTool) return false;
	}

	// Check if our current target candidate is a smart object
	CSmartObject* pSOAsset = nullptr;
	if (Context.CandidateTarget.Entity)
	{
		if (auto pWorld = _Session.FindFeature<CGameWorld>())
		{
			auto pSmart = pWorld->FindComponent<CSmartObjectComponent>(Context.CandidateTarget.Entity);
			if (pSmart && pSmart->Asset) pSOAsset = pSmart->Asset->ValidateObject<CSmartObject>();
		}
	}

	// Resolve selected tool into an interaction, the first valid for the target becomes a candidate
	for (const auto& [OriginalID, Precondition] : pTool->Interactions)
	{
		// Check tool precondition
		//???!!!move to method?! or can simplify this call? too verbose without any complex logic
		if (Precondition)
		{
			auto Result = Precondition(Context.Actors, Context.CandidateTarget);
			if (!Result.valid())
			{
				::Sys::Error(Result.get<sol::error>().what());
				continue;
			}

			//???SOL: why nil can't be negated? https://www.lua.org/pil/3.3.html
			const auto Type = Result.get_type();
			if (Type == sol::type::none || Type == sol::type::nil || !Result) continue;
		}

		// Allow a smart object to override an interaction by ID
		// (e.g. Default -> OpenDoor / CloseDoor or SomeSpellAbility -> OpenDoorWhenSomeSpellCasted)
		const CFixedArray<CStrID>* pOverrides = pSOAsset ? pSOAsset->GetInteractionOverrides(OriginalID) : nullptr;
		if (pOverrides)
		{
			for (CStrID OverrideID : *pOverrides)
			{
				auto pInteraction = FindInteraction(OverrideID, pSOAsset->GetID());
				if (pInteraction &&
					pInteraction->IsAvailable(_Session, Context) &&
					pInteraction->IsCandidateTargetValid(_Session, Context))
				{
					Context.Interaction = OverrideID;
					Context.SmartObjectID = pSOAsset->GetID();
					return true;
				}
			}
		}
		else
		{
			// No overrides from a smart object, try original interaction
			auto pInteraction = FindInteraction(OriginalID);
			if (pInteraction &&
				pInteraction->IsAvailable(_Session, Context) &&
				pInteraction->IsCandidateTargetValid(_Session, Context))
			{
				Context.Interaction = OriginalID;
				Context.SmartObjectID = CStrID::Empty;
				return true;
			}
		}
	}

	return false;
}
//---------------------------------------------------------------------

bool CInteractionManager::AcceptTarget(CInteractionContext& Context) const
{
	auto pInteraction = FindInteraction(Context.Interaction, Context.SmartObjectID);
	if (!pInteraction || !pInteraction->IsCandidateTargetValid(_Session, Context)) return false;

	Context.Targets.push_back(Context.CandidateTarget);

	return true;
}
//---------------------------------------------------------------------

bool CInteractionManager::AreMandatoryTargetsSelected(CInteractionContext& Context) const
{
	auto pInteraction = FindInteraction(Context.Interaction, Context.SmartObjectID);
	return pInteraction && Context.Targets.size() >= pInteraction->GetMandatoryTargetCount();
}
//---------------------------------------------------------------------

bool CInteractionManager::AreMaxTargetsSelected(CInteractionContext& Context) const
{
	auto pInteraction = FindInteraction(Context.Interaction, Context.SmartObjectID);
	return pInteraction && Context.Targets.size() >= static_cast<size_t>(pInteraction->GetMandatoryTargetCount() + pInteraction->GetOptionalTargetCount());
}
//---------------------------------------------------------------------

// Revert targets one by one, then revert non-default tool
bool CInteractionManager::Revert(CInteractionContext& Context) const
{
	if (!Context.Targets.empty())
	{
		auto pInteraction = FindInteraction(Context.Interaction, Context.SmartObjectID);
		if (!pInteraction) return false;

		Context.Targets.pop_back();
	}
	else if (Context.Tool && Context.Tool != _DefaultTool)
		SelectTool(Context, _DefaultTool, {});
	else
		return false;
	return true;
}
//---------------------------------------------------------------------

bool CInteractionManager::ExecuteInteraction(CInteractionContext& Context) const
{
	// Ensure interaction and all mandatory targets are selected
	auto pInteraction = FindInteraction(Context.Interaction, Context.SmartObjectID);
	if (!pInteraction || Context.Targets.size() < pInteraction->GetMandatoryTargetCount()) return false;

	//!!!DBG TMP!
	const std::string Actor = Context.Actors.empty() ? "none" : std::to_string(Context.Actors.begin()->Raw);
	const std::string SmartObjectID = Context.SmartObjectID ? Context.SmartObjectID.ToString() : "none";
	::Sys::Log("Tool: " + Context.Tool.ToString() +
		", Interaction: " + Context.Interaction.ToString() +
		", SmartObject: " + SmartObjectID +
		", Actor: " + Actor + "\n");

	return pInteraction->Execute(_Session, Context);
}
//---------------------------------------------------------------------

const std::string& CInteractionManager::GetCursorImageID(CInteractionContext& Context) const
{
	//!!!DBG TMP!
	static const std::string EmptyString;

	auto pTool = FindTool(Context.Tool);
	if (!pTool) return EmptyString;
	auto pInteraction = FindInteraction(Context.Interaction, Context.SmartObjectID);
	if (!pInteraction) return EmptyString;
	return pInteraction->GetCursorImageID(Context.Targets.size());
}
//---------------------------------------------------------------------

}
