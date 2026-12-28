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

// Position of a record is a block index (high 16 bits) and an offset in alignment units (low 16 bits), 0 is the empty record
struct CStringIDRecord
{
	uint64_t              Hash;
	std::atomic<uint32_t> NextPosition; // 0 means the end of a chain
	uint16_t              Length;
	uint16_t              Offset;       // From the block start in units
	char                  Text[8];      // Continues after the structure
};

inline constexpr CStringIDRecord EmptyStringIDRecord{ DEM::Utils::Hash(std::string_view{}) };

// Takes half the space of CStringID but must be converted back for use
struct CStrIDPosition
{
	uint32_t Value = 0; // 0 for an empty string

	constexpr bool operator ==(const CStrIDPosition&) const noexcept = default;
};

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
	explicit CStringID(CStrIDPosition Position);

	uintptr_t        GetID() const { return reinterpret_cast<uintptr_t>(pString); }
	uint64_t         GetHash() const { return GetRecord().Hash; }
	const char*      CStr() const { return pString; }
	std::string      ToString() const { return std::string(ToStringView()); }
	std::string_view ToStringView() const { return { pString, GetRecord().Length }; }

	constexpr bool   IsValid() const { return pString != EmptyStringIDRecord.Text; }
	constexpr explicit operator bool() const { return IsValid(); }

	explicit operator CStrIDPosition() const
	{
		if (!IsValid()) return {};

		// The first unit of a block stores the block index
		const auto& Record = GetRecord();
		const char* pBlock = reinterpret_cast<const char*>(&Record) - Record.Offset * alignof(CStringIDRecord);
		return { *reinterpret_cast<const uint32_t*>(pBlock) << 16 | Record.Offset };
	}

	auto             operator <=>(const CStringID& Other) const noexcept = default;
	constexpr bool   operator ==(const CStringID& Other) const noexcept = default;
	bool             operator ==(std::string_view Other) const { return ToStringView() == Other; }
};

inline constexpr CStringID CStringID::Empty;

inline auto format_as(CStringID ID) { return ID.ToStringView(); }

}

using CStrID = Data::CStringID;
using CStrIDPosition = Data::CStrIDPosition;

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
