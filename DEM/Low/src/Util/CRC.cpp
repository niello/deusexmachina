#include <Util/UtilFwd.h>
#include <array>

// A CRC calculation routine

namespace Util
{

static constexpr std::array<uint32_t, 256> BuildCRCTable()
{
	constexpr uint32_t CRCKey = 0x04c11db7;
	std::array<uint32_t, 256> Table{};
	for (uint32_t i = 0; i < 256; ++i)
	{
		uint32_t Reg = i << 24;
		for (int j = 0; j < 8; ++j)
		{
			bool TopBit = (Reg & 0x80000000) != 0;
			Reg <<= 1;
			if (TopBit) Reg ^= CRCKey;
		}
		Table[i] = Reg;
	}
	return Table;
}
//---------------------------------------------------------------------

static constexpr auto CRCTable = BuildCRCTable();

uint32_t CalcCRC(const U8* pData, UPTR Size)
{
	uint32_t Checksum = 0;
	for (UPTR i = 0; i < Size; ++i)
	{
		uint32_t Top = Checksum >> 24;
		Top ^= pData[i];
		Checksum = (Checksum << 8) ^ CRCTable[Top];
	}
	return Checksum;
}
//---------------------------------------------------------------------

}