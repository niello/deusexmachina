#pragma once
#include <Data/Params.h>
#include <Data/DataArray.h>
#include <Data/DataVisit.h>
#include <Data/TypeTraits.h>
#include <Data/SerializeToParams.h>
#include <algorithm>
#include <bit>
#include <cstring>
#include <tuple>
#include <vector>

// A heterogeneous named variable storage, like map<ID, std::variant> but more compact and faster.
// Features:
// - Saving and loading with Data::CParams. Can be easily extended or changed to XML, JSON or any other markup.
// - Fast access by handle. A handle of an erased variable is detected.
// - Auto-conversion of an absent type to the best matching type when possible
// - Numbers are converted to the requested number type when read
// - Visitation of contents similar to std::visit
// Limitations:
// - Setting a value replaces the type of the variable
// - A handle must be used only with its own storage and is not valid after assigning another storage to it
// - Auto-conversion is disabled when ambiguous, cast your values to the desired type manually in this case

// Lightweight opaque handle for fast access to variables in CVarStorage
struct HVar
{
	uint32_t Index = INVALID_INDEX_T<uint32_t>;
	uint32_t Generation = 0;

	constexpr bool operator ==(const HVar&) const noexcept = default;

	// Tells if the variable was found. It could be erased since then, see CVarStorage::IsValid.
	constexpr explicit operator bool() const noexcept { return Index != INVALID_INDEX_T<uint32_t>; }
};

// A handle that remembers the type to access the variable with
template<typename T>
struct TVar : public HVar
{
	constexpr TVar() = default;
	constexpr explicit TVar(HVar Handle) : HVar(Handle) {}
};

namespace Data::Detail
{
// Values up to 4 bytes are stored in the variable itself, others are in arrays by type
template<typename T> using TInlineVar = std::conditional_t<std::is_same_v<T, CStrID>, CStrIDPosition, T>;
template<typename T> constexpr bool IsInlineVar = std::is_trivially_copyable_v<TInlineVar<T>> && sizeof(TInlineVar<T>) <= sizeof(uint32_t);
template<typename T> using TVarArray = std::conditional_t<IsInlineVar<T>, std::tuple<>, std::tuple<std::vector<T>>>;
}

template<typename... TVarTypes>
class CVarStorage
{
public:

	template<typename T>
	using TEffective = DEM::Meta::best_match_t<T, TVarTypes...>;

protected:

	static constexpr size_t   MAX_LINEAR_SEARCH_SIZE = 16;
	static constexpr uint32_t NO_INDEX = INVALID_INDEX_T<uint32_t>;
	static constexpr uint32_t TYPE_MASK = 0xff;
	static constexpr uint32_t GENERATION_STEP = TYPE_MASK + 1;

	static_assert(sizeof...(TVarTypes) < TYPE_MASK, "Too many types to be indexed in a variable");

	struct CVar
	{
		CStrID   ID;
		uint32_t TypeAndGeneration = 0; // 0 for a free record
		uint32_t Data = 0;              // Inline value, index in the array of big values or the next free record
	};

	std::vector<CVar>     _Vars;
	std::vector<uint32_t> _NameIndex; // Hash table with open addressing, empty when there are few variables
	uint32_t              _FirstFree = NO_INDEX;
	uint32_t              _LastGeneration = 0;

	decltype(std::tuple_cat(Data::Detail::TVarArray<TVarTypes>{}...)) _BigValues;

	template<typename T>
	static constexpr bool IsInline = Data::Detail::IsInlineVar<T>;

	template<typename T>
	static constexpr auto TypeIndex = DEM::Meta::index_of_type<TEffective<T>, TVarTypes...>();

	// 0 is a variable without a value
	template<typename T>
	static constexpr uint32_t TypeCode = static_cast<uint32_t>(TypeIndex<T> + 1);

	static uint32_t GetTypeCode(const CVar& Var) { return Var.TypeAndGeneration & TYPE_MASK; }

	// The result is greater than TYPE_MASK if the variable is erased, so the comparison with a type code checks both
	uint32_t GetTypeCode(HVar Handle) const
	{
		return (Handle.Index < _Vars.size()) ? (_Vars[Handle.Index].TypeAndGeneration ^ Handle.Generation) : ~0u;
	}

	HVar GetHandle(uint32_t Index) const { return { Index, _Vars[Index].TypeAndGeneration & ~TYPE_MASK }; }

