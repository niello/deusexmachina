#pragma once
#include <Data/Params.h>
#include <Data/DataArray.h>
#include <Data/DataVisit.h>
#include <Data/TypeTraits.h>
#include <Data/SerializeToParams.h>
#include <map>
#include <variant>

// A heterogeneous strongly typed named variable storage, like map<ID, std::variant> but more optimal in RAM.
// Features:
// - Saving and loading with Data::CParams. Can be easily extended or changed to XML, JSON or any other markup.
// - Auto-conversion of an absent type to the best matching type when possible
// - Visitation of contents similar to std::visit
// Limitations:
// - Variable, once added, can be cleared but can't be deleted. Only full storage cleanup is available.
// - No more than 15 different types and 268M variables per type, see HVar bits usage
// - Auto-conversion is disabled when ambiguous, cast your values to the desired type manually in this case

// Lightweight opaque handle for fast access to variables in CVarStorage
struct HVar
{
	static constexpr size_t TYPE_INDEX_BITS = 4;
	static constexpr size_t VAR_INDEX_BITS = 28;

	uint32_t TypeIdx : TYPE_INDEX_BITS;
	uint32_t VarIdx : VAR_INDEX_BITS;

	constexpr HVar() : TypeIdx((1 << TYPE_INDEX_BITS) - 1), VarIdx((1 << VAR_INDEX_BITS) - 1) {}
	constexpr HVar(uint32_t TypeIdx_, uint32_t VarIdx_) : TypeIdx(TypeIdx_), VarIdx(VarIdx_) {}

	constexpr operator bool() const noexcept { return TypeIdx != HVar{}.TypeIdx && VarIdx != HVar{}.VarIdx; } // NB: any field invalid -> HVar invalid
};

template<typename... TVarTypes>
class CVarStorage
{
public:

	template<typename T>
	using TEffective = std::conditional_t<DEM::Meta::contains_type<T, TVarTypes...>(), T, DEM::Meta::best_match_t<T, TVarTypes...>>;

protected:

	static_assert(sizeof...(TVarTypes) < (1 << HVar::TYPE_INDEX_BITS), "Too many types to be indexed in HVar"); // NB: one value is reserved for invalid index

	template<typename T>
	static constexpr auto TypeIndex = DEM::Meta::index_of_type<TEffective<T>, TVarTypes...>();

	// Forwards the value as is when it needs no conversion, so that no temporary is created
	template<typename T>
	static constexpr decltype(auto) ToEffective(T&& Value)
	{
		if constexpr (std::is_same_v<TEffective<T>, std::remove_cvref_t<T>>)
			return std::forward<T>(Value);
		else
			return static_cast<TEffective<T>>(std::forward<T>(Value));
	}

	std::tuple<std::vector<TVarTypes>...> _Storages;
	std::map<CStrID, HVar>                _VarsByID;

public:

	using TVariant = std::variant<std::monostate, TVarTypes...>;

	template<typename T>
	static constexpr bool Supports()
	{
		return TypeIndex<T> < sizeof...(TVarTypes);
	}

	template<typename T>
	static constexpr bool IsA(HVar Handle)
	{
		return Supports<T>() && (Handle.TypeIdx == TypeIndex<T>);
	}

	// NB: this invalidates all HVar handles issued by this storage
	void clear()
	{
		_VarsByID.clear();
		std::apply([](auto& ...Storage) { (..., Storage.clear()); }, _Storages);
	}

	template<typename T>
	void reserve(size_t Count)
	{
		std::get<std::vector<T>>(_Storages).reserve(Count);
	}

	bool empty() const { return _VarsByID.empty(); }
	auto size() const { return _VarsByID.size(); }

	HVar Find(CStrID ID) const
	{
		const auto It = _VarsByID.find(ID);
		return (It == _VarsByID.cend()) ? HVar{} : It->second;
	}

	HVar Find(std::string_view IDStr) const
	{
		const auto ID = CStrID::Find(IDStr);
		return ID ? Find(ID) : HVar{};
	}

	template<typename T>
	HVar Find(CStrID ID) const
	{
		const auto It = _VarsByID.find(ID);
		return (It == _VarsByID.cend() || !IsA<T>(It->second)) ? HVar{} : It->second;
	}

	template<typename T>
	HVar Find(std::string_view IDStr) const
	{
		const auto ID = CStrID::Find(IDStr);
		return ID ? Find<T>(ID) : HVar{};
	}

