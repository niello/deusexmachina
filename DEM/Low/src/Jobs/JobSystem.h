#pragma once
#include "Worker.h"
#include <Data/Hash.h>
#include <thread>
#include <vector>
#include <string_view>
#include <map>

// A dispatcher that accepts tasks to be processed by worker threads

namespace DEM::Jobs
{

// Limited by the worker index size and the number of bits in a _WaitJobWorkerMask / _WaitCounterWorkerMask
constexpr size_t MAX_WORKERS = std::min<size_t>(std::numeric_limits<uint8_t>().max(), sizeof(size_t) * 8);

struct CWorkerConfig
{
	std::string_view ThreadNamePrefix;
	uint8_t          ThreadCount;
	uint8_t          JobTypeMask; //???!!!or array / vector/ initializer list? to enforce priority between types!

	static CWorkerConfig Normal(uint8_t Count) { return CWorkerConfig{ "Worker", Count, ENUM_MASK(EJobType::Normal) }; }
	static CWorkerConfig Sleepy(uint8_t Count) { return CWorkerConfig{ "SleepyWorker", Count, ENUM_MASK(EJobType::Sleepy) }; }
	static CWorkerConfig Default(uint8_t ReservedLimit = 0) { return Normal(static_cast<uint8_t>(std::min<size_t>(std::thread::hardware_concurrency(), MAX_WORKERS - ReservedLimit))); }
};

class CJobSystem final
{
protected:

	std::unique_ptr<CWorker[]>         _Workers; // Workers aren't movable because of std::atomic in a queue
	std::vector<std::thread>           _Threads;
	std::map<std::thread::id, uint8_t> _ThreadToIndex;
	std::atomic<size_t>                _WaitJobWorkerMask = 0;        // For workers ready to do some jobs when they arrive
	std::atomic<size_t>                _WaitCounterWorkerMask = 0;    // For workers that wait for an event and don't do other jobs in the meantime, see CWorker::WaitIdle
	std::atomic<bool>                  _TerminationRequested = false;

	// An unified waiting record for jobs added with AddWaitingJob and worker threads waiting on a counter
	struct CWaiter
	{
		CJob*        pJob; // nullptr - WorkerIndex, else JobType
		union
		{
			uint8_t  WorkerIndex;
			EJobType JobType;
		};

		CWaiter(CJob* pJob_, EJobType JobType_) : pJob(pJob_), JobType(JobType_) {}
		CWaiter(uint8_t WorkerIndex_) : pJob(nullptr), WorkerIndex(WorkerIndex_) {}
	};

	std::mutex                                    _WaitListMutex;
	std::unordered_multimap<CJobCounter, CWaiter, Utils::CHash> _WaitList; //???!!!Need a list of CWaiter* nodes? Use lock-free hash map?!

	// TODO: add pool or handle manager for dependency counters, not to allocate a new shared_ptr with atomic each time the counter is needed

public:

	CJobSystem(std::initializer_list<CWorkerConfig> Config = { CWorkerConfig::Default() });
	~CJobSystem();

	// Private interface for workers

	bool     StartWaiting(CJobCounter Counter, CJob* pJob, EJobType JobType);
	bool     StartWaiting(CJobCounter Counter, uint8_t WorkerIndex);
	void     EndWaiting(const CJobCounter& Counter, CWorker& Worker);
	void     WakeUpWorker(uint8_t AvailableJobsMask = 0);
	void     SetWorkerWaitingJob(uint8_t Index) { _WaitJobWorkerMask.fetch_or((size_t{ 1 } << Index), std::memory_order_seq_cst); } // See a call in CWorker::MainLoop for comments
	void     SetWorkerNotWaitingJob(uint8_t Index) { _WaitJobWorkerMask.fetch_and(~(size_t{ 1 } << Index), std::memory_order_relaxed); }
	void     SetWorkerWaitingCounter(uint8_t Index) { _WaitCounterWorkerMask.fetch_or((size_t{ 1 } << Index), std::memory_order_seq_cst); } // See a call in CWorker::WaitIdle for comments
	void     SetWorkerNotWaitingCounter(uint8_t Index) { _WaitCounterWorkerMask.fetch_and(~(size_t{ 1 } << Index), std::memory_order_relaxed); }
	bool     IsWorkerSleeping(uint8_t Index) const { return (_WaitJobWorkerMask.load(std::memory_order_relaxed) & (size_t{ 1 } << Index)) || (_WaitCounterWorkerMask.load(std::memory_order_relaxed) & (size_t{ 1 } << Index)); }

	// Public interface

