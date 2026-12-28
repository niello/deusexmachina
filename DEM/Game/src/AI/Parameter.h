#pragma once
#include <AI/Blackboard.h>
#include <Data/DataVisit.h>
#include <Data/SerializeToParams.h>

// An AI agent's parameter that can be set directly or read from a blackboard key
// CParameter   - a simple mandatory (non-optional) strictly typed parameter. Has better memory footprint for sizeof(BBKey) == sizeof(T) cases.
// CParameterEx - can be optional, can accept different types like std::variant does.

namespace DEM::AI
{

inline U16 AddBlackboardKey(std::vector<CStrID>& Keys, CStrID Key)
{
	if (!Key) return INVALID_INDEX_T<U16>;
	auto It = std::find(Keys.begin(), Keys.end(), Key);
	if (It == Keys.end()) It = Keys.insert(It, Key);
	return static_cast<U16>(std::distance(Keys.begin(), It));
}
//---------------------------------------------------------------------

template<typename T>
class CParameter
{
protected:

	friend struct DEM::Serialization::ParamsFormat<CParameter<T>>;

	using TPass = std::conditional_t<DEM::Meta::should_pass_by_value<T>, T, const T&>;

	// NB: sizeof(CParameter<T>) == sizeof(std::variant<BBKey, T>), so we chose to keep both side
	//     by side instead of switching between them. When BB is in use, Value serves as a default.
	CStrID _BBKey;
	U16    _KeyIndex = INVALID_INDEX_T<U16>;
	T      _Value = {};

public:

	CParameter() = default;
	CParameter(TPass Value) requires (!std::is_same_v<T, CStrID>) : _Value(Value) {} // CStrID is a BB key, see CParameter(CStrID)
	CParameter(T&& Value) noexcept requires (!DEM::Meta::should_pass_by_value<T>) : _Value(std::move(Value)) {}

	CParameter(CStrID BBKey) : _BBKey(BBKey) {}
	CParameter(CStrID BBKey, TPass Default) : _BBKey(BBKey), _Value(Default) {}
	CParameter(CStrID BBKey, T&& Default) requires (!DEM::Meta::should_pass_by_value<T>) : _BBKey(BBKey), _Value(std::move(Default)) {}

	CParameter& operator =(TPass Value)
	{
		// When assigning a direct value, we are no longer a blackboard key reference
		_BBKey = {};
		_KeyIndex = INVALID_INDEX_T<U16>;
		_Value = Value;
		return *this;
	}

	CParameter& operator =(T&& Value) requires (!DEM::Meta::should_pass_by_value<T>)
	{
		// When assigning a direct value, we are no longer a blackboard key reference
		_BBKey = {};
		_KeyIndex = INVALID_INDEX_T<U16>;
		_Value = std::move(Value);
		return *this;
	}

	void Bind(std::vector<CStrID>& BBKeys) { _KeyIndex = AddBlackboardKey(BBKeys, _BBKey); }

	TPass Get(const CBlackboard& Blackboard, const HVar* pBBVars) const
	{
		n_assert_dbg(!_BBKey || _KeyIndex != INVALID_INDEX_T<U16>);
		return _BBKey ? Blackboard.GetStorage().Get(pBBVars[_KeyIndex], _Value) : _Value;
	}
};

template<typename... TVarTypes>
class CParameterEx final
{
public:

	template<typename T>
	using TEffective = DEM::Meta::best_match_t<T, TVarTypes...>;

private:

	friend struct DEM::Serialization::ParamsFormat<CParameterEx<TVarTypes...>>;

	template<typename T>
	using TPass = std::conditional_t<DEM::Meta::should_pass_by_value<T>, T, const T&>;

	template<typename T>
	static constexpr auto TypeIndex = DEM::Meta::index_of_type<TEffective<T>, TVarTypes...>();

	static constexpr auto MaxSize = std::max({ sizeof(TVarTypes)... });
	static constexpr auto MaxAlign = std::max({ alignof(TVarTypes)... });
	static constexpr auto NoType = INVALID_INDEX_T<uint8_t>;

	static_assert(sizeof...(TVarTypes) <= NoType, "Too many variable types in a template parameter list");

	// NB: _Type combines with the smaller of _Value & _BBKey and takes additional memory only when their sizes are equal
	alignas(MaxAlign) std::byte _Value[MaxSize];
	uint8_t                     _Type = NoType;
	U16                         _KeyIndex = INVALID_INDEX_T<U16>;
	CStrID                      _BBKey;

	template<typename F>
	decltype(auto) Visit(F Visitor)
	{
		using TRet = std::common_type_t<decltype(Visitor(static_cast<TVarTypes*>(nullptr)))... >;

		if (_Type == NoType) return TRet{};

		return DEM::Meta::compile_switch(static_cast<size_t>(_Type), std::index_sequence_for<TVarTypes...>{}, [this, &Visitor](auto i)
		{
			return Visitor(reinterpret_cast<std::tuple_element_t<i, std::tuple<TVarTypes...>>*>(_Value));
		});
	}

