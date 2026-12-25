#include "EngageInConversationAction.h"
#include <Conversation/ConversationManager.h>
#include <Game/GameSession.h>
#include <Scripting/Flow/FlowAsset.h>

namespace DEM::RPG
{

void CEngageInConversationAction::OnStart(Game::CGameSession& Session)
{
	_Actor = ResolveEntityID("Actor"_sid);
	_DisengageFromCurrent = _pPrototype->Params->Get<bool>("DisengageFromCurrent"_sid, false);
	_Optional = _pPrototype->Params->Get<bool>("Optional"_sid, true);
}
//---------------------------------------------------------------------

void CEngageInConversationAction::Update(Flow::CUpdateContext& Ctx)
{
	if (auto pConvMgr = Ctx.pSession->FindFeature<CConversationManager>())
	{
		const int Raw = _pPlayer->GetVars().Get<int>(_pPlayer->GetVars().Find("ConversationOwner"_sid), static_cast<int>(Game::HEntity{}.Raw));
		const Game::HEntity ConversationOwner{ static_cast<DEM::Game::HEntity::TRawValue>(Raw) };

		const auto EngagedConvKey = pConvMgr->GetConversationKey(_Actor);

		if (EngagedConvKey && EngagedConvKey != ConversationOwner && _DisengageFromCurrent)
			pConvMgr->DisengageParticipant(_Actor);

		if ((ConversationOwner && pConvMgr->EngageParticipant(ConversationOwner, _Actor, !_Optional)) || _Optional)
			return Goto(Ctx, GetFirstValidLink(*Ctx.pSession, _pPlayer->GetVars()));
	}

	Throw(Ctx, "Failed to engage actor in conversation", false);
}
//---------------------------------------------------------------------

}