	// Calls the callback with an index of the type in TVarTypes, or doesn't call it if there is no value
	template<typename F>
	static void VisitType(uint32_t Code, F Callback)
	{
		DEM::Meta::compile_switch(static_cast<size_t>(Code) - 1, std::index_sequence_for<TVarTypes...>{}, Callback);
	}

	template<typename T>
	decltype(auto) Read(uint32_t Index) const
	{
		if constexpr (IsInline<T>)
		{
			Data::Detail::TInlineVar<T> Value;
			std::memcpy(&Value, &_Vars[Index].Data, sizeof(Value));
			return static_cast<T>(Value);
		}
		else
		{
			return (std::get<std::vector<T>>(_BigValues)[_Vars[Index].Data]);
		}
	}

	// The caller must change the type of the variable after this
	void FreeBigValue(CVar& Var)
	{
		VisitType(GetTypeCode(Var), [this, &Var](auto i)
		{
			using T = std::tuple_element_t<i, std::tuple<TVarTypes...>>;
			if constexpr (!IsInline<T>)
			{
				// Keep values dense, move the last one to the hole
				auto& Values = std::get<std::vector<T>>(_BigValues);
				const auto LastIndex = static_cast<uint32_t>(Values.size() - 1);
				if (Var.Data != LastIndex)
				{
					Values[Var.Data] = std::move(Values[LastIndex]);
					std::find_if(_Vars.begin(), _Vars.end(), [LastIndex](const CVar& Other)
					{
						return GetTypeCode(Other) == TypeCode<T> && Other.Data == LastIndex;
					})->Data = Var.Data;
				}
				Values.pop_back();
			}
		});
	}

	size_t GetNameIndexSlot(CStrID ID) const { return std::hash<CStrID>{}(ID) & (_NameIndex.size() - 1); }
	size_t GetNextNameIndexSlot(size_t Slot) const { return (Slot + 1) & (_NameIndex.size() - 1); }

	void AddToNameIndex(uint32_t Index)
	{
		size_t Slot = GetNameIndexSlot(_Vars[Index].ID);
		while (_NameIndex[Slot] != NO_INDEX)
			Slot = GetNextNameIndexSlot(Slot);
		_NameIndex[Slot] = Index;
	}

	void RemoveFromNameIndex(uint32_t Index)
	{
		size_t Hole = GetNameIndexSlot(_Vars[Index].ID);
		while (_NameIndex[Hole] != Index)
			Hole = GetNextNameIndexSlot(Hole);

		// Shift the following records back so that no search chain is interrupted by the hole
		const size_t Mask = _NameIndex.size() - 1;
		for (size_t Slot = GetNextNameIndexSlot(Hole); _NameIndex[Slot] != NO_INDEX; Slot = GetNextNameIndexSlot(Slot))
		{
			const size_t DesiredSlot = GetNameIndexSlot(_Vars[_NameIndex[Slot]].ID);
			if (((Slot - DesiredSlot) & Mask) >= ((Slot - Hole) & Mask))
			{
				_NameIndex[Hole] = _NameIndex[Slot];
				Hole = Slot;
			}
		}

		_NameIndex[Hole] = NO_INDEX;
	}

	void RebuildNameIndex()
	{
		_NameIndex.assign(std::bit_ceil(_Vars.size() * 2 + 1), NO_INDEX);
		for (uint32_t i = 0; i < _Vars.size(); ++i)
			if (_Vars[i].TypeAndGeneration)
				AddToNameIndex(i);
	}

	uint32_t FindIndex(CStrID ID) const
	{
		if (_NameIndex.empty())
		{
			for (uint32_t i = 0; i < _Vars.size(); ++i)
				if (_Vars[i].ID == ID && _Vars[i].TypeAndGeneration)
					return i;
			return NO_INDEX;
		}

		size_t Slot = GetNameIndexSlot(ID);
		while (_NameIndex[Slot] != NO_INDEX && _Vars[_NameIndex[Slot]].ID != ID)
			Slot = GetNextNameIndexSlot(Slot);
		return _NameIndex[Slot];
	}

