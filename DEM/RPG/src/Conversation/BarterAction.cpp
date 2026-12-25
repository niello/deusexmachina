#include "BarterAction.h"
#include <Game/GameSession.h>

namespace DEM::RPG
{

void CBarterAction::OnStart(Game::CGameSession& Session)
{
	_Actor = ResolveEntityID("Actor"_sid);
}
//---------------------------------------------------------------------

void CBarterAction::Update(Flow::CUpdateContext& Ctx)
{
	// TODO: to open barter here we must access the current UI context. Probably in must be accessed from CGameSession, e.g. with a high level UI manager feature.
	NOT_IMPLEMENTED_MSG("Barter");

	// TODO: here could also react on foreign currencies and unique items

	return Goto(Ctx, GetFirstValidLink(*Ctx.pSession, _pPlayer->GetVars()));
}
//---------------------------------------------------------------------

}
