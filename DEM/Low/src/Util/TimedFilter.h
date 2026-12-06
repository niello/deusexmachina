#pragma once
#include <StdDEM.h>

// Weighted moving average filter. This implementation uses the duration
// of the value as its weight to achieve a constant speed filtering.

// How a value's weight falls off with its age
// TODO: make common. Use functors!
enum class EInterpolationType
{
	Average,
	Linear,
	Cubic
};

template<typename T = float, EInterpolationType InterpolationType = EInterpolationType::Linear>
class CTimedFilter
{
protected:

	struct CRun
	{
		T     Value = {};
		float Duration = 0.f;
	};

	std::vector<CRun> _Runs;
	UPTR              _NewestIndex = 0; // To use _Runs as a ring buffer
	UPTR              _RunCount = 0;
	float             _TimeWindow;

	float GetWeightIntegral(float Age) const
	{
		if constexpr (InterpolationType == EInterpolationType::Average)
			return Age;
		else if constexpr (InterpolationType == EInterpolationType::Linear)
			return Age - Age * Age / (2.f * _TimeWindow);
		else if constexpr (InterpolationType == EInterpolationType::Cubic)
		{
			const float RelAge = Age / _TimeWindow;
			return Age * (1.f - 0.25f * RelAge * RelAge * RelAge);
		}
	}

public:

	CTimedFilter(float TimeWindow = 0.f) : _Runs(8), _TimeWindow(TimeWindow) {}

	void Reset() { _RunCount = 0; }

	T Update(T Input, float dt)
	{
		if (_TimeWindow <= 0.f) return Input;

		if (_RunCount && _Runs[_NewestIndex].Value == Input)
		{
			_Runs[_NewestIndex].Duration += dt;
		}
		else
		{
			++_NewestIndex;

			// The buffer is full, so the oldest run follows the newest one
			if (_RunCount == _Runs.size())
				_Runs.insert(_Runs.begin() + _NewestIndex, CRun{});
			else if (_NewestIndex == _Runs.size())
				_NewestIndex = 0;

			_Runs[_NewestIndex] = { Input, dt };
			++_RunCount;
		}

		T Sum = {};
		float Age = 0.f;
		float TotalWeight = 0.f;
		UPTR Index = _NewestIndex;
		for (UPTR i = 0; i < _RunCount; ++i)
		{
			const auto& Run = _Runs[Index];
			Age = std::min(Age + Run.Duration, _TimeWindow);
			const float Integral = GetWeightIntegral(Age);
			Sum += (Integral - TotalWeight) * Run.Value;
			TotalWeight = Integral;

			if (Age >= _TimeWindow)
			{
				_RunCount = i + 1;
				break;
			}

			Index = Index ? Index - 1 : _Runs.size() - 1;
		}

		return (TotalWeight > 0.f) ? (Sum / TotalWeight) : Input;
	}
};
