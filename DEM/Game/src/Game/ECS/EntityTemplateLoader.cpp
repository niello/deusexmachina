#include "EntityTemplateLoader.h"
#include <Game/ECS/EntityTemplate.h>
#include <Resources/ResourceManager.h>
#include <IO/Stream.h>
#include <Data/ParamsUtils.h>

namespace Resources
{

const DEM::Core::CRTTI& CEntityTemplateLoader::GetResultType() const
{
	return DEM::Core::RTTIOf<DEM::Game::CEntityTemplate>;
}
//---------------------------------------------------------------------

DEM::Core::PObject CEntityTemplateLoader::CreateResource(CStrID UID)
{
	// TODO: can support optional multiple templates in one file through sub-ID
	const char* pOutSubId;
	IO::PStream Stream = _ResMgr.CreateResourceStream(UID.CStr(), pOutSubId, IO::SAP_SEQUENTIAL);
	if (!Stream || !Stream->IsOpened()) return nullptr;

	// Read params from resource HRD
	Data::CParams Params;
	if (!ParamsUtils::LoadParamsFromHRD(*Stream, UID.ToStringView(), Params)) return nullptr;

	// Recurse to base files, merge them into main params
	std::string BaseName;
	while (Params.TryGet(BaseName, "_Base_"_sid))
	{
		Params.Remove("_Base_"_sid);

		// TODO: can support optional multiple templates in one file through sub-ID
		const char* pOutBaseSubId;
		IO::PStream BaseStream = _ResMgr.CreateResourceStream(BaseName.c_str(), pOutBaseSubId, IO::SAP_SEQUENTIAL);
		if (!BaseStream || !BaseStream->IsOpened()) return nullptr;

		Data::CParams BaseParams;
		if (!ParamsUtils::LoadParamsFromHRD(*BaseStream, BaseName, BaseParams)) return nullptr;

		BaseParams.Merge(Params, Data::Merge_AddNew | Data::Merge_Replace | Data::Merge_Deep | Data::Merge_DeleteNulls);
		Params = std::move(BaseParams);
	}

	return n_new(DEM::Game::CEntityTemplate(std::move(Params)));
}
//---------------------------------------------------------------------

}