	uint32_t FindOrAddIndex(CStrID ID)
	{
		uint32_t Index = FindIndex(ID);
		if (Index != NO_INDEX) return Index;

		if (_FirstFree != NO_INDEX)
		{
			Index = _FirstFree;
			_FirstFree = _Vars[Index].Data;
		}
		else
		{
			// Skip the slow start of growing
			if (!_Vars.capacity()) _Vars.reserve(8);
			Index = static_cast<uint32_t>(_Vars.size());
			_Vars.emplace_back();
		}

		_LastGeneration += GENERATION_STEP;
		if (!_LastGeneration) _LastGeneration = GENERATION_STEP;
		_Vars[Index] = { ID, _LastGeneration, 0 };

		if (_Vars.size() * 2 <= _NameIndex.size())
			AddToNameIndex(Index);
		else if (_Vars.size() > MAX_LINEAR_SEARCH_SIZE)
			RebuildNameIndex();

		return Index;
	}

public:

	CVarStorage() = default;
	CVarStorage(const CVarStorage&) = default;
	CVarStorage(CVarStorage&& Other) noexcept { *this = std::move(Other); }
	CVarStorage& operator =(const CVarStorage&) = default;

	CVarStorage& operator =(CVarStorage&& Other) noexcept
	{
		std::swap(_Vars, Other._Vars);
		std::swap(_NameIndex, Other._NameIndex);
		std::swap(_BigValues, Other._BigValues);
		std::swap(_FirstFree, Other._FirstFree);
		std::swap(_LastGeneration, Other._LastGeneration);
		return *this;
	}

	template<typename T>
	static constexpr bool Supports()
	{
		return TypeIndex<T> < sizeof...(TVarTypes);
	}

	template<typename T>
	bool IsA(HVar Handle) const
	{
		return Supports<T>() && GetTypeCode(Handle) == TypeCode<T>;
	}

	// The variable is not erased, but may have no value
	bool IsValid(HVar Handle) const { return GetTypeCode(Handle) <= TYPE_MASK; }

	// NB: the last generation is kept to detect old handles
	void clear()
	{
		_Vars.clear();
		_NameIndex.clear();
		std::apply([](auto&... Values) { (Values.clear(), ...); }, _BigValues);
		_FirstFree = NO_INDEX;
	}

	// Removes all values but keeps handles valid
	void ResetValues()
	{
		for (auto& Var : _Vars)
			Var.TypeAndGeneration &= ~TYPE_MASK;
		std::apply([](auto&... Values) { (Values.clear(), ...); }, _BigValues);
	}

	void reserve(size_t Count) { _Vars.reserve(Count); }

	// Variables without a value are not counted
	size_t size() const { return std::count_if(_Vars.begin(), _Vars.end(), [](const CVar& Var) { return GetTypeCode(Var) != 0; }); }
	bool empty() const { return std::none_of(_Vars.begin(), _Vars.end(), [](const CVar& Var) { return GetTypeCode(Var) != 0; }); }

	HVar Find(CStrID ID) const
	{
		const uint32_t Index = FindIndex(ID);
		return (Index != NO_INDEX && GetTypeCode(_Vars[Index])) ? GetHandle(Index) : HVar{};
	}

	HVar Find(std::string_view IDStr) const
	{
		const auto ID = CStrID::Find(IDStr);
		return ID ? Find(ID) : HVar{};
	}

	// The type of the variable may change at any time, so it is not checked here
	template<typename T>
	TVar<T> Find(CStrID ID) const { return TVar<T>(Find(ID)); }

	template<typename T>
	TVar<T> Find(std::string_view IDStr) const { return TVar<T>(Find(IDStr)); }

	// Adds a variable without a value if it doesn't exist. Find, size and visiting ignore it until the value is set.
	HVar FindOrAdd(CStrID ID) { return GetHandle(FindOrAddIndex(ID)); }

	// Removes the value but keeps handles valid
	bool Reset(HVar Handle)
	{
		if (!IsValid(Handle)) return false;
		auto& Var = _Vars[Handle.Index];
		FreeBigValue(Var);
		Var.TypeAndGeneration &= ~TYPE_MASK;
		return true;
	}

	bool Erase(HVar Handle)
	{
		if (!Reset(Handle)) return false;
		if (!_NameIndex.empty()) RemoveFromNameIndex(Handle.Index);
		_Vars[Handle.Index].TypeAndGeneration = 0;
		_Vars[Handle.Index].Data = _FirstFree;
		_FirstFree = Handle.Index;
		return true;
	}