	// Small types are better returned by value. Also bools from std::vector<bool> can't be returned by reference.
	template<typename T, typename std::enable_if_t<DEM::Meta::should_pass_by_value<T>>* = nullptr>
	T Get(HVar Handle) const
	{
		if constexpr (!Supports<T>() && std::is_enum_v<T>)
		{
			return static_cast<T>(Get<std::underlying_type_t<T>>(Handle));
		}
		else
		{
			static_assert(Supports<T>(), "Requested type is not supported by this storage");
			n_assert_dbg(Handle.TypeIdx == TypeIndex<T>);
			return std::get<std::vector<TEffective<T>>>(_Storages)[Handle.VarIdx];
		}
	}

	// NB: can't convert to the best match type because a reference is returned
	template<typename T, typename std::enable_if_t<!DEM::Meta::should_pass_by_value<T>>* = nullptr>
	const T& Get(HVar Handle) const
	{
		static_assert(DEM::Meta::contains_type<T, TVarTypes...>(), "Requested type is not supported by this storage");
		n_assert_dbg(Handle.TypeIdx == TypeIndex<T>);
		return std::get<std::vector<T>>(_Storages)[Handle.VarIdx];
	}

	template<typename T, typename std::enable_if_t<DEM::Meta::should_pass_by_value<T>>* = nullptr>
	T Get(HVar Handle, T Default) const
	{
		if constexpr (!Supports<T>() && std::is_enum_v<T>)
		{
			return static_cast<T>(Get<std::underlying_type_t<T>>(Handle, static_cast<std::underlying_type_t<T>>(Default)));
		}
		else
		{
			static_assert(Supports<T>(), "Requested type is not supported by this storage");
			const auto& Storage = std::get<std::vector<TEffective<T>>>(_Storages);
			return (Handle.TypeIdx == TypeIndex<T> && Handle.VarIdx < Storage.size()) ? Storage[Handle.VarIdx] : Default;
		}
	}

	// NB: can't convert to the best match type because a reference is returned
	template<typename T, typename std::enable_if_t<!DEM::Meta::should_pass_by_value<T>>* = nullptr>
	const T& Get(HVar Handle, const T& Default) const
	{
		static_assert(DEM::Meta::contains_type<T, TVarTypes...>(), "Requested type is not supported by this storage");
		const auto& Storage = std::get<std::vector<T>>(_Storages);
		return (Handle.TypeIdx == TypeIndex<T> && Handle.VarIdx < Storage.size()) ? Storage[Handle.VarIdx] : Default;
	}

	// Prevent Default lifetime issues. Lvalues deduce T as a reference and must go to the const T& overload.
	template<typename T, typename std::enable_if_t<!DEM::Meta::should_pass_by_value<T> && !std::is_lvalue_reference_v<T>>* = nullptr>
	const T& Get(HVar Handle, T&& Default) const = delete;

	TVariant Get(HVar Handle) const
	{
		TVariant Result;
		DEM::Meta::compile_switch(static_cast<size_t>(Handle.TypeIdx), std::index_sequence_for<TVarTypes...>{}, [this, &Result, VarIdx = Handle.VarIdx](auto i)
		{
			Result = std::get<i>(_Storages)[VarIdx];
		});
		return Result;
	}

	template<typename T>
	bool TryGet(HVar Handle, T& Out) const
	{
		// Don't static_assert on this because it can be a part of more complex algorithm with fallback for unsupported types
		if constexpr (Supports<T>())
		{
			const auto& Storage = std::get<std::vector<TEffective<T>>>(_Storages);
			if (Handle.TypeIdx == TypeIndex<T> && Handle.VarIdx < Storage.size())
			{
				Out = static_cast<T>(Storage[Handle.VarIdx]);
				return true;
			}
		}
		else if constexpr (std::is_enum_v<T>)
		{
			return TryGet(Handle, reinterpret_cast<std::underlying_type_t<T>&>(Out));
		}

		return false;
	}

	template<typename T>
	void Set(HVar Handle, T&& Value)
	{
		static_assert(Supports<T>(), "Requested type is not supported by this storage nor it can be unambiguosly converted to a supported type");

		n_assert_dbg(Handle.TypeIdx == TypeIndex<T>);
		if (Handle.TypeIdx == TypeIndex<T>)
			std::get<TypeIndex<T>>(_Storages)[Handle.VarIdx] = ToEffective(std::forward<T>(Value));
	}

