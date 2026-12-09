#include "CharacterSheet.h"
#include <Character/StatsComponent.h>
#include <Character/Archetype.h>
#include <Game/ECS/GameWorld.h>

namespace DEM::RPG
{

void CCharacterSheet::RegisterScriptAPI(sol::state& State)
{
	auto UT = State.new_usertype<CCharacterSheet>("CCharacterSheet");

	// Pass a final value of the stat to Lua, lazy-evaluating if necessary
	UT.set_function(sol::meta_function::index, [](CCharacterSheet& Self, std::string_view Key, sol::this_state s)
	{
		auto Var = Self.FindStat(Key);

		if (const auto* ppStat = std::get_if<CNumericStat*>(&Var))
			return sol::make_object(s, (*ppStat)->Get());

		if (const auto* ppStat = std::get_if<CBoolStat*>(&Var))
			return sol::make_object(s, (*ppStat)->Get());

		return sol::object();
	});

	UT.set_function(sol::meta_function::new_index, [](CCharacterSheet&, std::string_view, sol::stack_object)
	{
		::Sys::Error("CCharacterSheet is read-only!");
	});
}
//---------------------------------------------------------------------

CCharacterSheet::CCharacterSheet(Game::CGameWorld& World, Game::HEntity EntityID)
	: _pStats(World.FindComponent<Sh2::CStatsComponent>(EntityID))
{
	if (_pStats)
	{
		for (const auto& Field : Meta::FieldKeys<Sh2::CStatsComponent, CNumericStat>)
		{
			auto& Stat = _pStats->*Field.Ptr;
			if (Stat.GetDesc() && Stat.GetDesc()->Formula) //???or set to all stats? archetype can change later?!
				Stat.SetSheet(this);
		}
	}

	// TODO: subscribe on each component's addition if it is missing and on removal if it is present
}
//---------------------------------------------------------------------

CCharacterSheet::TStat CCharacterSheet::FindStat(std::string_view Name) const
{
	if (!_pStats) return std::monostate{};

	if (auto* pStat = Meta::FindMember<CNumericStat>(*_pStats, Name))
	{
		if (!_StatTrackingStack.empty()) _StatTrackingStack.back().NumericStats.push_back(pStat);
		return pStat;
	}

	if (auto* pStat = Meta::FindMember<CBoolStat>(*_pStats, Name))
	{
		if (!_StatTrackingStack.empty()) _StatTrackingStack.back().BoolStats.push_back(pStat);
		return pStat;
	}

	return std::monostate{};
}
//---------------------------------------------------------------------

void CCharacterSheet::BeginStatAccessTracking()
{
	_StatTrackingStack.emplace_back();
}
//---------------------------------------------------------------------

CAccessedStats CCharacterSheet::EndStatAccessTracking()
{
	n_assert_dbg(!_StatTrackingStack.empty());

	CAccessedStats Stats;
	if (!_StatTrackingStack.empty())
	{
		Stats = std::move(_StatTrackingStack.back());
		_StatTrackingStack.pop_back();
	}
	return Stats;
}
//---------------------------------------------------------------------

}
