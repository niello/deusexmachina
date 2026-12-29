#include "DataAssetLoader.h"
#include <Resources/ResourceManager.h>
#include <IO/Stream.h>
#include <Data/Params.h>
#include <Data/ParamsUtils.h>

namespace Resources
{

DEM::Core::PObject CDataAssetLoader::CreateResource(CStrID UID)
{
	const char* pOutSubId;
	IO::PStream Stream = _ResMgr.CreateResourceStream(UID.CStr(), pOutSubId, IO::SAP_SEQUENTIAL);
	if (!Stream || !Stream->IsOpened()) return nullptr;

	// Read params from resource HRD
	Data::CParams Params;
	if (!ParamsUtils::LoadParamsFromHRD(*Stream, UID.ToStringView(), Params)) return nullptr;

	return CreateFromParams(Params);
}
//---------------------------------------------------------------------

}
