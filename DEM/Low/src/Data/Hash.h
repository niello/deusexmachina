#pragma once
#include "MurmurHash3.h"
#include <string_view>

// Hash functions

namespace DEM::Utils
{

constexpr int WangIntegerHash(int Key)
{
	//if (sizeof(void*)==8) RealKey = Key[0] + Key[1];

	// Don't remember where I found it
	//Key = ~Key + (Key << 15); // Key = (Key << 15) - Key - 1;
	//Key = Key ^ (Key >> 12);
	//Key = Key + (Key << 2);
	//Key = Key ^ (Key >> 4);
	//Key = Key * 2057; // Key = (Key + (Key << 3)) + (Key << 11);
	//Key = Key ^ (Key >> 16);

	// Bullet Physics variant
	Key += ~(Key << 15);
	Key ^= (Key >> 10);
	Key += (Key << 3);
	Key ^= (Key >> 6);
	Key += ~(Key << 11);
	Key ^= (Key >> 16);
	return Key;
}
//---------------------------------------------------------------------

constexpr uint32_t Hash(const char* pData, size_t Length)
{
	uint32_t Result = 0;
	if (pData && Length)
		MurmurHash3_x86_32(pData, static_cast<int>(Length), 0xB0F57EE3, &Result);
	return Result;
}
//---------------------------------------------------------------------

// FIXME: can't be constexpr until C++26 (static_cast from void* in constant evaluation)
inline uint32_t Hash(const void* pData, size_t Length)
{
	return Hash(static_cast<const char*>(pData), Length);
}
//---------------------------------------------------------------------

constexpr uint32_t Hash(std::string_view Str)
{
	return Hash(Str.data(), Str.size());
}
//---------------------------------------------------------------------

constexpr uint32_t Hash(const char* pStr)
{
	return pStr ? Hash(std::string_view{ pStr }) : 0;
}
//---------------------------------------------------------------------

template<class T> constexpr uint32_t Hash(const T& Key)
{
	//???what about smaller than int? what about x64 pointers?
	if (sizeof(T) == sizeof(int)) return WangIntegerHash(*reinterpret_cast<const int*>(&Key));
	else return Hash(&Key, sizeof(T));
}
//---------------------------------------------------------------------

template<> constexpr uint32_t Hash<const char*>(const char* const& Key)
{
	return Hash(std::string_view{ Key });
}
//---------------------------------------------------------------------

}

namespace DEM::Literals
{

constexpr auto operator ""_hash(const char* pData, size_t Length)
{
	return DEM::Utils::Hash(pData, Length);
}
//---------------------------------------------------------------------

}