	bool Erase(CStrID ID)
	{
		const uint32_t Index = FindIndex(ID);
		return Index != NO_INDEX && Erase(GetHandle(Index));
	}

	template<typename T>
	bool TryGet(HVar Handle, T& Out) const
	{
		// Don't static_assert on this because it can be a part of more complex algorithm with fallback for unsupported types
		if constexpr (Supports<T>())
		{
			const uint32_t Code = GetTypeCode(Handle);
			if (Code == TypeCode<T>)
			{
				Out = static_cast<T>(Read<TEffective<T>>(Handle.Index));
				return true;
			}

			if constexpr (DEM::Meta::IsNumber<TEffective<T>>)
			{
				bool Converted = false;
				VisitType(Code, [this, Handle, &Out, &Converted](auto i)
				{
					using TStored = std::tuple_element_t<i, std::tuple<TVarTypes...>>;
					if constexpr (DEM::Meta::IsNumber<TStored>)
					{
						Out = static_cast<T>(Read<TStored>(Handle.Index));
						Converted = true;
					}
				});
				return Converted;
			}
		}

		return false;
	}

	// Small types are returned by value, so they can be converted
	template<typename T> requires DEM::Meta::should_pass_by_value<T>
	T Get(HVar Handle, T Default) const
	{
		static_assert(Supports<T>(), "Requested type is not supported by this storage");
		if (GetTypeCode(Handle) == TypeCode<T>) return static_cast<T>(Read<TEffective<T>>(Handle.Index));
		TryGet(Handle, Default);
		return Default;
	}

	template<typename T> requires DEM::Meta::should_pass_by_value<T>
	T Get(HVar Handle) const
	{
		static_assert(Supports<T>(), "Requested type is not supported by this storage");
		T Value{};
		[[maybe_unused]] const bool Found = TryGet(Handle, Value);
		n_assert_dbg(Found);
		return Value;
	}

	// NB: can't convert to the best match type because a reference is returned
	template<typename T> requires (!DEM::Meta::should_pass_by_value<T>)
	const T& Get(HVar Handle, const T& Default) const
	{
		static_assert(DEM::Meta::contains_type<T, TVarTypes...>(), "Requested type is not supported by this storage");
		return IsA<T>(Handle) ? Read<T>(Handle.Index) : Default;
	}

	// Prevent Default lifetime issues. Lvalues deduce T as a reference and must go to the const T& overload.
	template<typename T> requires (!DEM::Meta::should_pass_by_value<T> && !std::is_lvalue_reference_v<T>)
	const T& Get(HVar Handle, T&& Default) const = delete;

	// NB: can't convert to the best match type because a reference is returned
	template<typename T> requires (!DEM::Meta::should_pass_by_value<T>)
	const T& Get(HVar Handle) const
	{
		static_assert(DEM::Meta::contains_type<T, TVarTypes...>(), "Requested type is not supported by this storage");
		n_assert_dbg(IsA<T>(Handle));
		return Read<T>(Handle.Index);
	}

	template<typename T>
	decltype(auto) Get(TVar<T> Handle) const { return Get<T>(static_cast<HVar>(Handle)); }

	template<typename T, typename U> requires DEM::Meta::should_pass_by_value<T>
	T Get(TVar<T> Handle, U Default) const { return Get<T>(static_cast<HVar>(Handle), static_cast<T>(Default)); }

	// Returns false if the variable is erased
	template<typename T>
	bool Set(HVar Handle, T&& Value)
	{
		static_assert(Supports<T>(), "Requested type is not supported by this storage nor it can be unambiguosly converted to a supported type");
		using TValue = TEffective<T>;

		if (!IsValid(Handle)) return false;

		auto& Var = _Vars[Handle.Index];
		const bool IsSameType = (GetTypeCode(Var) == TypeCode<T>);
		if constexpr (IsInline<TValue>)
		{
			const Data::Detail::TInlineVar<TValue> InlineValue(static_cast<TValue>(Value));
			if (!IsSameType) FreeBigValue(Var);
			std::memcpy(&Var.Data, &InlineValue, sizeof(InlineValue));
		}
		else
		{
			auto& Values = std::get<std::vector<TValue>>(_BigValues);
			if (IsSameType)
			{
				Values[Var.Data] = std::forward<T>(Value);
			}
			else
			{
				Values.emplace_back(std::forward<T>(Value));
				FreeBigValue(Var);
				Var.Data = static_cast<uint32_t>(Values.size() - 1);
			}
		}

		Var.TypeAndGeneration = (Var.TypeAndGeneration & ~TYPE_MASK) | TypeCode<T>;
		return true;
	}

