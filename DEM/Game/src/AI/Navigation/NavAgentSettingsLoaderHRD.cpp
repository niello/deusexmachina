#include "NavAgentSettingsLoaderHRD.h"
#include <AI/Navigation/NavAgentSettings.h>
#include <AI/Navigation/TraversalAction.h>
#include <Resources/ResourceManager.h>
#include <IO/Stream.h>
#include <Data/Buffer.h>
#include <Data/HRDParser.h>
#include <Data/SerializeToParams.h>
#include <Math/Math.h>
#include <Core/Factory.h>
#include <map>

namespace Resources
{

struct CNavAreaDesc
{
	std::vector<int> AreaTypes;
	std::string      Action;
	float            Cost = 1.f;
	bool             UseControllers = false;
};

DEM_META_BEGIN(CNavAreaDesc)
	DEM_FIELD(AreaTypes)
	DEM_FIELD(Action)
	DEM_FIELD(Cost)
	DEM_FIELD(UseControllers)
DEM_META_END

struct CNavAgentSettingsDesc
{
	std::vector<std::pair<CStrID, CNavAreaDesc>> Areas;
};

DEM_META_BEGIN(CNavAgentSettingsDesc)
	DEM_FIELD(Areas)
DEM_META_END

const DEM::Core::CRTTI& CNavAgentSettingsLoaderHRD::GetResultType() const
{
	return DEM::Core::RTTIOf<DEM::AI::CNavAgentSettings>;
}
//---------------------------------------------------------------------

DEM::Core::PObject CNavAgentSettingsLoaderHRD::CreateResource(CStrID UID)
{
	const char* pOutSubId;
	Data::PBuffer Buffer;
	{
		IO::PStream Stream = _ResMgr.CreateResourceStream(UID.CStr(), pOutSubId, IO::SAP_SEQUENTIAL);
		if (!Stream || !Stream->IsOpened()) return nullptr;
		Buffer = Stream->ReadAll();
	}
	if (!Buffer) return nullptr;

	// Read params from resource HRD
	Data::CParams Params;
	Data::CHRDParser Parser;
	if (!Parser.ParseBuffer(static_cast<const char*>(Buffer->GetConstPtr()), Buffer->GetSize(), Params)) return nullptr;

	CNavAgentSettingsDesc Desc;
	DEM::ParamsFormat::Deserialize(Params, Desc);

	std::map<U8, float> Costs;
	std::vector<DEM::AI::PTraversalAction> Actions;
	std::vector<bool> UseControllers;

	for (const auto& [AreaName, AreaDesc] : Desc.Areas)
	{
		if (AreaDesc.AreaTypes.empty()) continue;

		DEM::AI::PTraversalAction Action;
		if (!AreaDesc.Action.empty())
			Action = DEM::Core::CFactory::Instance().Create<DEM::AI::CTraversalAction>(AreaDesc.Action);

		if (!AreaDesc.UseControllers && !Action) continue;

		const bool IsCostOverridden = !n_fequal(AreaDesc.Cost, 1.f);

		for (const int AreaType : AreaDesc.AreaTypes)
		{
			if (AreaType < 0 || AreaType > 63) continue;

			const auto AreaTypeU8 = static_cast<U8>(AreaType);
			if (Actions.size() <= AreaTypeU8)
			{
				Actions.resize(AreaTypeU8 + 1);
				UseControllers.resize(AreaTypeU8 + 1);
			}
			Actions[AreaTypeU8] = Action;
			UseControllers[AreaTypeU8] = AreaDesc.UseControllers;
			if (IsCostOverridden) Costs.emplace(AreaTypeU8, AreaDesc.Cost);
		}
	}

	// TODO: read included/excluded flags

	return n_new(DEM::AI::CNavAgentSettings(std::move(Costs), std::move(Actions), std::move(UseControllers)));
}
//---------------------------------------------------------------------

}
