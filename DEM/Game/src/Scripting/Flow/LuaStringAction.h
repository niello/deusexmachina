#pragma once
#include <Scripting/Flow/FlowPlayer.h>

// An action that executes a Lua script string

namespace DEM::Flow
{

class CLuaStringAction : public Flow::IFlowAction
{
	DEM_RTTI(Flow::IFlowAction);

public:

	virtual void Update(Flow::CUpdateContext& Ctx) override;
};

}
