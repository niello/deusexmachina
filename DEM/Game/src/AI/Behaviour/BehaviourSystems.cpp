#include <Game/GameSession.h>
#include <Game/ECS/GameWorld.h>
#include <AI/Behaviour/BehaviourTreeComponent.h>
#include <AI/Behaviour/BehaviourTreeAsset.h>

namespace DEM::AI
{

void InitCharacterAIThinking(Game::CGameWorld& World, Game::CGameSession& Session)
{
	World.ForEachComponent<CBehaviourTreeComponent>([&Session](auto EntityID, CBehaviourTreeComponent& Component)
	{
		if (auto* pBTAsset = Component.Asset.ValidateObject())
		{
			Component.Player.SetAsset(pBTAsset);
			Component.Player.Start(Session, EntityID);
		}
	});
}
//---------------------------------------------------------------------

void UpdateBehaviourTrees(DEM::Game::CGameWorld& World, float dt)
{
	World.ForEachComponent<CBehaviourTreeComponent>([dt](auto EntityID, CBehaviourTreeComponent& Component)
	{
		if (Component.Player.IsPlaying())
			Component.Player.Update(dt);
	});
}
//---------------------------------------------------------------------

}
