#include "StringID.h"
#include <System/System.h>
#include <mutex>
#if defined(_MSC_VER)
#include <crtdbg.h>
#endif

namespace Data
{
// Parts have separate locks for adding strings from several threads
constexpr size_t PART_COUNT = 1;
constexpr size_t INITIAL_BUCKET_COUNT = 65536;

constexpr uint32_t PART_BITS = std::countr_zero(PART_COUNT); // log2
constexpr uint32_t INITIAL_BITS = std::countr_zero(INITIAL_BUCKET_COUNT); // log2
static_assert(std::has_single_bit(PART_COUNT) && std::has_single_bit(INITIAL_BUCKET_COUNT) && PART_COUNT < INITIAL_BUCKET_COUNT);

constexpr size_t MAX_BLOCK_COUNT = 0x10000;
constexpr size_t BLOCK_SIZE = 65536;
constexpr size_t UNIT_SIZE = alignof(CStringIDRecord);

using CBucket = std::atomic<uint32_t>;

static constinit void*                 Blocks[MAX_BLOCK_COUNT]{ const_cast<CStringIDRecord*>(&EmptyStringIDRecord) };
static constinit std::atomic<uint32_t> BlockCount = 1;
static constinit CBucket               InitialBuckets[INITIAL_BUCKET_COUNT]{};

// This memory is never freed because static objects may use strings until the very end.
// We mark it _CRT_BLOCK so it is not reported as a leak in n_dbgmeminit check on exit.
static char* AllocatePermanently(size_t Size)
{
#if defined(_MSC_VER)
	return static_cast<char*>(_malloc_dbg(Size, _CRT_BLOCK, __FILE__, __LINE__));
#else
	return static_cast<char*>(std::malloc(Size));
#endif
}
//---------------------------------------------------------------------

static CStringIDRecord* GetRecordByPosition(uint32_t Position)
{
	return reinterpret_cast<CStringIDRecord*>(static_cast<char*>(Blocks[Position >> 16]) + (Position & 0xffff) * UNIT_SIZE);
}
//---------------------------------------------------------------------

static uint32_t AddBlock(size_t Size)
{
	const uint32_t Index = BlockCount.fetch_add(1, std::memory_order_relaxed);
	if (Index >= MAX_BLOCK_COUNT) ::Sys::Error("CStringID > no space for interned strings\n");
	Blocks[Index] = AllocatePermanently(Size);
	::new (Blocks[Index]) uint32_t(Index);
	return Index << 16 | 1;
}
//---------------------------------------------------------------------

// Split-ordered hash table: chains are sorted by hash, a bucket is a range of hashes, growing cuts all ranges in half.
// Find takes no lock, so existing records and buckets must never move.
class alignas(64) CStringIDTable
{
protected:

	std::atomic<uint32_t> _Bits = INITIAL_BITS;
	CBucket*              _AddedBuckets[32]{}; // This limit is never reached even with worst parameters
	std::mutex            _Mutex;
	size_t                _Count = 0;
	uint32_t              _FreePosition = BLOCK_SIZE / UNIT_SIZE; // Block 0 has only the empty record

	CBucket& GetBucket(uint64_t Hash, uint32_t Bits) const
	{
		// The last set bit of the bucket index tells which growth added the bucket
		const uint32_t ZeroCount = std::countr_zero(Hash >> (64 - Bits));
		if (Bits <= INITIAL_BITS + ZeroCount) return InitialBuckets[Hash >> (64 - INITIAL_BITS)];
		const uint32_t OldBits = Bits - ZeroCount - 1;
		return _AddedBuckets[OldBits - INITIAL_BITS][(Hash << PART_BITS) >> (64 + PART_BITS - OldBits)];
	}

	void Grow(uint64_t Hash)
	{
		const uint32_t Bits = _Bits.load(std::memory_order_relaxed);
		const size_t OldCount = (size_t(1) << Bits) / PART_COUNT;
		const uint64_t FirstIndex = (Hash >> (64 - Bits)) / OldCount * OldCount;
		auto* pNewBuckets = reinterpret_cast<CBucket*>(AllocatePermanently(OldCount * sizeof(CBucket)));
		for (size_t i = 0; i < OldCount; ++i)
		{
			const uint64_t RangeStart = (FirstIndex + i) << (64 - Bits);
			const uint64_t RangeMiddle = RangeStart | (uint64_t(1) << (63 - Bits));
			uint32_t Position = GetBucket(RangeStart, Bits).load(std::memory_order_relaxed);
			while (Position && GetRecordByPosition(Position)->Hash < RangeMiddle)
				Position = GetRecordByPosition(Position)->NextPosition.load(std::memory_order_relaxed);
			::new (pNewBuckets + i) CBucket(Position);
		}
		_AddedBuckets[Bits - INITIAL_BITS] = pNewBuckets;
		_Bits.store(Bits + 1, std::memory_order_release);
	}

