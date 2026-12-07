#pragma once
#include "WorkStealingQueue.h"
#include <System/Allocators/HalfSafePool.h>
#include <Math/WELL512.h>

// Implements a worker thread logic. After construction, all its fields and methods must be accessed
// from the corresponding worker thread only unless explicitly stated otherwise.

namespace DEM::Jobs
{
class CJobSystem;
using CJobCounter = std::shared_ptr<std::atomic<uint32_t>>; // TODO: make pool and handle manager to use fast and safe handles?

enum EJobType : uint8_t
{
	Normal = 0, // Computational job that uses ~100% of CPU
	Sleepy,     // IO or other waiting job that uses significantly less than 100% of CPU

	Count
};

// Each job takes whole cache lines, so that a worker executing a stolen job never fights over a line with the owner
// creating jobs next to it. On x86 a job fits one line. On x64 std::function alone is 64 bytes and a job takes two
// lines, so it is aligned to 128 to stay within one pair of lines fetched together by the adjacent-line prefetcher.
inline constexpr size_t JOB_ALIGNMENT = (sizeof(void*) > 4) ? 128 : std::hardware_constructive_interference_size;

struct alignas(JOB_ALIGNMENT) CJob
{
	std::function<void()> Function;
	CJobCounter           Counter;     // An optional counter decremented on this job completion. External code may wait on it.
	uint8_t               WorkerIndex; // For finding a per-thread pool where the job is created

	template<typename F> CJob(uint8_t WorkerIndex_, F f)
		: Function(std::move(f)), WorkerIndex(WorkerIndex_)
	{}

	template<typename F> CJob(uint8_t WorkerIndex_, F f, const CJobCounter& Counter_)
		: Function(std::move(f)), WorkerIndex(WorkerIndex_), Counter(Counter_)
	{}
};
static_assert(sizeof(CJob) <= alignof(CJob), "A job doesn't fit into JOB_ALIGNMENT bytes and takes more cache lines than intended");

class CWorker final
{
protected:

	CWorkStealingQueue<CJob*> _Queue[EJobType::Count];
	CJobSystem*               _pOwner = nullptr;
	CHalfSafePool<CJob>       _JobPool; //???how to ensure that the job is destroyed by the same pool it was created and from the same thread? Or pool must be lockable/lock-free and so shared (no reason to have per thread then)?
	std::string               _Name;
	uint8_t                   _Index = std::numeric_limits<uint8_t>().max();
	uint8_t                   _JobTypeMask = ~0; //???or initializer list instead of mask?! can tune priorities between types!

	std::mutex                _WaitJobsMutex;
	std::condition_variable   _WaitJobsCV;

	void PushJob(EJobType Type, CJob* pJob);
	void DoJob(CJob& Job);
	void CancelJob(CJob* pJob);

	CJob* PopJob()
	{
		// Search for allowed job in our own queue
		for (uint8_t i = 0; i < EJobType::Count; ++i)
			if (_JobTypeMask & ENUM_MASK(i))
				if (auto pJob = _Queue[i].Pop())
					return pJob;
		return nullptr;
	}

	template<typename F>
	DEM_FORCE_INLINE CJob* AllocateJob(F f)
	{
		static_assert(!std::is_same_v<F, std::nullptr_t>, "Should not pass nullptr as job!");
		return _JobPool.Construct(_Index, std::move(f));
	}

	template<typename F>
	DEM_FORCE_INLINE CJob* AllocateJob(CJobCounter& Counter, F f)
	{
		static_assert(!std::is_same_v<F, std::nullptr_t>, "Should not pass nullptr as job!");

		// Counter must be incremented and assigned to the job before it is pushed to the queue.
		// Otherwise the job may be executed immediately and the counter will never be decremented.
		if (!Counter)
			Counter.reset(new std::atomic<uint32_t>(1));
		else
			Counter->fetch_add(1, std::memory_order_relaxed);

		return _JobPool.Construct(_Index, std::move(f), Counter);
	}

	// Implements https://taskflow.github.io/taskflow/icpads20.pdf with some changes
	template<typename TPred>
	void MainLoop(TPred ExitPred);

public:

	void Init(CJobSystem& Owner, std::string Name, uint8_t Index, uint8_t JobTypeMask = ~0);
	void MainLoop() { MainLoop([]() { return false; }); }
	void WaitActive(CJobCounter Counter);
	void WaitIdle(CJobCounter Counter);

	// Shortcuts for normal jobs
	template<typename F> DEM_FORCE_INLINE void AddJob(F f) { AddJob(EJobType::Normal, f); }
	template<typename F> DEM_FORCE_INLINE void AddJob(CJobCounter& Counter, F f) { AddJob(EJobType::Normal, Counter, f); }
	template<typename F> DEM_FORCE_INLINE void AddWaitingJob(CJobCounter WaitCounter, F f) { AddWaitingJob(EJobType::Normal, std::move(WaitCounter), f); }
	template<typename F> DEM_FORCE_INLINE void AddWaitingJob(CJobCounter& Counter, CJobCounter WaitCounter, F f) { AddWaitingJob(EJobType::Normal, Counter, std::move(WaitCounter), f); }

	template<typename F>
	DEM_FORCE_INLINE void AddJob(EJobType Type, F f)
	{
		PushJob(Type, AllocateJob(f));
	}

	template<typename F>
	DEM_FORCE_INLINE void AddJob(EJobType Type, CJobCounter& Counter, F f)
	{
		PushJob(Type, AllocateJob(Counter, f));
	}

	template<typename F>
	DEM_FORCE_INLINE void AddWaitingJob(EJobType Type, CJobCounter WaitCounter, F f);

	template<typename F>
	DEM_FORCE_INLINE void AddWaitingJob(EJobType Type, CJobCounter& Counter, CJobCounter WaitCounter, F f);

	void Push(EJobType Type, CJob* pJob) { return _Queue[Type].Push(pJob); }

	// Can be called from any thread
	CJob* Steal(uint8_t TypeMask)
	{
		// Search for allowed job in our own queue
		for (uint8_t i = 0; i < EJobType::Count; ++i)
			if (TypeMask & ENUM_MASK(i))
				if (auto pJob = _Queue[i].Steal())
					return pJob;
		return nullptr;
	}

	// Can be called from any thread
	bool HasJobs(uint8_t TypeMask = ~0) const
	{
		for (uint8_t i = 0; i < EJobType::Count; ++i)
			if ((TypeMask & ENUM_MASK(i)) && !_Queue[i].empty()) return true;
		return false;
	}

	// Can be called from any thread
	uint8_t CollectAvailableJobsMask() const
	{
		uint8_t Mask = 0;
		for (uint8_t i = 0; i < EJobType::Count; ++i)
			if (!_Queue[i].empty()) Mask |= ENUM_MASK(i);
		return Mask;
	}

	// Can be called from any thread
	bool WakeUp();

	const std::string& GetName() const { return _Name; }
	uint8_t            GetIndex() const { return _Index; }
	uint8_t            GetJobTypeMask() const { return _JobTypeMask; }
};

}
