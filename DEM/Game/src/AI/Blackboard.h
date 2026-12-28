#pragma once
#include <Game/GameVarStorage.h>
#include <Events/Signal.h>

// An AI agent's blackboard. Stores heterogeneous values and notifies listeners about changes.

namespace DEM::AI
{

class CBlackboard
{
protected:

	Game::CGameVarStorage _Storage;

public:

	mutable Events::CSignal<void(HVar)> OnChanged;

	HVar FindOrAdd(CStrID ID) { return _Storage.FindOrAdd(ID); }
	void Reset(HVar Handle) { if (_Storage.Reset(Handle)) OnChanged(Handle); }

	void Clear()
	{
		_Storage.ResetValues();
		OnChanged({}); // a special case for clearing
	}

	template<typename T>
	bool Set(HVar Handle, T&& Value)
	{
		if (!_Storage.Set(Handle, std::forward<T>(Value))) return false;
		OnChanged(Handle);
		return true;
	}

	// Small types are passed by value, so that Set<T>(ID, Value) accepts any value
	template<typename T> requires DEM::Meta::should_pass_by_value<T>
	HVar Set(CStrID ID, T Value)
	{
		const auto Handle = _Storage.Set(ID, Value);
		OnChanged(Handle);
		return Handle;
	}

	template<typename T> requires (!DEM::Meta::should_pass_by_value<T>)
	HVar Set(CStrID ID, T&& Value)
	{
		const auto Handle = _Storage.Set(ID, std::forward<T>(Value));
		OnChanged(Handle);
		return Handle;
	}

	template<typename T>
	HVar TrySet(CStrID ID, T&& Value)
	{
		const auto Handle = _Storage.TrySet(ID, std::forward<T>(Value));
		if (Handle) OnChanged(Handle);
		return Handle;
	}

	HVar TrySet(CStrID ID, Data::CData& Value) { return TrySet(ID, std::as_const(Value)); }

	HVar TrySet(CStrID ID, const Data::CData& Value)
	{
		const auto Handle = _Storage.TrySet(ID, Value);
		if (Handle) OnChanged(Handle);
		return Handle;
	}

	// All non-modifying operations can be done directly
	const auto& GetStorage() const { return _Storage; }
};

}