	template<typename T, typename U>
	bool Set(TVar<T> Handle, U&& Value)
	{
		if constexpr (std::is_same_v<std::remove_cvref_t<U>, T>)
			return Set(static_cast<HVar>(Handle), std::forward<U>(Value));
		else
			return Set(static_cast<HVar>(Handle), static_cast<T>(std::forward<U>(Value)));
	}

	// Small types are passed by value, so that Set<T>(ID, Value) accepts any value
	template<typename T> requires DEM::Meta::should_pass_by_value<T>
	HVar Set(CStrID ID, T Value)
	{
		const HVar Handle = FindOrAdd(ID);
		Set(Handle, Value);
		return Handle;
	}

	template<typename T> requires (!DEM::Meta::should_pass_by_value<T>)
	HVar Set(CStrID ID, T&& Value)
	{
		const HVar Handle = FindOrAdd(ID);
		Set(Handle, std::forward<T>(Value));
		return Handle;
	}

	template<typename T>
	HVar TrySet(CStrID ID, T&& Value)
	{
		if constexpr (Supports<T>())
			return Set(ID, std::forward<T>(Value));
		return {};
	}

	HVar TrySet(CStrID ID, Data::CData& Value) { return TrySet(ID, std::as_const(Value)); }

	HVar TrySet(CStrID ID, const Data::CData& Value)
	{
		return Data::Visit(Value, [this, ID](auto&& TypedValue) { return TrySet(ID, std::forward<decltype(TypedValue)>(TypedValue)); });
	}

	template<typename F>
	void Visit(HVar Handle, F Callback) const
	{
		VisitType(GetTypeCode(Handle), [this, &Callback, Handle](auto i)
		{
			Callback(Read<std::tuple_element_t<i, std::tuple<TVarTypes...>>>(Handle.Index));
		});
	}

	template<typename F>
	void Visit(F Callback) const
	{
		for (uint32_t i = 0; i < _Vars.size(); ++i)
			Visit(GetHandle(i), [&Callback, ID = _Vars[i].ID](const auto& Value) { Callback(ID, Value); });
	}

	size_t Load(const Data::CParams& Params)
	{
		size_t Loaded = 0;
		for (const auto& Param : Params)
			if (TrySet(Param.GetName(), Param.GetRawValue()))
				++Loaded;
		return Loaded;
	}

	size_t Save(Data::CParams& Params) const
	{
		size_t Saved = 0;
		Visit([&Params, &Saved](CStrID ID, const auto& Value)
		{
			using THRDType = Data::THRDType<std::decay_t<decltype(Value)>>;
			if constexpr (Data::IsValueType<THRDType>)
			{
				Params.Set(ID, static_cast<THRDType>(Value));
				++Saved;
			}
		});
		return Saved;
	}
};

// The most typical general purpose storage
using CBasicVarStorage = CVarStorage<bool, int, float, std::string, CStrID>;

namespace DEM::Serialization
{

template<typename... TVarTypes>
struct ParamsFormat<CVarStorage<TVarTypes...>>
{
	static inline void Serialize(Data::CData& Output, const CVarStorage<TVarTypes...>& Value)
	{
		Output.Clear();

		if (!Value.empty())
		{
			Data::PParams Params(new Data::CParams(Value.size()));
			Value.Save(*Params);
			Output = std::move(Params);
		}
	}

	static inline void Deserialize(const Data::CData& Input, CVarStorage<TVarTypes...>& Value)
	{
		if (auto* pParams = Input.As<Data::PParams>())
		{
			const auto Loaded = Value.Load(**pParams);
			n_assert_dbg(Loaded == (*pParams)->GetCount());
		}
	}
};

}

template<typename... TVarTypes>
std::string ToString(const CVarStorage<TVarTypes...>& Value)
{
	std::string Result;
	Value.Visit([&Result](CStrID RecordID, const auto& RecordValue)
	{
		using StringUtils::ToString;
		Result.append("{} = {}\n"_format(RecordID, ToString(RecordValue)));
	});
	return Result;
}
//---------------------------------------------------------------------

namespace StringUtils
{
using ::ToString;
}
