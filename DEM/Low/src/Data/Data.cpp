#include "Data.h"
#include <Data/DataVisit.h>
#include <Data/StringUtils.h>

namespace Data
{

template<> std::string ToString(const CData& Value)
{
	return Visit(Value, [](const auto& TypedValue) -> std::string
	{
		if constexpr (HasStringForm<std::remove_cvref_t<decltype(TypedValue)>>)
			return StringUtils::ToString(TypedValue);
		else
			return {};
	});
}
//---------------------------------------------------------------------

}
