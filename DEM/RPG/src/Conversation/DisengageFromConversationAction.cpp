#include "DisengageFromConversationAction.h"
#include <Conversation/ConversationManager.h>
#include <Game/GameSession.h>

namespace DEM::RPG
{

void CDisengageFromConversationAction::OnStart(Game::CGameSession& Session)
{
	_Actor = ResolveEntityID("Actor"_sid);
}
//---------------------------------------------------------------------

void CDisengageFromConversationAction::Update(Flow::CUpdateContext& Ctx)
{
	if (auto pConvMgr = Ctx.pSession->FindFeature<CConversationManager>())
	{
		const int Raw = _pPlayer->GetVars().Get<int>(_pPlayer->GetVars().Find("ConversationOwner"_sid), static_cast<int>(Game::HEntity{}.Raw));
		Game::HEntity ConversationOwner{ static_cast<DEM::Game::HEntity::TRawValue>(Raw) };
		if (ConversationOwner)
		{
			const bool Mandatory = pConvMgr->IsParticipantMandatory(_Actor);
			if (pConvMgr->DisengageParticipant(ConversationOwner, _Actor))
				return Mandatory ? Break(Ctx) : Goto(Ctx, GetFirstValidLink(*Ctx.pSession, _pPlayer->GetVars()));
		}
	}

	Throw(Ctx, "Failed to disengage actor from conversation", false);
}
//---------------------------------------------------------------------

}
