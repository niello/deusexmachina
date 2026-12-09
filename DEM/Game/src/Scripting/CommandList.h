#pragma once
#include <Scripting/Command.h>
#include <Scripting/Condition.h>
#include <Data/Metadata.h>

// Command list runs one or more commands with optional conditions and chance

namespace DEM::Game
{

struct CCommandListRecord
{
	CCommandData   Command;
	CConditionData Condition;             // Optional, empty condition type resolves to true
	float          Chance = 1.f;          // Chance >= 1.f = 100%, <=0.f is skipped, otherwise uses random chance check
	bool           BreakIfFailed = false;
};

DEM_META_BEGIN(CCommandListRecord)
	DEM_FIELD(Command)
	DEM_FIELD(Condition)
	DEM_FIELD(Chance)
	DEM_FIELD(BreakIfFailed)
DEM_META_END

using CCommandList = std::vector<CCommandListRecord>;

bool ExecuteCommandList(const CCommandList& List, CGameSession& Session, CGameVarStorage* pVars /*chance RNG*/);

inline bool ExecuteCommandList(const CCommandList& List, CGameSession& Session /*chance RNG*/)
{
	// A temporary context used only for communication inside the list during a single evaluation
	CGameVarStorage Vars;
	return ExecuteCommandList(List, Session, &Vars);
}
//---------------------------------------------------------------------

}
