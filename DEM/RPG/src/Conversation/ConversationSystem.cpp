#include <Game/ECS/GameWorld.h>
#include <Conversation/TalkingComponent.h>
#include <Scripting/Flow/FlowAsset.h>

namespace DEM::RPG
{

void InitTalkable(Game::CGameWorld& World)
{
	World.ForEachComponent<DEM::RPG::CTalkingComponent>([](auto EntityID, DEM::RPG::CTalkingComponent& Component)
	{
		if (auto pFlow = Component.Asset.ValidateObject())
		{
			// ...
		}
	});
}
//---------------------------------------------------------------------

}
