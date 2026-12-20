#pragma once
#include <Data/TextResolver.h>
#include <sol/sol.hpp>

// A text resolver which substitutes values of Lua expressions

namespace DEM::Scripting
{
	class CScriptFragmentCache;
}

namespace /*DEM::*/Data
{

class CLuaTextResolver : public ITextResolver
{
public:

	DEM::Scripting::CScriptFragmentCache& _Fragments;
	sol::object                           _Vars;

	CLuaTextResolver(DEM::Scripting::CScriptFragmentCache& Fragments, sol::object Vars) : _Fragments(Fragments), _Vars(std::move(Vars)) {}

	virtual bool ResolveToken(std::string_view In, CStringAppender Out) override;
};

inline PTextResolver CreateTextResolver(DEM::Scripting::CScriptFragmentCache& Fragments, sol::object Vars)
{
	return new CLuaTextResolver(Fragments, std::move(Vars));
}
//---------------------------------------------------------------------

}
