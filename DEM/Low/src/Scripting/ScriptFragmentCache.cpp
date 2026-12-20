#include "ScriptFragmentCache.h"
#include <Data/Data.h>
#include <System/System.h>

namespace DEM::Scripting
{
static constexpr std::string_view FragmentArgs = "local Vars, Params = ...; ";

CScriptFragmentCache::CScriptFragmentCache(sol::state_view State)
	: _State(State)
	, _Env(State, sol::create, State.globals())
{
	sol::table Meta = _Env[sol::metatable_key];
	Meta["__newindex"] = _State.script(R"(return function(_, Name) error("Client code can't assign global '" .. tostring(Name) .. "'", 2) end)").get<sol::function>();
}
//---------------------------------------------------------------------

sol::function CScriptFragmentCache::Compile(std::string_view Code, const std::string& ChunkName)
{
	auto Result = _State.load(Code, ChunkName);
	if (!Result.valid())
	{
		::Sys::Error("Lua code doesn't compile: {}"_format(Result.get<sol::error>().what()));
		return {};
	}

	sol::function Fn = Result;
	sol::set_environment(_Env, Fn);
	return Fn;
}
//---------------------------------------------------------------------

const sol::function& CScriptFragmentCache::GetExpression(CStrID Code)
{
	const auto It = _Expressions.find(Code);
	if (It != _Expressions.cend()) return It->second;

	std::string Chunk;
	Chunk.append(FragmentArgs).append("return ").append(Code.ToStringView());
	return _Expressions.emplace(Code, Compile(Chunk)).first->second;
}
//---------------------------------------------------------------------

const sol::function& CScriptFragmentCache::GetStatements(CStrID Code)
{
	const auto It = _Statements.find(Code);
	if (It != _Statements.cend()) return It->second;

	std::string Chunk;
	Chunk.append(FragmentArgs).append(Code.ToStringView());
	return _Statements.emplace(Code, Compile(Chunk)).first->second;
}
//---------------------------------------------------------------------

CStrID GetLuaCode(const Data::CData* pData)
{
	if (!pData) return {};

	if (const auto* pCode = pData->As<CStrID>()) return *pCode;

	if (const auto* pStr = pData->As<std::string>())
		::Sys::Error("Lua code must be a CStrID, use single quotes in HRD: {}"_format(*pStr));

	return {};
}
//---------------------------------------------------------------------

}
