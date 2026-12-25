#include "SetVarAction.h"
#include <Scripting/Flow/FlowAsset.h>
#include <Game/GameSession.h>
#include <Game/SessionVars.h>

namespace DEM::Flow
{

void CSetVarAction::Update(Flow::CUpdateContext& Ctx)
{
	if (const CStrID Name = _pPrototype->Params->Get<CStrID>("Name"_sid, CStrID::Empty))
	{
		if (auto* pValueParam = _pPrototype->Params->Find("Value"_sid))
		{
			const CStrID Storage = _pPrototype->Params->Get<CStrID>("Storage"_sid, "Local"_sid);
			if (Storage == "Local"_sid)
			{
				_pPlayer->GetVars().TrySet(Name, pValueParam->GetRawValue());
			}
			else if (auto* pSessionVars = Ctx.pSession->FindFeature<Game::CSessionVars>())
			{
				if (Storage == "Session"_sid)
					pSessionVars->Runtime.TrySet(Name, pValueParam->GetRawValue());
				else if (Storage == "Persistent"_sid)
					pSessionVars->Persistent.TrySet(Name, pValueParam->GetRawValue());
				else
					return Throw(Ctx, "CSetVarAction: unknown storage type " + Storage.ToString(), false);
			}
			else
			{
				return Throw(Ctx, "CSetVarAction: CSessionVars is missing, can't set global (Session or Persistent) vars", false);
			}
		}
	}

	Goto(Ctx, GetFirstValidLink(*Ctx.pSession, _pPlayer->GetVars()));
}
//---------------------------------------------------------------------

}
