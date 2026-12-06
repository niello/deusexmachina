#pragma once
#include <Core/Object.h>
#include <Data/Metadata.h>
#include <Data/StringID.h>
#include <map>

// Blend profile scales a blend duration per bone. Bones are matched by ID, not bound to a specific skeleton.
// A bone not listed in the profile inherits its parent's scale, and a default root scale is 1.
// Zero scale makes a bone snap without blending.

namespace DEM::Anim
{

class CBlendProfile : public DEM::Core::CObject
{
	RTTI_CLASS_DECL(DEM::Anim::CBlendProfile, DEM::Core::CObject);

public:

	std::map<CStrID, float> BoneDurationScales;
};

using PBlendProfile = Ptr<CBlendProfile>;

}

namespace DEM::Meta
{

template<> constexpr auto RegisterClassName<DEM::Anim::CBlendProfile>() { return "DEM::Anim::CBlendProfile"; }
template<> constexpr auto RegisterMembers<DEM::Anim::CBlendProfile>()
{
	return std::make_tuple
	(
		DEM_META_MEMBER_FIELD(Anim::CBlendProfile, BoneDurationScales)
	);
}

}
