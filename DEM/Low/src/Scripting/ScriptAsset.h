#pragma once
#include <Core/Object.h>
#include <sol/sol.hpp>

// A reusable Lua script without per-user-instance state. Its chunk runs once on loading, in its own environment.

namespace DEM::Scripting
{

class CScriptAsset : public DEM::Core::CObject
{
	DEM_RTTI(DEM::Core::CObject);

protected:

	sol::table _Table;

public:

	explicit CScriptAsset(sol::table Table) : _Table(std::move(Table)) {}

	const sol::table& GetTable() const { return _Table; }
};

typedef Ptr<CScriptAsset> PScriptAsset;

}
