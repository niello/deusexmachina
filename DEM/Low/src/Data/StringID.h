#pragma once
#include <Data/FixedString.h>
#include <Data/Hash.h>
#include <atomic>
#include <string>

// Static string identifier. The actual string is stored only once and all CStrIDs reference it
// by pointers. That is guaranteed that each string (case-sensitive) will have its unique address
// and all CStrIDs created from this string are the same.
// CStrIDs can be compared as integers, but still store informative string data inside.

namespace Data
{

struct CStringIDRecord
{
	uint64_t              Hash;
	std::atomic<uint32_t> NextPosition;
	uint32_t              Length;
	char                  Text[8]; // Continues after the structure
};

inline constexpr CStringIDRecord EmptyStringIDRecord{ DEM::Utils::Hash(std::string_view{}) };

class CStringID
{
protected:

	const char* pString = EmptyStringIDRecord.Text;

	const CStringIDRecord& GetRecord() const { return *reinterpret_cast<const CStringIDRecord*>(pString - offsetof(CStringIDRecord, Text)); }

public:

	static CStringID Find(std::string_view Str);
	static CStringID Intern(std::string_view Str);
	static CStringID InternNew(std::string_view Str);

	static const CStringID Empty;

	constexpr CStringID() = default;

	uintptr_t        GetID() const { return reinterpret_cast<uintptr_t>(pString); }
	uint64_t         GetHash() const { return GetRecord().Hash; }
	const char*      CStr() const { return pString; }
	std::string      ToString() const { return std::string(ToStringView()); }
	std::string_view ToStringView() const { return { pString, GetRecord().Length }; }

	constexpr bool   IsValid() const { return pString != EmptyStringIDRecord.Text; }
	constexpr explicit operator bool() const { return IsValid(); }

	auto             operator <=>(const CStringID& Other) const noexcept = default;
	constexpr bool   operator ==(const CStringID& Other) const noexcept = default;
	bool             operator ==(std::string_view Other) const { return ToStringView() == Other; }
};

inline constexpr CStringID CStringID::Empty;

inline auto format_as(CStringID ID) { return ID.ToStringView(); }

}

using CStrID = Data::CStringID;

namespace DEM::Literals
{

template<Data::CFixedString Str>
inline constinit std::atomic<CStrID> LiteralID;

// Inlining would copy the initialization into every use
template<Data::CFixedString Str>
DEM_NO_INLINE CStrID InternLiteral()
{
	const CStrID ID = CStrID::InternNew(Str.View());
	LiteralID<Str>.store(ID, std::memory_order_release);
	return ID;
}

template<Data::CFixedString Str>
DEM_FORCE_INLINE CStrID operator ""_sid()
{
	const CStrID ID = LiteralID<Str>.load(std::memory_order_acquire);
	return ID ? ID : InternLiteral<Str>();
}

}

namespace std
{

// Hash raw pointer only, don't use string contents
template<>
struct hash<CStrID>
{
	size_t operator()(const CStrID _Keyval) const noexcept
	{
		return static_cast<size_t>(DEM::Utils::Hash(_Keyval.GetID()));
	}
};

}
