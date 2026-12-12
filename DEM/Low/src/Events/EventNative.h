#pragma once
#include <Events/EventBase.h>

// Native event uniquely identified by RTTI. Subclass it and add fields for parameters.
// Native events are compile-time objects and offer more performance over parametrized
// ones for the cost of additional class declaration and no runtime flexibility.

// NB: this MUST be declared in all native event classes!
#define NATIVE_EVENT_DECL(ParentClass) \
	DEM_RTTI(ParentClass) \
public: \
	virtual ::Events::CEventID GetID() const override { return &DEM::Core::RTTIOf<std::remove_cvref_t<decltype(*this)>>; } \
private:

namespace Events
{

class CEventNative: public CEventBase
{
	NATIVE_EVENT_DECL(CEventBase);
};

}