	uint32_t AllocateRecord(size_t Size)
	{
		// Long strings get their own block, so at most a quarter of a shared block is left unused
		if (Size > BLOCK_SIZE / 4) return AddBlock(UNIT_SIZE + Size);
		if ((_FreePosition & 0xffff) * UNIT_SIZE + Size > BLOCK_SIZE) _FreePosition = AddBlock(BLOCK_SIZE);
		const uint32_t Position = _FreePosition;
		_FreePosition += static_cast<uint32_t>(Size / UNIT_SIZE);
		return Position;
	}

public:

	const CStringIDRecord* Find(std::string_view Str, uint64_t Hash, std::atomic<uint32_t>*& pLink) const
	{
		pLink = &GetBucket(Hash, _Bits.load(std::memory_order_acquire));
		while (const uint32_t Position = pLink->load(std::memory_order_acquire))
		{
			auto* pRecord = GetRecordByPosition(Position);
			if (pRecord->Hash >= Hash)
			{
				if (pRecord->Hash > Hash) break;
				if (std::string_view(pRecord->Text, pRecord->Length) == Str) return pRecord;
			}
			pLink = &pRecord->NextPosition;
		}
		return nullptr;
	}

	DEM_NO_INLINE const CStringIDRecord* FindOrAdd(std::string_view Str, uint64_t Hash)
	{
		if (Str.size() > std::numeric_limits<uint16_t>::max()) ::Sys::Error("CStringID > too long string\n");

		std::lock_guard Lock(_Mutex);

		// Must be before Find, because growing invalidates pLink
		if (_Count >= (size_t(1) << _Bits.load(std::memory_order_relaxed)) / PART_COUNT) Grow(Hash);

		std::atomic<uint32_t>* pLink;
		if (const auto* pRecord = Find(Str, Hash, pLink)) return pRecord;

		const size_t Size = (offsetof(CStringIDRecord, Text) + Str.size() + 1 + UNIT_SIZE - 1) & ~(UNIT_SIZE - 1);
		const uint32_t Position = AllocateRecord(Size);
		auto* pRecord = ::new (GetRecordByPosition(Position)) CStringIDRecord{ Hash, pLink->load(std::memory_order_relaxed), static_cast<uint16_t>(Str.size()), static_cast<uint16_t>(Position) };
		char* pText = reinterpret_cast<char*>(pRecord) + offsetof(CStringIDRecord, Text);
		std::memcpy(pText, Str.data(), Str.size());
		pText[Str.size()] = 0;
		pLink->store(Position, std::memory_order_release);
		++_Count;
		return pRecord;
	}
};

static constinit CStringIDTable Tables[PART_COUNT];

static CStringIDTable& GetTable(uint64_t Hash)
{
	// Two shifts because with one part it would be a shift by 64, which is UB
	return Tables[Hash >> 32 >> (32 - PART_BITS)];
}
//---------------------------------------------------------------------

CStringID::CStringID(CStrIDPosition Position)
	: pString(GetRecordByPosition(Position.Value)->Text)
{
}
//---------------------------------------------------------------------

CStringID CStringID::Find(std::string_view Str)
{
	CStringID Result;
	const uint64_t Hash = DEM::Utils::Hash(Str);
	std::atomic<uint32_t>* pLink;
	if (const auto* pRecord = GetTable(Hash).Find(Str, Hash, pLink)) Result.pString = pRecord->Text;
	return Result;
}
//---------------------------------------------------------------------

CStringID CStringID::Intern(std::string_view Str)
{
	CStringID Result;
	if (Str.empty()) return Result;
	const uint64_t Hash = DEM::Utils::Hash(Str);
	auto& Table = GetTable(Hash);
	std::atomic<uint32_t>* pLink;
	const auto* pRecord = Table.Find(Str, Hash, pLink);
	Result.pString = (pRecord ? pRecord : Table.FindOrAdd(Str, Hash))->Text;
	return Result;
}
//---------------------------------------------------------------------

CStringID CStringID::InternNew(std::string_view Str)
{
	CStringID Result;
	if (Str.empty()) return Result;
	const uint64_t Hash = DEM::Utils::Hash(Str);
	Result.pString = GetTable(Hash).FindOrAdd(Str, Hash)->Text;
	return Result;
}
//---------------------------------------------------------------------

}
