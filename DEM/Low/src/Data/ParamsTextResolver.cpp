#include "ParamsTextResolver.h"
#include <Data/DataVisit.h>

using namespace std::string_view_literals;

namespace /*DEM::*/Data
{

bool CParamsTextResolver::ResolveToken(std::string_view In, CStringAppender Out)
{
	if (!_Params) return false;

	auto* pParam = _Params->Find(In.substr(1, In.size() - 2));
	if (!pParam) return false;

	return Visit(pParam->GetRawValue(), [&Out](const auto& TypedValue)
	{
		if constexpr (HasStringForm<std::remove_cvref_t<decltype(TypedValue)>>)
		{
			Out.Append(StringUtils::ToString(TypedValue));
			return true;
		}
		else return false;
	});
}
//---------------------------------------------------------------------

}