	template<typename F>
	decltype(auto) Visit(F Visitor) const
	{
		using TRet = std::common_type_t<decltype(Visitor(static_cast<TVarTypes*>(nullptr)))... >;

		if (_Type == NoType) return TRet{};

		return DEM::Meta::compile_switch(static_cast<size_t>(_Type), std::index_sequence_for<TVarTypes...>{}, [this, &Visitor](auto i)
		{
			return Visitor(reinterpret_cast<const std::tuple_element_t<i, std::tuple<TVarTypes...>>*>(_Value));
		});
	}

	template<typename T>
	void InitValue(T&& Value)
	{
		static_assert(Supports<T>(), "Requested type is not supported by this parameter nor it can be unambiguosly converted to a supported type");

		n_assert_dbg(_Type == NoType);

		new (_Value) TEffective<T>(static_cast<TEffective<T>>(std::forward<T>(Value)));
		_Type = TypeIndex<T>;
	}

	void DestroyValue()
	{
		Visit([](auto* pValue) { std::destroy_at(pValue); });
		_Type = NoType;
	}

	// TODO: can use ParamsFormat::Deserialize to read entity IDs etc? Iterate over TVarTypes and try to apply value from data if its HRDType matches?
	//       Currently relies on hardly controllable best match deserialization that requires specific constructors to work (e.g. Game::HEntity from int).
	bool TrySetValue(const Data::CData* pValue)
	{
		if (!pValue) return false;

		Data::Visit(*pValue, [this](auto&& TypedValue)
		{
			using TArg = decltype(TypedValue);
			if constexpr (Supports<TArg>())
				InitValue(std::forward<TArg>(TypedValue));
		});

		return true;
	}

public:

	template<typename T>
	static constexpr bool Supports()
	{
		return TypeIndex<T> < sizeof...(TVarTypes);
	}

	CParameterEx() = default;

	CParameterEx(const CParameterEx& Other)
		: _KeyIndex(Other._KeyIndex)
		, _BBKey(Other._BBKey)
	{
		if (Other._Type != NoType)
			Other.Visit([this](auto* pValue) { InitValue(*pValue); });
	}

	CParameterEx(CParameterEx&& Other) noexcept
		: _KeyIndex(Other._KeyIndex)
		, _BBKey(Other._BBKey)
	{
		if (Other._Type != NoType)
		{
			Other.Visit([this](auto* pValue) { InitValue(std::move(*pValue)); });
			Other.DestroyValue();
		}
	}

	template<typename T> requires (!std::is_same_v<std::decay_t<T>, CParameterEx<TVarTypes...>>)
	CParameterEx(T&& Value)
	{
		InitValue(std::forward<T>(Value));
	}

	CParameterEx(CStrID BBKey) : _BBKey(BBKey) { /* NB: type and value are not initialized */ }

	template<typename T>
	CParameterEx(CStrID BBKey, T&& Default)
		: _BBKey(BBKey)
	{
		InitValue(std::forward<T>(Default));
	}

	~CParameterEx()
	{
		DestroyValue();
	}

	CParameterEx& operator =(const CParameterEx& Other)
	{
		if (this == &Other) return *this;

		DestroyValue();

		_BBKey = Other._BBKey;
		_KeyIndex = Other._KeyIndex;
		if (Other._Type != NoType)
			Other.Visit([this](auto* pValue) { InitValue(*pValue); });

		return *this;
	}

	CParameterEx& operator =(CParameterEx&& Other) noexcept
	{
		if (this == &Other) return *this;

		DestroyValue();

		_BBKey = Other._BBKey;
		_KeyIndex = Other._KeyIndex;
		if (Other._Type != NoType)
		{
			Other.Visit([this](auto* pValue) { InitValue(std::move(*pValue)); });
			Other.DestroyValue();
		}

		return *this;
	}

	template<typename T> requires (!std::is_same_v<std::decay_t<T>, CParameterEx<TVarTypes...>>)
	CParameterEx& operator =(T&& Value)
	{
		// When assigning a direct value, we are no longer a blackboard key reference
		_BBKey = {};
		_KeyIndex = INVALID_INDEX_T<U16>;
		DestroyValue();
		InitValue(std::forward<T>(Value));
		return *this;
	}

	template<typename T>
	bool IsValueA() const { return Supports<T>() && (_Type == TypeIndex<T>); }

	bool IsEmpty() const { return !_BBKey && _Type == NoType; }

	void Bind(std::vector<CStrID>& BBKeys) { _KeyIndex = AddBlackboardKey(BBKeys, _BBKey); }

