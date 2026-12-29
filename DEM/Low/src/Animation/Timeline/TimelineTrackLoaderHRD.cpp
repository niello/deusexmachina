#include "TimelineTrackLoaderHRD.h"
#include <Animation/Timeline/TimelineTrack.h>
#include <Resources/ResourceManager.h>
#include <IO/Stream.h>
#include <Data/Params.h>
#include <Data/DataArray.h>
#include <Data/ParamsUtils.h>

namespace Resources
{

const DEM::Core::CRTTI& CTimelineTrackLoaderHRD::GetResultType() const
{
	return DEM::Core::RTTIOf<DEM::Anim::CTimelineTrack>;
}
//---------------------------------------------------------------------

DEM::Core::PObject CTimelineTrackLoaderHRD::CreateResource(CStrID UID)
{
	// TODO: can support optional multiple templates in one file through sub-ID
	const char* pOutSubId;
	IO::PStream Stream = _ResMgr.CreateResourceStream(UID.CStr(), pOutSubId, IO::SAP_SEQUENTIAL);
	if (!Stream || !Stream->IsOpened()) return nullptr;

	// Read params from resource HRD
	Data::CParams Params;
	if (!ParamsUtils::LoadParamsFromHRD(*Stream, UID.ToStringView(), Params)) return nullptr;

	NOT_IMPLEMENTED;
	return nullptr;
}
//---------------------------------------------------------------------

}
