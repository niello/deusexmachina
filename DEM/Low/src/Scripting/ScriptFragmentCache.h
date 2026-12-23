#pragma once
#include <StdDEM.h>
#include <Data/StringID.h>
#include <sol/sol.hpp>
#include <unordered_map>

// Compiles Lua code from data (client code) in a shared environment, which reads globals but can't assign them.
// Fragments are compiled once and cached by their interned text, kind and the names of arguments the caller passes.

namespace Data
{
	class CData;
}

namespace DEM::Scripting
{

enum class ELuaFragmentKind : U8
{
	Expression, // Code is a value, the call returns it. For conditions, formulas, text tokens.
	Statements  // Code is executed for its effects and returns only with explicit 'return'. For actions.
};

class CScriptFragmentCache
{
private:

	struct CKey
	{
		CStrID           Code;
		CStrID           Args;
		ELuaFragmentKind Kind;

		bool operator ==(const CKey&) const = default;
	};

	struct CKeyHash
	{
		size_t operator()(const CKey& Key) const noexcept;
	};

	sol::state_view                                     _State;
	sol::environment                                    _Env;
	std::unordered_map<CKey, sol::function, CKeyHash> _Fragments;

	sol::function Compile(std::string_view Chunk, std::string_view ChunkName);

public:

	explicit CScriptFragmentCache(sol::state_view State);

	// Args are comma-separated names of the arguments the caller passes, e.g. "Vars, Params".
	// The result is invalid if the code doesn't compile.
	const sol::function& Get(CStrID Code, CStrID Args = {}, ELuaFragmentKind Kind = ELuaFragmentKind::Expression);
};

// Lua code in runtime params is a CStrID (single quotes in HRD). A string there is reported as an error.
CStrID GetLuaCode(const Data::CData* pData);

}
