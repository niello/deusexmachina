#include "CharacterStatLogic.h"
#include <Game/GameSession.h>
#include <Game/ECS/GameWorld.h>
#include <Character/Archetype.h>
#include <Character/StatsComponent.h>
#include <Character/StatusEffectLogic.h>
#include <Combat/DestructibleComponent.h>

//???where to cache Lua sheet interface? or recreate each time a secondary stat formula is recalculated? maps then will not speed things up!
//if not cacheable, must be a simple set of pointers to components, with O(n) direct string comparison in __index. Will then use some
//utility functions like CNumericStat* FindStat(component, string), maybe using metadata.
//???store sheet interface in CStatsComponent, reuse at each formula evaluation! if components like destructible can change in runtime, must listen add/remove!
//!!!adding components will also need an archetype to be applied to its stats!

namespace DEM::RPG
{

void RemoveStatModifiers(Game::CGameWorld& World, Game::HEntity EntityID, CStrID SourceID)
{
	//???!!!how to optimize scanning all stats? store SourceID->vector<StatID> index map? or subscribe character on modifier source lifetime events?!
	if (auto* pStats = World.FindComponent<Sh2::CStatsComponent>(EntityID))
	{
		DEM::Meta::ForEachMember<Sh2::CStatsComponent>([pStats, SourceID](auto Member)
		{
			if constexpr (std::is_same_v<DEM::Meta::TMemberValue<decltype(Member)>, CNumericStat>)
				Member.Ref(*pStats).RemoveModifiers(SourceID);
			else if constexpr (std::is_same_v<DEM::Meta::TMemberValue<decltype(Member)>, CBoolStat>)
				Member.Ref(*pStats).RemoveModifiers(SourceID);
		});

		//!!!FIXME: improve handling code! Now hard to maintain and understand!
		for (auto& Stat : pStats->TagImmunity)
			Stat.second.RemoveModifiers(SourceID);
	}
}
//---------------------------------------------------------------------

// Stats not initialized from the archetype
static constexpr std::string_view StatsWithoutDesc[] = { "BirthHP" };

template<typename TStat, typename TDesc>
static consteval auto MakeStatDescPairs()
{
	constexpr auto& StatKeys = Meta::FieldKeys<Sh2::CStatsComponent, TStat>;
	std::array<std::pair<TStat Sh2::CStatsComponent::*, std::unique_ptr<TDesc> CArchetype::*>, StatKeys.size()> Pairs{};
	for (size_t i = 0; i < StatKeys.size(); ++i)
		Pairs[i] = { StatKeys[i].Ptr, Meta::FindFieldPtr<CArchetype, std::unique_ptr<TDesc>>(StatKeys[i].Name) };
	return Pairs;
}
//---------------------------------------------------------------------

template<typename TStat, typename TDesc>
static consteval bool HaveDescs()
{
	for (const auto& Key : Meta::FieldKeys<Sh2::CStatsComponent, TStat>)
		if (!Meta::FindFieldPtr<CArchetype, std::unique_ptr<TDesc>>(Key.Name) && std::ranges::find(StatsWithoutDesc, Key.Name) == std::ranges::end(StatsWithoutDesc))
			return false;
	return true;
}
//---------------------------------------------------------------------

template<typename TStat, typename TDesc>
static void SetStatDescs(Sh2::CStatsComponent& Stats, const CArchetype& Archetype)
{
	static_assert(HaveDescs<TStat, TDesc>(), "Each stat in CStatsComponent needs a definition with the same name in CArchetype");
	static constexpr auto Pairs = MakeStatDescPairs<TStat, TDesc>();
	for (const auto& [pStat, pDesc] : Pairs)
		if (pDesc) (Stats.*pStat).SetDesc((Archetype.*pDesc).get());
}
//---------------------------------------------------------------------

void InitStats(Game::CGameWorld& World, Game::CGameSession& Session, Resources::CResourceManager& ResMgr)
{
	World.ForEachComponent<Sh2::CStatsComponent>([&ResMgr, &World, &Session](auto EntityID, Sh2::CStatsComponent& Stats)
	{
		ResMgr.RegisterResource<CArchetype>(Stats.Archetype);
		if (!Stats.Archetype) return;

		if (auto* pArchetype = Stats.Archetype->ValidateObject<CArchetype>())
		{
			//!!!TODO: need pArchetype fallback to parent (base)! better do on load, then need Ptr instead of unique_ptr for descs.

			SetStatDescs<CNumericStat, CNumericStatDefinition>(Stats, *pArchetype);
			SetStatDescs<CBoolStat, CBoolStatDefinition>(Stats, *pArchetype);

			for (const CStrID Tag : pArchetype->TagImmunity)
				Stats.TagImmunity[Tag].SetBaseValue(true);

			//!!!must init other components!

			if (auto* pDestructible = World.FindComponent<CDestructibleComponent>(EntityID))
			{
				// Logically this check is needed because damage absorption is a primary stat.
				// Technically - because this stat isn't inited with the sheet (at least for now).
				n_assert_dbg(!pArchetype->DamageAbsorption || !pArchetype->DamageAbsorption->Formula);

				for (const CStrID HitZone : pArchetype->HitZones)
				{
					// Add a hit zone with its absorption values
					auto& ZoneAbsorption = pDestructible->DamageAbsorption[HitZone];

					// Initialize all absorption stats from the same definition for now. Can change later.
					if (pArchetype->DamageAbsorption)
						for (auto& Stat : ZoneAbsorption)
							Stat.SetDesc(pArchetype->DamageAbsorption.get());
				}
			}

			// NB: now must do this after setting descs
			//???what about runtime changes?
			Stats.Sheet = new CCharacterSheet(World, EntityID);
		}
	});
}
//---------------------------------------------------------------------

bool Command_ModifyStat(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars)
{
	if (!pParams || !pVars) return false;

	const auto StatusEffectID = pVars ? pVars->Get<CStrID>(pVars->Find(CStrID("StatusEffectID")), {}) : CStrID{};
	if (StatusEffectID)
		return DEM::RPG::AddNumericStatModifierFromStatusEffect(Session, *pParams, *pVars, StatusEffectID);

	NOT_IMPLEMENTED;
	return false;
}
//---------------------------------------------------------------------

template<typename F>
static bool DoCapabilityCommand(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars, F Logic)
{
	if (!pParams || !pVars) return false;

	auto* pWorld = Session.FindFeature<Game::CGameWorld>();
	if (!pWorld) return false;

	const CStrID StatID = pParams->Get<CStrID>(CStrID("Stat"), {});
	if (!StatID) return false;

	//!!!FIXME: how to determine target universally? A command may be from status effect or not!
	const auto TargetID = pVars->Get<Game::HEntity>(pVars->Find(CStrID("StatusEffectOwner")), {});
	if (!TargetID) return false;

	auto* pStats = pWorld->FindComponent<Sh2::CStatsComponent>(TargetID);
	if (!pStats) return false;

	//!!!FIXME: how to determine source universally? A command may be from status effect or not!
	const auto Source = pVars->Get<CStrID>(pVars->Find(CStrID("StatusEffectID")), {});

	//???get from CCharacterSheet instead of metadata? need to improve stat architecture!
	auto* pStat = Meta::FindMember<CBoolStat>(*pStats, StatID.ToStringView());
	if (!pStat) return false;

	Logic(*pStat, Source);
	return true;
}
//---------------------------------------------------------------------

bool Command_EnableCapability(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars)
{
	return DoCapabilityCommand(Session, pParams, pVars, [](CBoolStat& Stat, CStrID Source) { Stat.AddEnabler(Source); });
}
//---------------------------------------------------------------------

bool Command_BlockCapability(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars)
{
	return DoCapabilityCommand(Session, pParams, pVars, [](CBoolStat& Stat, CStrID Source) { Stat.AddBlocker(Source); });
}
//---------------------------------------------------------------------

bool Command_ProtectCapability(Game::CGameSession& Session, const Data::CParams* pParams, Game::CGameVarStorage* pVars)
{
	return DoCapabilityCommand(Session, pParams, pVars, [](CBoolStat& Stat, CStrID Source) { Stat.AddImmunity(Source); });
}
//---------------------------------------------------------------------

}