	template<typename T>
	bool TryGet(const CBlackboard& Blackboard, const HVar* pBBVars, T& Out) const
	{
		static_assert(Supports<T>(), "Requested type is not supported by this parameter nor it can be unambiguosly converted to a supported type");

		n_assert_dbg(!_BBKey || _KeyIndex != INVALID_INDEX_T<U16>);

		// If there is data of matching type on the matching key in BB, return it
		if (_BBKey && Blackboard.GetStorage().TryGet(pBBVars[_KeyIndex], Out)) return true;

		// Default to _Value. Can store and request types that are not supported by BB.
		if constexpr (Supports<T>())
		{
			if (_Type == TypeIndex<T>)
			{
				Out = *reinterpret_cast<const TEffective<T>*>(_Value);
				return true;
			}
		}

		return false;
	}

	template<typename T>
	TPass<T> Get(const CBlackboard& Blackboard, const HVar* pBBVars, TPass<T> Default = {}) const
	{
		// Types passed by reference must match exactly
		static_assert(!std::is_reference_v<TPass<T>> || DEM::Meta::contains_type<T, TVarTypes...>(), "Requested type is not supported by this parameter");

		// If there is data of matching type on the matching key in BB, return it
		if (_BBKey)
		{
			auto& BB = Blackboard.GetStorage();
			const HVar Handle = pBBVars[_KeyIndex];
			if (BB.IsA<T>(Handle))
				return BB.Get(Handle, Default); // NB: Default will not be used
		}

		// Default to _Value. Can store and request types that are not supported by BB.
		if constexpr (Supports<T>())
			if (_Type == TypeIndex<T>)
				return *reinterpret_cast<const TEffective<T>*>(_Value);

		return Default;
	}

	// Prevent Default lifetime issues
	template<typename T> requires (!DEM::Meta::should_pass_by_value<T>)
	const T& Get(const CBlackboard& Blackboard, const HVar* pBBVars, T&& Default) const = delete;
};

}

// Forms: 'Key', value, { BBKey = 'Key' Default = value }, { Value = value }. CStrID is always read as a BB key, so a CStrID
// value is written in the full form. A key without Default keeps the current value, so a key is always written with Default.
namespace DEM::Serialization
{

namespace Detail
{

inline void SerializeParameter(Data::CData& Output, CStrID BBKey, Data::CData&& ValueData)
{
	if (BBKey)
	{
		Data::PParams Out(n_new(Data::CParams(2)));
		Out->Set("BBKey"_sid, BBKey);
		Out->Set("Default"_sid, std::move(ValueData));
		Output = std::move(Out);
	}
	else if (ValueData.IsA<CStrID>())
	{
		Data::PParams Out(n_new(Data::CParams(1)));
		Out->Set("Value"_sid, std::move(ValueData));
		Output = std::move(Out);
	}
	else
	{
		Output = std::move(ValueData);
	}
}
//---------------------------------------------------------------------

// Returns the value data left to read, if any
inline const Data::CData* DeserializeParameter(const Data::CData& Input, CStrID& OutBBKey)
{
	OutBBKey = {};
	if (auto* pBBKey = Input.As<CStrID>())
	{
		OutBBKey = *pBBKey;
		return nullptr;
	}

	if (auto* pParams = Input.As<Data::PParams>())
	{
		const auto& Params = **pParams;
		if (Params.TryGet(OutBBKey, "BBKey"_sid)) return Params.FindValue("Default"_sid);
		if (auto* pValue = Params.FindValue("Value"_sid)) return pValue;
	}

	return &Input;
}
//---------------------------------------------------------------------

}

template<typename T>
struct ParamsFormat<AI::CParameter<T>>
{
	static inline void Serialize(Data::CData& Output, const AI::CParameter<T>& Value)
	{
		Data::CData ValueData;
		DEM::ParamsFormat::Serialize(ValueData, Value._Value);
		Detail::SerializeParameter(Output, Value._BBKey, std::move(ValueData));
	}

	static inline void Deserialize(const Data::CData& Input, AI::CParameter<T>& Value)
	{
		if (auto* pValueData = Detail::DeserializeParameter(Input, Value._BBKey))
			DEM::ParamsFormat::Deserialize(*pValueData, Value._Value);
	}
};

template<typename... TVarTypes>
struct ParamsFormat<AI::CParameterEx<TVarTypes...>>
{
	static inline void Serialize(Data::CData& Output, const AI::CParameterEx<TVarTypes...>& Value)
	{
		Data::CData ValueData;
		Value.Visit([&ValueData](const auto* pValue) { DEM::ParamsFormat::Serialize(ValueData, *pValue); });
		Detail::SerializeParameter(Output, Value._BBKey, std::move(ValueData));
	}

	static inline void Deserialize(const Data::CData& Input, AI::CParameterEx<TVarTypes...>& Value)
	{
		if (auto* pValueData = Detail::DeserializeParameter(Input, Value._BBKey))
		{
			Value.DestroyValue();
			Value.TrySetValue(pValueData);
		}
	}
};

}
