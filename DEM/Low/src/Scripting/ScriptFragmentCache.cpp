#include "ScriptFragmentCache.h"
#include <Data/Data.h>
#include <System/System.h>
#include <magic_enum/magic_enum.hpp>

namespace DEM::Scripting
{
// CStrID records are placed in units of their alignment, so the low bits of IDs are zero
static_assert(offsetof(Data::CStringIDRecord, Text) % alignof(Data::CStringIDRecord) == 0);
static_assert(static_cast<size_t>(magic_enum::enum_values<ELuaFragmentKind>().back()) < alignof(Data::CStringIDRecord));

size_t CScriptFragmentCache::CKeyHash::operator()(const CKey& Key) const noexcept
{
	// Replaces HashCombine(HashCombine(Code, Args), Kind): Kind goes into the free low bits of Code,
	// which keeps keys unique with one multiply less
	const uintptr_t CodeAndKind = Key.Code.GetID() | static_cast<uintptr_t>(Key.Kind);
	return static_cast<size_t>(Utils::HashCombine(CodeAndKind, Key.Args.GetID()));
}
//---------------------------------------------------------------------

CScriptFragmentCache::CScriptFragmentCache(sol::state_view State)
	: _State(State)
	, _Env(State, sol::create, State.globals())
{
	sol::table Meta = _Env[sol::metatable_key];
	Meta["__newindex"] = _State.script(R"(return function(_, Name) error("Client code can't assign global '" .. tostring(Name) .. "'", 2) end)").get<sol::function>();
}
//---------------------------------------------------------------------

sol::function CScriptFragmentCache::Compile(std::string_view Chunk, std::string_view ChunkName)
{
	auto Result = _State.load(Chunk, std::string(ChunkName));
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

const sol::function& CScriptFragmentCache::Get(CStrID Code, CStrID Args, ELuaFragmentKind Kind)
{
	const CKey Key{ Code, Args, Kind };
	const auto It = _Fragments.find(Key);
	if (It != _Fragments.cend()) return It->second;

	// Everything is on one line so that error line numbers match the code
	std::string Chunk;
	if (Args) Chunk.append("local ").append(Args.ToStringView()).append(" = ...; ");
	if (Kind == ELuaFragmentKind::Expression) Chunk.append("return ");
	Chunk.append(Code.ToStringView());

	return _Fragments.emplace(Key, Compile(Chunk, Code.ToStringView())).first->second;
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
