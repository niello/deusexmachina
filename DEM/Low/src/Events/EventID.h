#pragma once
#include <StdDEM.h>
#include <Core/RTTI.h>
#include <Data/StringID.h>

// Event ID standardizes the identification process for Native & Parametrized events.
// We use the fact that any C++ object has its unique address, so all native events
// identified by RTTI and all parametrized events identified by StrIDs are unique.

namespace Events
{

struct CEventID
{
	const void* ID = nullptr;

	CEventID() = default;
	CEventID(CStrID _ID): ID(_ID ? _ID.CStr() : nullptr) {}
	CEventID(const DEM::Core::CRTTI* _RTTI): ID(_RTTI) {}
	CEventID(const DEM::Core::CRTTI& _RTTI): ID(&_RTTI) {}

	explicit operator bool() const { return !!ID; }

	bool operator ==(const CEventID& Other) const = default;
};

}

namespace std
{

template<>
struct hash<Events::CEventID>
{
	std::size_t operator()(Events::CEventID Value) const
	{
		// NB: the pointer hash is calculated intentionally, not a string one!
		return static_cast<std::size_t>(DEM::Utils::Hash(Value.ID));
	}
};

}
