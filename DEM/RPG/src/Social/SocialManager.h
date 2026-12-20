#pragma once
#include <Core/RTTIBaseClass.h>
#include <Data/StringID.h>
#include <Data/Ptr.h>
#include <Data/Metadata.h>
#include <Resources/Resource.h>
#include <map>

// Social dynamics manager keeps track of factions, reputation, disposition, crimes etc

namespace DEM::Game
{
	class CGameSession;
	class CGameWorld;
}

namespace Data
{
	using PParams = Ptr<class CParams>;
}

namespace DEM::Scripting
{
	class CScriptAsset;
}

namespace DEM::RPG
{

struct CFactionInfo
{
	std::map<CStrID, float>                          Relations;
	Resources::CResourceRef<Scripting::CScriptAsset> Script;
	float                                            GoodReputation = 0.f; //???or int, and divide by deed to reputation coeff when calc result?
	float                                            BadReputation = 0.f; //???or int, and divide by deed to reputation coeff when calc result?
	//  - deed to reputation coeff
	//  - ???unpaid crime accumulator?
};

DEM_META_BEGIN(CFactionInfo)
	DEM_FIELD(Relations)
	DEM_FIELD(Script)
	DEM_FIELD(GoodReputation)
	DEM_FIELD(BadReputation)
DEM_META_END

class CSocialManager: public DEM::Core::CRTTIBaseClass
{
private:

	Game::CGameSession& _Session;

	std::map<CStrID, CFactionInfo> _Factions;
	std::map<CStrID, U32>          _PartyTraits;   // Counters for various types of behaviour expressed by party members (Kind, Aggressive, Honest etc)
	std::set<CStrID>               _PartyFactions; //???need here? 'Party' by default but can add more by joining factions or using disguise.
	// balance constants (here or load everything to global/session vars?)

public:

	CSocialManager(Game::CGameSession& Owner);

	void                LoadFactions(const Data::PParams& Desc);
	const CFactionInfo* FindFaction(CStrID ID) const;
	void                AddPartyFaction(CStrID ID) { _PartyFactions.insert(ID); }
	U32                 GetPartyTrait(CStrID ID) const;
	const auto&         GetPartyFactions() const { return _PartyFactions; } //???or need a single Party faction and assign additional factions to characters?
};

}
