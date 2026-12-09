#pragma once
#include <Core/Object.h>
#include <Data/Metadata.h>
#include <Data/StringID.h>
#include <map>

// Stores an equipment of a character, including quick slots

namespace DEM::RPG
{

class CEquipmentScheme : public DEM::Core::CObject
{
	RTTI_CLASS_DECL(CEquipmentScheme, DEM::Core::CObject);

public:

	std::map<CStrID, U8>          SlotTypes; // Slot type -> number of slots
	std::map<CStrID, CStrID>      Slots;     // Slot ID -> slot type
	std::map<CStrID, std::string> SlotBones; // Slot ID -> bone name or path
	U8                            HandCount = 2;

	void OnPostLoad()
	{
		// Generate slots from types and numbers
		for (const auto [Type, Count] : SlotTypes)
		{
			if (Count == 1)
				Slots.emplace(Type, Type);
			else
				for (size_t i = 1; i <= Count; ++i)
					Slots.emplace(CStrID((Type.ToString() + std::to_string(i)).c_str()), Type);
		}
	}
};

using PEquipmentScheme = Ptr<CEquipmentScheme>;

DEM_META_BEGIN(CEquipmentScheme)
	DEM_FIELD(SlotTypes)
	DEM_FIELD(SlotBones)
	DEM_FIELD(HandCount)
DEM_META_END

}
