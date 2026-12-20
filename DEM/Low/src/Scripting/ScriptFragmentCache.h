#pragma once
#include <Data/StringID.h>
#include <sol/sol.hpp>
#include <unordered_map>

// Compiles Lua code from data (client code) in a shared environment, which reads globals but can't assign them.
// Fragments are compiled once and cached by their interned text. They receive arguments Vars and Params.

namespace Data
{
	class CData;
}

namespace DEM::Scripting
{

class CScriptFragmentCache
{
private:

	sol::state_view                            _State;
	sol::environment                           _Env;
	std::unordered_map<CStrID, sol::function> _Expressions;
	std::unordered_map<CStrID, sol::function> _Statements;

public:

	explicit CScriptFragmentCache(sol::state_view State);

	// Results are invalid if the code doesn't compile
	sol::function         Compile(std::string_view Code, const std::string& ChunkName = {});
	const sol::function& GetExpression(CStrID Code);
	const sol::function& GetStatements(CStrID Code);
};

// Lua code in runtime params is a CStrID (single quotes in HRD). A string there is reported as an error.
CStrID GetLuaCode(const Data::CData* pData);

}
