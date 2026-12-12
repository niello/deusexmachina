#include "Utils.h"
#include <Logging.h>
#include <MurmurHash3.h>
#include <array>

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

std::vector<std::string> SplitString(const std::string& Str, char Sep)
{
	std::vector<std::string> result;

	auto i = Str.begin();
	const auto& iEnd = Str.end();
	while (i != iEnd)
	{
		const auto& j = std::find(i, iEnd, Sep);
		result.emplace_back(i, j);
		i = j == iEnd ? iEnd : j + 1;
	}

	return std::move(result);
}
//---------------------------------------------------------------------

uint32_t CalcCRC(const uint8_t* pData, size_t Size)
{
	uint32_t Checksum = 0;
	for (size_t i = 0; i < Size; ++i)
	{
		uint32_t Top = Checksum >> 24;
		Top ^= pData[i];
		Checksum = (Checksum << 8) ^ CRCTable[Top];
	}
	return Checksum;
}
//---------------------------------------------------------------------

int ClassNameHash(std::string_view ClassName)
{
	uint32_t Result = 0;
	if (!ClassName.empty())
		MurmurHash3_x86_32(ClassName.data(), static_cast<int>(ClassName.size()), 0xB0F57EE3, &Result);
	return static_cast<int>(Result);
}
//---------------------------------------------------------------------

void WriteData(std::ostream& Stream, const Data::CData& Value)
{
	WriteStream(Stream, static_cast<uint8_t>(Value.GetTypeID()));

	if (Value.IsVoid()) return;
	else if (Value.IsA<bool>()) WriteStream<bool>(Stream, Value);
	else if (Value.IsA<int>()) WriteStream<int>(Stream, Value);
	else if (Value.IsA<float>()) WriteStream<float>(Stream, Value);
	else if (Value.IsA<std::string>()) WriteStream<std::string>(Stream, Value);
	else if (Value.IsA<CStrID>()) WriteStream<CStrID>(Stream, Value);
	else if (Value.IsA<float3>()) WriteStream<float3>(Stream, Value);
	else if (Value.IsA<float4>()) WriteStream<float4>(Stream, Value);
	else if (Value.IsA<Data::CParams>()) WriteStream<Data::CParams>(Stream, Value);
	else if (Value.IsA<Data::CDataArray>()) WriteStream<Data::CDataArray>(Stream, Value);
	//else assert
}
//---------------------------------------------------------------------

bool CopyFile(const std::filesystem::path& SrcPath, const std::filesystem::path& DestPath, CThreadSafeLog* pLog)
{
	std::filesystem::create_directories(DestPath.parent_path());
	std::error_code ec;
	if (!std::filesystem::copy_file(SrcPath, DestPath, std::filesystem::copy_options::overwrite_existing, ec))
	{
		if (pLog) pLog->LogError("Error copying " + SrcPath.generic_string() + " to " + DestPath.generic_string() + ":\n" + ec.message());
		return false;
	}
	return true;
}
//---------------------------------------------------------------------
