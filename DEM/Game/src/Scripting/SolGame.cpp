#pragma once
#include "SolGame.h"
#include <Game/ECS/GameWorld.h>
#include <Game/GameLevel.h>
#include <Game/ECS/Components/EventsComponent.h>
#include <Game/Objects/SmartObjectComponent.h>
#include <Game/Interaction/ScriptedAbility.h>
#include <Game/SessionVars.h>
#include <AI/CommandStackComponent.h>
#include <Animation/AnimationComponent.h>
#include <Scene/SceneComponent.h>
#include <Scripting/Flow/FlowAsset.h>

namespace DEM::Scripting
{
void RegisterGameTypes(sol::state& State)
{
	EnsureTable(State.globals(), { "DEM", "Game" }).set_function("ResolveEntityID", &DEM::Game::ResolveEntityID);

	RegisterVarStorage<Game::CGameVarStorage>(State, "CGameVarStorage");

	State.new_usertype<Game::CSessionVars>("CSessionVars"
		, "Persistent", &Game::CSessionVars::Persistent
		, "Runtime", &Game::CSessionVars::Runtime
	);

	State.new_usertype<DEM::Game::CGameLevel>("CGameLevel"
		, "FindClosestEntity", sol::overload(
			&DEM::Game::CGameLevel::FindClosestEntity<std::nullptr_t>
			, &DEM::Game::CGameLevel::FindClosestEntity<sol::function>)
	);

	State.new_usertype<DEM::Game::CGameWorld>("CGameWorld"
		, sol::meta_function::index, [](DEM::Game::CGameWorld& Self, sol::stack_object Key) { return sol::object(Self._ScriptFields[Key]); }
		, "FindLevel", &DEM::Game::CGameWorld::FindLevel
		//, "FindEntity", [](DEM::Game::CGameWorld& Self, DEM::Game::HEntity EntityID) { return sol::nil;  }
	);

	auto UT_HEntity = State.new_usertype<DEM::Game::HEntity>("HEntity"
		, sol::constructors<sol::types<>, sol::types<const DEM::Game::HEntity&>>()
	);
	UT_HEntity.set("IsValid", [](DEM::Game::HEntity e) { return !!e; });
	UT_HEntity.set("IsEmpty", [](DEM::Game::HEntity e) { return !e; });
	UT_HEntity.set("Raw", &DEM::Game::HEntity::Raw);
	UT_HEntity.set("From", [](DEM::Game::HEntity::TRawValue Raw) { return DEM::Game::HEntity{ Raw }; });
	UT_HEntity.set("Empty", sol::var(DEM::Game::HEntity{}));
	RegisterStringOperations(UT_HEntity);

	State.new_usertype<DEM::Game::CSmartObjectComponent>("CSmartObjectComponent"
		, "CurrState", &DEM::Game::CSmartObjectComponent::CurrState
		, "NextState", &DEM::Game::CSmartObjectComponent::NextState
		, "RequestedState", &DEM::Game::CSmartObjectComponent::RequestedState
		, "OnTransitionStart", &DEM::Game::CSmartObjectComponent::OnTransitionStart
		, "OnTransitionCancel", &DEM::Game::CSmartObjectComponent::OnTransitionCancel
		, "OnStateChanged", &DEM::Game::CSmartObjectComponent::OnStateChanged
		, "RequestState", [](DEM::Game::CSmartObjectComponent& Self, CStrID State) { Self.RequestedState = State; Self.Force = false;  }
		, "ForceState", [](DEM::Game::CSmartObjectComponent& Self, CStrID State) { Self.RequestedState = State; Self.Force = true;  }
	);

	State.new_usertype<DEM::Game::CAnimationComponent>("CAnimationComponent"
		, "Controller", &DEM::Game::CAnimationComponent::Controller
	);

	State.new_usertype<DEM::Game::CSceneComponent>("CSceneComponent"
		, "RootNode", &DEM::Game::CSceneComponent::RootNode
	);

	State.new_enum<DEM::Game::EFacingMode>("EFacingMode",
		{
			{ "None", DEM::Game::EFacingMode::None },
			{ "Direction", DEM::Game::EFacingMode::Direction },
			{ "Point", DEM::Game::EFacingMode::Point },
		}
	);

	State.new_usertype<DEM::Game::CFacingParams>("CFacingParams"
		, "Dir", &DEM::Game::CFacingParams::Dir
		, "Tolerance", &DEM::Game::CFacingParams::Tolerance
		, "Mode", &DEM::Game::CFacingParams::Mode
	);

	State.new_enum<DEM::AI::ECommandStatus>("ECommandStatus",
		{
			{ "NotStarted", DEM::AI::ECommandStatus::NotStarted },
			{ "Running", DEM::AI::ECommandStatus::Running },
			{ "Succeeded", DEM::AI::ECommandStatus::Succeeded },
			{ "Failed", DEM::AI::ECommandStatus::Failed },
			{ "Cancelled", DEM::AI::ECommandStatus::Cancelled }
		}
	);

	State.new_usertype<DEM::Game::CAbilityInstance>("CAbilityInstance"
		, "Actor", &DEM::Game::CAbilityInstance::Actor
		, "Targets", &DEM::Game::CAbilityInstance::Targets
		, "Source", &DEM::Game::CAbilityInstance::Source
		, "ElapsedTime", &DEM::Game::CAbilityInstance::ElapsedTime
		, "PrevElapsedTime", &DEM::Game::CAbilityInstance::PrevElapsedTime
		, "RequestedStatus", &DEM::Game::CAbilityInstance::RequestedStatus
	);

	State.new_usertype<DEM::Game::CScriptedAbilityInstance>("CScriptedAbilityInstance"
		, sol::base_classes, sol::bases<DEM::Game::CAbilityInstance>()
		, "Custom", &DEM::Game::CScriptedAbilityInstance::Custom
	);

	State.new_usertype<DEM::AI::CCommandStackComponent>("CCommandStackComponent"
		//, "IsEmpty", &DEM::AI::CCommandStackComponent::IsEmpty
	);

	// For CEventsComponent
	DEM::Scripting::RegisterSignalType<void(DEM::Game::HEntity, CStrID, const Data::CParams*, float)>(State);

	State.new_usertype<DEM::Game::CEventsComponent>("CEventsComponent"
		, "OnEvent", &DEM::Game::CEventsComponent::OnEvent
	);
}
//---------------------------------------------------------------------

}