	CWorker& GetWorker(uint8_t Index) const { return _Workers[Index]; }
	CWorker* FindCurrentThreadWorker() const;
	uint8_t  FindCurrentThreadWorkerIndex() const;
	size_t   GetWorkerThreadCount() const { return _Threads.size(); }
	bool     HasJobs(uint8_t TypeMask = ~0) const;
	bool     IsTerminationRequested(bool SeqCstRead = false) const { return _TerminationRequested.load(SeqCstRead ? std::memory_order_seq_cst : std::memory_order_relaxed); }
};

template<typename TPred>
void CWorker::MainLoop(TPred ExitPred)
{
	const size_t ThreadCount = _pOwner->GetWorkerThreadCount();
	const size_t MaxStealsBeforeYield = 2 * (ThreadCount + 1);
	const size_t MaxStealAttempts = MaxStealsBeforeYield * 64;

	// PERF: WELL512 is slightly faster in my local tests
	//std::default_random_engine VictimRNG{ std::random_device{}() };
	Math::CWELL512 VictimRNG{ std::random_device{}() };
	std::uniform_int_distribution<size_t> GetRandomVictim(0, ThreadCount - 2); // Exclude the current worker from the range, see generation below
	size_t Victim = ThreadCount; // Start stealing from the main thread

	// Main loop of the worker thread implements a state-machine of 3 states: local queue loop, stealing loop and sleeping.
	while (true)
	{
		// Process the local queue until it is empty or until termination is requested
		while (true)
		{
			if (ExitPred()) return;

			CJob* pJob = PopJob();

			if (_pOwner->IsTerminationRequested())
			{
				CancelJob(pJob);
				return;
			}

			if (!pJob) break;

			DoJob(*pJob);
		}

		// Try stealing from random victims
		while (true)
		{
			CJob* pJob = nullptr;
			size_t StealsWithoutYield = 0;
			for (size_t StealAttempts = 0; StealAttempts < MaxStealAttempts; ++StealAttempts)
			{
				if (ExitPred()) return;

				pJob = _pOwner->GetWorker(static_cast<uint8_t>(Victim)).Steal(_JobTypeMask);

				if (_pOwner->IsTerminationRequested())
				{
					CancelJob(pJob);
					return;
				}

				if (pJob) break;

				if (++StealsWithoutYield >= MaxStealsBeforeYield)
				{
					StealsWithoutYield = 0;
					std::this_thread::yield();
				}

				// Steal attempt to the current victim has failed, try another one. Skip our index.
				Victim = GetRandomVictim(VictimRNG);
				if (Victim >= _Index) ++Victim;
			}

			// There is a big chance that randomization will not return us the index of the thread that has jobs to steal.
			// As a last resort, try to scan all workers including a main thread worker. This is especially helpful when there are many workers.
			if (!pJob)
			{
				// TODO: start from the main thread?
				for (uint8_t i = 0; i <= ThreadCount; ++i)
				{
					if (i == _Index) continue;
					pJob = _pOwner->GetWorker(i).Steal(_JobTypeMask);
					if (pJob) break;
				}
			}

			if (pJob)
			{
				// We have stolen a job an will be busy, wake up one more worker to continue stealing jobs
				_pOwner->WakeUpWorker();

				// Do the job and return to the local queue loop because this job might push new jobs to it
				DoJob(*pJob);
				break;
			}
			else
			{
				// This store must not be reordered past the sleep condition evaluation. Otherwise a condition may
				// be evaluated to true, then WakeUp() will preempt us, read "waiting is false" and skip notification.
				// This thread will resume and start waiting on CV. This results in a missing wakeup. Making sure that the
				// waiting flag is set before eliminates this case. We either see "waiting is true" and send notification
				// or we skip notification due to "waiting is false" but sleep condition will detect new jobs, if any.
				_pOwner->SetWorkerWaitingJob(_Index);

				// No jobs to steal, go to sleep. After waking up the worker returns to stealing because no one could push jobs into its local queue.
				// TODO PERF C++20: wait on atomic?!
				bool NeedExit = false;
				{
					std::unique_lock Lock(_WaitJobsMutex);

					NeedExit = ExitPred() || _pOwner->IsTerminationRequested(true);
					while (!NeedExit && !_pOwner->HasJobs(_JobTypeMask))
					{
						_WaitJobsCV.wait(Lock);
						NeedExit = ExitPred() || _pOwner->IsTerminationRequested(true);
					}

					_pOwner->SetWorkerNotWaitingJob(_Index);
				}

				// We could have been woken up because of termination request, let's check immediately
				if (NeedExit) return;

				// We don't know who has sent a signal, start stealing from the main thread.
				// This is a good choice because the main thread is the most likely to have new jobs.
				Victim = ThreadCount;
			}
		}
	}
}
//---------------------------------------------------------------------

template<typename F>
DEM_FORCE_INLINE void CWorker::AddWaitingJob(EJobType Type, CJobCounter WaitCounter, F f)
{
	CJob* pJob = AllocateJob(f);
	if (!_pOwner->StartWaiting(std::move(WaitCounter), pJob, Type))
		PushJob(Type, pJob);
}
//---------------------------------------------------------------------

template<typename F>
DEM_FORCE_INLINE void CWorker::AddWaitingJob(EJobType Type, CJobCounter& Counter, CJobCounter WaitCounter, F f)
{
	CJob* pJob = AllocateJob(Counter, f);
	if (!_pOwner->StartWaiting(std::move(WaitCounter), pJob, Type))
		PushJob(Type, pJob);
}
//---------------------------------------------------------------------

}