	// NB: this is probably too big to be inlined and microoptimization with T instead of T&& yields better assembly
	template<typename T, typename std::enable_if_t<DEM::Meta::should_pass_by_value<T>>* = nullptr>
	HVar Set(CStrID ID, T Value)
	{
		if constexpr (std::is_enum_v<T> && !Supports<T>())
		{
			return Set(ID, static_cast<std::underlying_type_t<T>>(Value));
		}
		else
		{
			static_assert(Supports<T>(), "Requested type is not supported by this storage nor it can be unambiguosly converted to a supported type");

			auto& Storage = std::get<TypeIndex<T>>(_Storages);
			const auto [It, IsNew] = _VarsByID.try_emplace(ID, static_cast<uint32_t>(TypeIndex<T>), static_cast<uint32_t>(Storage.size()));
			if (IsNew)
				Storage.push_back(ToEffective(Value));
			else
				Set(It->second, Value);
			return It->second;
		}
	}

	template<typename T, typename std::enable_if_t<!DEM::Meta::should_pass_by_value<T>>* = nullptr>
	HVar Set(CStrID ID, T&& Value)
	{
		static_assert(Supports<T>(), "Requested type is not supported by this storage nor it can be unambiguosly converted to a supported type");

		auto& Storage = std::get<TypeIndex<T>>(_Storages);
		const auto [It, IsNew] = _VarsByID.try_emplace(ID, static_cast<uint32_t>(TypeIndex<T>), static_cast<uint32_t>(Storage.size()));
		if (IsNew)
			Storage.push_back(ToEffective(std::forward<T>(Value)));
		else
			Set(It->second, std::forward<T>(Value));
		return It->second;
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
		return Value.Visit([this, ID](auto&& TypedValue) { return TrySet(ID, std::forward<decltype(TypedValue)>(TypedValue)); });
	}

	template<typename F>
	void Visit(HVar Handle, F Callback) const
	{
		DEM::Meta::compile_switch(static_cast<size_t>(Handle.TypeIdx), std::index_sequence_for<TVarTypes...>{}, [this, &Callback, VarIdx = Handle.VarIdx](auto i)
		{
			Callback(std::get<i>(_Storages)[VarIdx]);
		});
	}

	template<typename F>
	void Visit(F Callback)
	{
		for (const auto& [ID, Handle] : _VarsByID)
		{
			DEM::Meta::compile_switch(static_cast<size_t>(Handle.TypeIdx), std::index_sequence_for<TVarTypes...>{}, [this, &Callback, ID, VarIdx = Handle.VarIdx](auto i)
			{
				Callback(ID, std::get<i>(_Storages)[VarIdx]);
			});
		}
	}

	template<typename F>
	void Visit(F Callback) const
	{
		for (const auto& [ID, Handle] : _VarsByID)
		{
			DEM::Meta::compile_switch(static_cast<size_t>(Handle.TypeIdx), std::index_sequence_for<TVarTypes...>{}, [this, &Callback, ID, VarIdx = Handle.VarIdx](auto i)
			{
				Callback(ID, std::get<i>(_Storages)[VarIdx]);
			});
		}
	}

	size_t Load(const Data::CParams& Params)
	{
		size_t Loaded = 0;
		for (const auto& Param : Params)
			Loaded += TrySet(Param.GetName(), Param.GetRawValue());
		return Loaded;
	}

	size_t Save(Data::CParams& Params) const
	{
		size_t Saved = 0;
		for (const auto& [ID, Handle] : _VarsByID)
		{
			Saved += DEM::Meta::compile_switch(static_cast<size_t>(Handle.TypeIdx), std::index_sequence_for<TVarTypes...>{}, [this, &Params, ID = ID, Handle = Handle](auto i)
			{
				using TVarType = std::tuple_element_t<i, std::tuple<TVarTypes...>>;
				using THRDType = Data::THRDType<TVarType>;

				if constexpr (Data::CTypeID<THRDType>::IsDeclared)
				{
					if constexpr (std::is_convertible_v<TVarType, THRDType>)
						Params.Set(ID, static_cast<THRDType>(Get<TVarType>(Handle)));
					else
						Params.Set(ID, THRDType(Get<TVarType>(Handle)));

					return true;
				}

				return false;
			});
		}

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
