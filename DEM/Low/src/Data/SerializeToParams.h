#pragma once
#include <Data/Serialization.h>
#include <Data/CategorizationTraits.h>
#include <Data/Params.h>
#include <Data/DataArray.h>
#include <Data/Algorithms.h>
#include <Data/FixedArray.h> // for specialization
#include <Data/Enum.h>
#include <Math/SIMDMath.h> // for specializations
#include <optional>

// Serialization of arbitrary data to DEM CData

namespace DEM
{

template<typename T>
constexpr bool is_string_compatible_v =
	std::is_same_v<std::remove_cvref_t<T>, CStrID> ||
	std::is_same_v<std::remove_cvref_t<T>, std::string> ||
	std::is_convertible_v<T, const char*>;

namespace Serialization
{

template<typename T, typename Enable = void>
struct ParamsFormat
{
	static inline void Serialize(Data::CData& Output, const T& Value)
	{
		static_assert(std::is_same_v<T, void>, "DEM::Serialization::ParamsFormat > no serialization specified for type!");
	}

	static inline void Deserialize(const Data::CData& Input, T& Value)
	{
		static_assert(std::is_same_v<T, void>, "DEM::Serialization::ParamsFormat > no deserialization specified for type!");
	}

	static inline bool SerializeDiff(Data::CData& Output, const T& Value, const T& BaseValue)
	{
		static_assert(std::is_same_v<T, void>, "DEM::Serialization::ParamsFormat > no diff serialization specified for type!");
	}

	static inline void DeserializeDiff(const Data::CData& Input, T& Value)
	{
		static_assert(std::is_same_v<T, void>, "DEM::Serialization::ParamsFormat > no diff deserialization specified for type!");
	}
};

// A collection in the format chosen by its member's attributes, see Meta::CAssociative and Meta::CSorted.
// A key member is void when its attribute is absent.
template<typename TKeyMember, typename TSortKeyMember, typename TCollection>
struct CCollectionRef
{
	TCollection& Collection;

	bool operator ==(const CCollectionRef& Other) const { return Serialization::SerializesEqually(Collection, Other.Collection); }
};

template<typename T> constexpr bool IsCollectionRef = false;
template<typename TKeyMember, typename TSortKeyMember, typename TCollection>
constexpr bool IsCollectionRef<CCollectionRef<TKeyMember, TSortKeyMember, TCollection>> = true;

template<typename T, size_t Index> struct CMemberOrVoid { using Type = Meta::TMemberAt<T, Index>; };
template<typename T> struct CMemberOrVoid<T, Meta::NO_MEMBER_INDEX> { using Type = void; };

// Member value in the format chosen by the member's attributes
template<typename TMember, typename T>
constexpr decltype(auto) WithMemberFormat(T&& Value)
{
	constexpr const Meta::CAssociative* pAssociative = TMember::template FindAttr<Meta::CAssociative>();
	constexpr const Meta::CSorted* pSorted = TMember::template FindAttr<Meta::CSorted>();
	if constexpr (pAssociative || pSorted)
	{
		using TCollection = std::remove_reference_t<T>;
		using TElement = Meta::TRangeValue<TCollection>;
		static_assert(Meta::is_std_vector_v<std::remove_const_t<TCollection>>, "Meta::CAssociative and Meta::CSorted are supported only on std::vector");
		static_assert(Meta::IsDescribed<TElement>, "Meta::CAssociative and Meta::CSorted require an element with metadata");

		constexpr std::string_view Key = pAssociative ? pAssociative->Key : std::string_view{};
		constexpr std::string_view SortKey = !pSorted ? std::string_view{} : pSorted->Key.empty() ? Key : pSorted->Key;
		constexpr size_t KeyIndex = Key.empty() ? Meta::NO_MEMBER_INDEX : Meta::FindMemberIndex<TElement>(Key);
		constexpr size_t SortKeyIndex = SortKey.empty() ? Meta::NO_MEMBER_INDEX : Meta::FindMemberIndex<TElement>(SortKey);
		static_assert(!pAssociative || KeyIndex != Meta::NO_MEMBER_INDEX, "Meta::CAssociative key is not a member of the element");
		static_assert(!pSorted || SortKeyIndex != Meta::NO_MEMBER_INDEX, "Meta::CSorted key is not a member of the element, or is empty without Meta::CAssociative");

		return CCollectionRef<typename CMemberOrVoid<TElement, KeyIndex>::Type, typename CMemberOrVoid<TElement, SortKeyIndex>::Type, TCollection>{ Value };
	}
	else return std::forward<T>(Value);
}

template<typename T> concept IsDiffedByFormat = Serialization::IsDiffedByMembers<T> || IsCollectionRef<T>;

}

struct ParamsFormat
{
	// Keys of key-value sets are stored as param IDs
	template<typename TKey>
	static inline CStrID KeyToID(const TKey& Key)
	{
		static_assert(is_string_compatible_v<TKey>, "CData serialization supports only string keys");
		if constexpr (std::is_same_v<TKey, CStrID>) return Key;
		else return CStrID::Intern(Key);
	}
	//---------------------------------------------------------------------

	template<typename TKey>
	static inline TKey KeyFromID(CStrID ID)
	{
		static_assert(is_string_compatible_v<TKey>, "CData deserialization supports only string keys");

		if constexpr (std::is_same_v<TKey, CStrID>)
			return ID;
		else
			return TKey(ID.CStr());
	}
	//---------------------------------------------------------------------

	template<typename TKey, typename TValue>
	static inline void SerializeKeyValue(Data::CParams& Output, const TKey& Key, const TValue& Value)
	{
		Data::CData ValueData;
		Serialize(ValueData, Value);
		Output.Set(KeyToID(Key), std::move(ValueData));
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline void Serialize(Data::CData& Output, const T& Value)
	{
		Serialization::ParamsFormat<T>::Serialize(Output, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_single_collection_v<T>>* = nullptr>
	static inline void Serialize(Data::CData& Output, const T& Vector)
	{
		Data::PDataArray Out;
		if constexpr (Meta::is_fixed_single_collection_v<T>)
		{
			Out = n_new(Data::CDataArray());
			Out->reserve(Meta::fixed_array_size_v<T>);
		}
		else
		{
			Out = n_new(Data::CDataArray());
			Out->reserve(Vector.size());
		}

		for (const auto& Value : Vector)
		{
			Data::CData ValueData;
			Serialize(ValueData, Value);
			Out->push_back(std::move(ValueData));
		}

		Output = std::move(Out);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline void Serialize(Data::CData& Output, const T& Map)
	{
		Data::PParams Out(n_new(Data::CParams(Map.size())));
		for (const auto& [Key, Value] : Map)
			SerializeKeyValue(*Out, Key, Value);
		Output = std::move(Out);
	}
	//---------------------------------------------------------------------

	template<typename T>
	static inline bool SerializeIfChanged(Data::CData& Output, const T& Value, const T& BaseValue)
	{
		if (Serialization::SerializesEqually(Value, BaseValue)) return false;
		Serialize(Output, Value);
		return true;
	}
	//---------------------------------------------------------------------

	template<bool IsWhole, typename T>
	static inline bool SerializeChange(Data::CData& Output, const T& Value, const T& BaseValue)
	{
		if constexpr (IsWhole)
			return SerializeIfChanged(Output, Value, BaseValue);
		else
			return SerializeDiff(Output, Value, BaseValue);
	}
	//---------------------------------------------------------------------

	template<bool IsWhole = false, typename TKey, typename TValue>
	static inline bool SerializeKeyValueDiff(Data::CParams& Output, const TKey& Key, const TValue& Value, const TValue& BaseValue)
	{
		Data::CData ValueData;
		if (!SerializeChange<IsWhole>(ValueData, Value, BaseValue)) return false;
		Output.Set(KeyToID(Key), std::move(ValueData));
		return true;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline bool SerializeDiff(Data::CData& Output, const T& Value, const T& BaseValue)
	{
		// FIXME: TMP HACK! Need to call Serialize<T> with != check for SerializeDiff of each T without metadata and explicit specialization!
		if constexpr (Serialization::IsDiffedByFormat<T>)
			return Serialization::ParamsFormat<T>::SerializeDiff(Output, Value, BaseValue);
		else
			return SerializeIfChanged(Output, Value, BaseValue);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_fixed_single_collection_v<T>>* = nullptr>
	static inline bool SerializeDiff(Data::CData& Output, const T& Vector, const T& BaseVector)
	{
		constexpr auto ArraySize = Meta::fixed_array_size_v<T>;

		// Vector diff is a vector with length of the new value and nulls for equal elements.
		Data::PDataArray Out(n_new(Data::CDataArray()));
		Out->reserve(ArraySize);

		// Save new value of element or null if element didn't change
		bool HasChanges = false;
		for (size_t i = 0; i < ArraySize; ++i)
		{
			Data::CData Elm;
			HasChanges |= SerializeDiff(Elm, Vector[i], BaseVector[i]);
			Out->push_back(std::move(Elm));
		}

		Output = std::move(Out);
		return HasChanges;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_vector_v<T>>* = nullptr>
	static inline bool SerializeDiff(Data::CData& Output, const T& Vector, const T& BaseVector)
	{
		// Vector diff is a vector with length of the new value and nulls for equal elements.
		Data::PDataArray Out(n_new(Data::CDataArray()));
		Out->reserve(Vector.size());

		// Save new value of element or null if element didn't change
		bool HasChanges = (Vector.size() != BaseVector.size());
		const size_t MinSize = std::min(Vector.size(), BaseVector.size());
		for (size_t i = 0; i < MinSize; ++i)
		{
			Data::CData Elm;
			HasChanges |= SerializeDiff(Elm, Vector[i], BaseVector[i]);
			Out->push_back(std::move(Elm));
		}

		if (!HasChanges) return false;

		// Process added elements. If new array is shorter, deleted elements will be detected from diff length.
		for (size_t i = MinSize; i < Vector.size(); ++i)
		{
			Data::CData Elm;
			Serialize(Elm, Vector[i]);
			Out->push_back(std::move(Elm));
		}

		Output = std::move(Out);
		return true;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_set_v<T> || Meta::is_std_unordered_set_v<T>>* = nullptr>
	static inline bool SerializeDiff(Data::CData& Output, const T& Set, const T& BaseSet)
	{
		Data::CData Added;
		Data::CData Deleted;
		Algo::SetDifference(Set, BaseSet, [&Added](auto It)
		{
			if (Added.IsVoid()) Added = Data::PDataArray(n_new(Data::CDataArray()));
			Data::CData ValueData;
			Serialize(ValueData, *It);
			Added.As<Data::PDataArray>()->Get()->push_back(std::move(ValueData));
		});
		Algo::SetDifference(BaseSet, Set, [&Deleted](auto It)
		{
			if (Deleted.IsVoid()) Deleted = Data::PDataArray(n_new(Data::CDataArray()));
			Data::CData ValueData;
			Serialize(ValueData, *It);
			Deleted.As<Data::PDataArray>()->Get()->push_back(std::move(ValueData));
		});

		if (Added.IsVoid() && Deleted.IsVoid()) return false;

		Data::PParams Out(n_new(Data::CParams((Added.IsVoid() ? 0 : 1) + (Deleted.IsVoid() ? 0 : 1))));

		if (!Added.IsVoid()) Out->Set("Added"_sid, std::move(Added));
		if (!Deleted.IsVoid()) Out->Set("Deleted"_sid, std::move(Deleted));

		Output = std::move(Out);
		return true;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline bool SerializeDiff(Data::CData& Output, const T& Map, const T& BaseMap)
	{
		Data::PParams Out(n_new(Data::CParams(Map.size())));

		for (const auto& [Key, Value] : Map)
		{
			auto BaseIt = BaseMap.find(Key);
			if (BaseIt == BaseMap.cend())
				// Added
				SerializeKeyValue(*Out, Key, Value);
			else
				// Modified
				SerializeKeyValueDiff(*Out, Key, Value, BaseIt->second);
		}

		for (const auto& [Key, Value] : BaseMap)
		{
			if (!Map.contains(Key))
				Out->Set(KeyToID(Key), Data::CData()); // Deleted
		}

		if (Out->GetCount())
		{
			Output = std::move(Out);
			return true;
		}

		return false;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline void Deserialize(const Data::CData& Input, T& Value)
	{
		Serialization::ParamsFormat<T>::Deserialize(Input, Value);
	}
	//---------------------------------------------------------------------

	template<typename T> requires Meta::IsDescribed<T>
	static inline void Deserialize(const Data::CParams& Input, T& Value)
	{
		Serialization::ParamsFormat<T>::Deserialize(Input, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_fixed_single_collection_v<T>>* = nullptr>
	static inline void Deserialize(const Data::CData& Input, T& Vector)
	{
		if (auto pArrayPtr = Input.As<Data::PDataArray>())
		{
			auto pArray = pArrayPtr->Get();
			const auto MinSize = std::min(pArray->size(), Meta::fixed_array_size_v<T>);
			for (size_t i = 0; i < MinSize; ++i)
				Deserialize(pArray->at(i), Vector[i]);
		}
		else
		{
			// Try to deserialize the value to the first element of the array
			Deserialize(Input, Vector[0]);
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_resizable_single_collection_v<T>>* = nullptr>
	static inline void DeserializeAppend(const Data::CData& Input, T& Vector)
	{
		if (auto pArrayPtr = Input.As<Data::PDataArray>())
		{
			auto pArray = pArrayPtr->Get();

			if constexpr (std::is_same_v<std::vector<typename T::value_type>, T>) // Check that the collection is std vector
				Vector.resize(pArray->size());

			for (size_t i = 0; i < pArray->size(); ++i)
			{
				const auto& ValueData = pArray->at(i);
				if constexpr (std::is_same_v<std::vector<typename T::value_type>, T>) // Check that the collection is std vector
				{
					Deserialize(ValueData, Vector[i]);
				}
				else
				{
					typename T::value_type Value;
					Deserialize(ValueData, Value);
					Vector.insert(std::move(Value));
				}
			}
		}
		else
		{
			// Try to deserialize the value as a vector of a single element
			if constexpr (std::is_same_v<std::vector<typename T::value_type>, T>) // Check that the collection is std vector
			{
				Deserialize(Input, Vector.emplace_back());
			}
			else
			{
				typename T::value_type Value;
				Deserialize(Input, Value);
				Vector.insert(std::move(Value));
			}
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_resizable_single_collection_v<T>>* = nullptr>
	static inline void Deserialize(const Data::CData& Input, T& Vector)
	{
		Vector.clear();
		DeserializeAppend(Input, Vector);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline void DeserializeAppend(const Data::CData& Input, T& Map)
	{
		// vector of pairs has no T::key_type and T::mapped_type
		using pair_type = typename std::iterator_traits<typename T::iterator>::value_type;
		using key_type = typename pair_type::first_type;
		using mapped_type = typename pair_type::second_type;

		if (auto pParamsPtr = Input.As<Data::PParams>())
		{
			auto pParams = pParamsPtr->Get();
			for (const auto& Param : *pParams)
			{
				std::pair<std::remove_const_t<key_type>, mapped_type> Value;
				Value.first = KeyFromID<std::remove_const_t<key_type>>(Param.GetName());
				Deserialize(Param.GetRawValue(), Value.second);

				Map.insert(Map.cend(), std::move(Value));
			}
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline void Deserialize(const Data::CData& Input, T& Map)
	{
		Map.clear();
		DeserializeAppend(Input, Map);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline void DeserializeDiff(const Data::CData& Input, T& Value)
	{
		// FIXME: TMP HACK! Need to call Deserialize<T> for DeserializeDiff of each T without metadata and explicit specialization!
		if constexpr (Serialization::IsDiffedByFormat<T>)
			Serialization::ParamsFormat<T>::DeserializeDiff(Input, Value);
		else
			Serialization::ParamsFormat<T>::Deserialize(Input, Value);
	}
	//---------------------------------------------------------------------

	template<bool IsWhole, typename T>
	static inline void DeserializeChange(const Data::CData& Input, T& Value)
	{
		if constexpr (IsWhole)
			Deserialize(Input, Value);
		else
			DeserializeDiff(Input, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_vector_v<T>>* = nullptr>
	static inline void DeserializeDiff(const Data::CData& Input, T& Vector)
	{
		if (auto pArrayPtr = Input.As<Data::PDataArray>())
		{
			auto pArray = pArrayPtr->Get();

			// Input array size is the new size, discard tail elements as deleted
			Vector.resize(pArray->size());

			// Only non-null values are changed and must be deserialized
			for (size_t i = 0; i < Vector.size(); ++i)
				if (!pArray->at(i).IsVoid())
					DeserializeDiff(pArray->at(i), Vector[i]);
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_set_v<T> || Meta::is_std_unordered_set_v<T>>* = nullptr>
	static inline void DeserializeDiff(const Data::CData& Input, T& Set)
	{
		auto pParamsPtr = Input.As<Data::PParams>();
		if (!pParamsPtr)
		{
			// Possibly a full collection instead of diff, try reading it
			Deserialize(Input, Set);
			return;
		}

		Data::PDataArray Deleted;
		if (pParamsPtr->Get()->TryGet(Deleted, "Deleted"_sid))
		{
			for (const auto& InItem : *Deleted)
			{
				typename T::value_type Value;
				Deserialize(InItem, Value);
				Set.erase(Value);
			}
		}

		Data::PDataArray Added;
		if (pParamsPtr->Get()->TryGet(Added, "Added"_sid))
		{
			for (const auto& InItem : *Added)
			{
				typename T::value_type Value;
				Deserialize(InItem, Value);
				Set.insert(std::move(Value));
			}
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline void DeserializeDiff(const Data::CData& Input, T& Map)
	{
		if (auto pParamsPtr = Input.As<Data::PParams>())
		{
			auto pParams = pParamsPtr->Get();
			for (const auto& Param : *pParams)
			{
				auto Key = KeyFromID<typename T::key_type>(Param.GetName());
				if (Param.GetRawValue().IsVoid())
					Map.erase(Key);
				else
					Deserialize(Param.GetRawValue(), Map[std::move(Key)]);
			}
		}
	}
	//---------------------------------------------------------------------
};

namespace Serialization
{

template<typename T>
struct ParamsFormat<T, typename std::enable_if_t<Data::IsValueType<T>>>
{
	static inline void Serialize(Data::CData& Output, const T& Value) { Output = Value; }
	static inline void Deserialize(const Data::CData& Input, T& Value)
	{
		// Interning here lets formats without CStrID, or a string written in HRD by mistake, fill CStrID fields
		if constexpr (std::is_same_v<T, CStrID>)
		{
			if (const auto* pStr = Input.As<std::string>())
			{
				Value = CStrID::Intern(*pStr);
				return;
			}
		}

		Value = Input.GetValue<T>();
	}
};

template<typename T>
struct ParamsFormat<T, typename std::enable_if_t<std::is_integral_v<T> && !Data::IsValueType<T>>>
{
	static inline void Serialize(Data::CData& Output, const T& Value)
	{
		const int IntValue = Value; // To issue compiler warning if data loss is possible
		Output = IntValue;
	}

	static inline void Deserialize(const Data::CData& Input, T& Value) { Value = Input.GetValue<int>(); }
};

template<typename T>
struct ParamsFormat<T, typename std::enable_if_t<std::is_floating_point_v<T> && !Data::IsValueType<T>>>
{
	static inline void Serialize(Data::CData& Output, const T& Value)
	{
		const float FloatValue = Value; // To issue compiler warning if data loss is possible
		Output = FloatValue;
	}

	static inline void Deserialize(const Data::CData& Input, T& Value) { Value = Input.GetValue<float>(); }
};

template<typename T>
struct ParamsFormat<T, typename std::enable_if_t<Meta::is_not_collection_v<T> && Meta::IsDescribed<T>>>
{
	// The skipped member is stored outside, e.g. a key of an element of a key-value set
	template<DEM::Meta::TMemberCode SkipCode = DEM::Meta::NO_MEMBER_CODE>
	static inline void Serialize(Data::CData& Output, const T& Value)
	{
		Data::PParams Out(n_new(Data::CParams(DEM::Meta::CMetadata<T>::MemberCount)));
		DEM::Meta::ForEachMember<T>([&Out, &Value](auto Member)
		{
			if constexpr (Serialization::IsSaved<decltype(Member)> && Member.Code != SkipCode)
				DEM::ParamsFormat::SerializeKeyValue(*Out, Meta::NameID<decltype(Member)>, WithMemberFormat<decltype(Member)>(Member.Get(Value)));
		});
		Output = std::move(Out);
	}

	static inline void Deserialize(const Data::CData& Input, T& Value)
	{
		if (auto pParamsPtr = Input.As<Data::PParams>())
			Deserialize(*pParamsPtr->Get(), Value);
	}

	// In place, so that parts absent in data keep their current values, e.g. defaults from the constructor
	template<bool IsWhole, typename TMember>
	static inline void DeserializeMember(const Data::CParams& Input, T& Value)
	{
		if constexpr (Serialization::IsSaved<TMember>)
		{
			const auto* pParam = Input.Find(Meta::NameID<TMember>);
			if (!pParam) return;

			if constexpr (TMember::IsField)
			{
				auto&& Target = WithMemberFormat<TMember>(TMember::Ref(Value));
				DEM::ParamsFormat::DeserializeChange<IsWhole>(pParam->GetRawValue(), Target);
			}
			else
			{
				DEM::Meta::TMemberValue<TMember> FieldValue = TMember::Get(Value);
				auto&& Target = WithMemberFormat<TMember>(FieldValue);
				DEM::ParamsFormat::DeserializeChange<IsWhole>(pParam->GetRawValue(), Target);
				TMember::Set(Value, std::move(FieldValue));
			}
		}
	}

	static inline void Deserialize(const Data::CParams& Input, T& Value)
	{
		DEM::Meta::ForEachMember<T>([&Input, &Value](auto Member) { DeserializeMember<true, decltype(Member)>(Input, Value); });
	}

	static inline bool SerializeDiff(Data::CData& Output, const T& Value, const T& BaseValue)
	{
		Data::PParams Out(n_new(Data::CParams(DEM::Meta::CMetadata<T>::MemberCount)));
		DEM::Meta::ForEachMember<T>([&Out, &Value, &BaseValue](auto Member)
		{
			if constexpr (Serialization::IsSaved<decltype(Member)>)
				DEM::ParamsFormat::SerializeKeyValueDiff<Member.Has(DEM::Meta::NoDiff)>(*Out, Meta::NameID<decltype(Member)>,
					WithMemberFormat<decltype(Member)>(Member.Get(Value)), WithMemberFormat<decltype(Member)>(Member.Get(BaseValue)));
		});
		if (Out->GetCount())
		{
			Output = std::move(Out);
			return true;
		}
		return false;
	}

	static inline void DeserializeDiff(const Data::CData& Input, T& Value)
	{
		if (auto pParamsPtr = Input.As<Data::PParams>())
		{
			DEM::Meta::ForEachMember<T>([pParams = pParamsPtr->Get(), &Value](auto Member)
			{
				DeserializeMember<Member.Has(DEM::Meta::NoDiff), decltype(Member)>(*pParams, Value);
			});
		}
	}
};

template<typename T>
struct ParamsFormat<std::optional<T>>
{
	static inline void Serialize(Data::CData& Output, const std::optional<T>& Value)
	{
		// FIXME: instead of writing null could skip writing completely, but we can't do it from here now
		if (Value)
			ParamsFormat<T>::Serialize(Output, Value.value());
		else
			Output.Clear();
	}

	static inline void Deserialize(const Data::CData& Input, std::optional<T>& Value)
	{
		if (Input.IsVoid())
		{
			Value.reset();
		}
		else
		{
			T NewValue{};
			ParamsFormat<T>::Deserialize(Input, NewValue);
			Value = std::move(NewValue);
		}
	}
};

template<typename T>
struct ParamsFormat<T, typename std::enable_if_t<std::is_enum_v<std::decay_t<T>>>>
{
	using TDecay = std::decay_t<T>;

	static inline void Serialize(Data::CData& Output, TDecay Value)
	{
		auto ValueStr = StringUtils::ToString(Value);
		if (ValueStr.empty())
			Output.Clear();
		else
			Output = std::move(ValueStr);
	}

	static inline void Deserialize(const Data::CData& Input, TDecay& Value)
	{
		std::optional<TDecay> EnumOpt;
		if (auto* pInput = Input.As<std::string>())
			EnumOpt = EnumFromString<TDecay>(*pInput);
		else if (auto* pInput = Input.As<CStrID>())
			EnumOpt = EnumFromString<TDecay>(pInput->ToStringView());
		else if (auto* pInput = Input.As<int>())
			EnumOpt = magic_enum::enum_cast<TDecay>(*pInput);

		// Void is written for a value without a name
		n_assert2(EnumOpt || Input.IsVoid(), "Unknown enum value");

		if (EnumOpt) Value = *EnumOpt;
	}
};

template<typename T>
struct ParamsFormat<CEnumMask<T>>
{
	static inline void Serialize(Data::CData& Output, CEnumMask<T> Value)
	{
		if (Value)
			Output = StringUtils::ToString(Value);
		else
			Output.Clear();
	}

	static inline void Deserialize(const Data::CData& Input, CEnumMask<T>& Value)
	{
		if (auto* pInput = Input.As<std::string>())
			Value = EnumMaskFromString<T>(*pInput);
		else if (auto* pInput = Input.As<CStrID>())
			Value = EnumMaskFromString<T>(pInput->ToStringView());
	}
};

// TODO: enable only for Ts constructible this way!
template<typename T>
struct ParamsFormat<std::unique_ptr<T>>
{
	static inline void Serialize(Data::CData& Output, const std::unique_ptr<T>& Value)
	{
		// FIXME: instead of writing null could skip writing completely, but we can't do it from here now
		if (Value)
			ParamsFormat<T>::Serialize(Output, *Value);
		else
			Output.Clear();
	}

	static inline void Deserialize(const Data::CData& Input, std::unique_ptr<T>& Value)
	{
		if (Input.IsVoid())
		{
			Value.reset();
		}
		else
		{
			Value.reset(new T{});
			ParamsFormat<T>::Deserialize(Input, *Value);
		}
	}
};

template<>
struct ParamsFormat<rtm::vector4f>
{
	static inline void Serialize(Data::CData& Output, rtm::vector4f Value)
	{
		if (rtm::vector_get_w(Value) == 0.f)
			Output = Math::FromSIMD3(Value);
		else
			Output = Math::FromSIMD4(Value);
	}

	static inline void Deserialize(const Data::CData& Input, rtm::vector4f& Value)
	{
		if (auto* pV3 = Input.As<vector3>())
			Value = Math::ToSIMD(*pV3);
		else if (auto* pV4 = Input.As<vector4>())
			Value = Math::ToSIMD(*pV4);
	}
};

template<typename T, typename... TTraits>
struct ParamsFormat<CFixedArray<T, TTraits...>>
{
	static inline void Serialize(Data::CData& Output, const CFixedArray<T, TTraits...>& Vector)
	{
		Data::PDataArray Out;
		Out = n_new(Data::CDataArray());
		Out->reserve(Vector.size());
		for (const auto& Value : Vector)
		{
			Data::CData ValueData;
			ParamsFormat<T>::Serialize(ValueData, Value);
			Out->push_back(std::move(ValueData));
		}
		Output = std::move(Out);
	}

	static inline void Deserialize(const Data::CData& Input, CFixedArray<T, TTraits...>& Vector)
	{
		if (auto pArrayPtr = Input.As<Data::PDataArray>())
		{
			auto pArray = pArrayPtr->Get();
			Vector.SetSize(pArray->size());
			for (size_t i = 0; i < pArray->size(); ++i)
				ParamsFormat<T>::Deserialize(pArray->at(i), Vector[i]);
		}
		else
		{
			// Try to deserialize the value as a vector of a single element
			Vector.SetSize(1);
			ParamsFormat<T>::Deserialize(Input, Vector[0]);
		}
	}
};

// Keyed diffs match elements by key, a deleted element is a null under its key. They append
// added elements, so sorting follows them, while an index diff restores the saved order itself.
template<typename TKeyMember, typename TSortKeyMember, typename TCollection>
struct ParamsFormat<CCollectionRef<TKeyMember, TSortKeyMember, TCollection>>
{
	using TRef = CCollectionRef<TKeyMember, TSortKeyMember, TCollection>;
	using TElement = Meta::TRangeValue<TCollection>;

	static constexpr bool IsAssociative = !std::is_void_v<TKeyMember>;
	static constexpr bool IsSorted = !std::is_void_v<TSortKeyMember>;

	static inline CStrID GetKey(const TElement& Element) { return DEM::ParamsFormat::KeyToID(TKeyMember::Get(Element)); }

	// Without a base saves the whole element. With a base the keys are equal, so a diff by members skips them.
	static inline bool SerializeElement(Data::CData& Output, const TElement& Element, const TElement* pBaseElement = nullptr)
	{
		if (pBaseElement)
		{
			if constexpr (Serialization::IsDiffedByMembers<TElement>)
				return ParamsFormat<TElement>::SerializeDiff(Output, Element, *pBaseElement);
			else if (Serialization::SerializesEqually(Element, *pBaseElement))
				return false;
		}

		ParamsFormat<TElement>::template Serialize<TKeyMember::Code>(Output, Element);
		return true;
	}

	static inline TElement& AddElement(TCollection& Collection, const Data::CParam& Param)
	{
		const auto* pElementParams = Param.GetRawValue().As<Data::PParams>();
		n_assert2(!pElementParams || !pElementParams->Get()->Find(TKeyMember::Name), "Key of an element of a key-value set must not be inside the element");

		auto& Element = Collection.emplace_back();
		TKeyMember::Set(Element, DEM::ParamsFormat::KeyFromID<Meta::TMemberValue<TKeyMember>>(Param.GetName()));
		return Element;
	}

	static inline void Serialize(Data::CData& Output, const TRef& Value)
	{
		if constexpr (IsAssociative)
		{
			Data::PParams Out(n_new(Data::CParams(Value.Collection.size())));
			for (const auto& Element : Value.Collection)
			{
				Data::CData ElementData;
				SerializeElement(ElementData, Element);
				Out->Set(GetKey(Element), std::move(ElementData));
			}
			Output = std::move(Out);
		}
		else
		{
			DEM::ParamsFormat::Serialize(Output, Value.Collection);
		}
	}

	static inline void Deserialize(const Data::CData& Input, TRef& Value)
	{
		if constexpr (IsAssociative)
		{
			Value.Collection.clear();
			if (auto pParamsPtr = Input.As<Data::PParams>())
			{
				const auto& Params = *pParamsPtr->Get();
				Value.Collection.reserve(Params.GetCount());
				for (const auto& Param : Params)
					DEM::ParamsFormat::Deserialize(Param.GetRawValue(), AddElement(Value.Collection, Param));
			}
		}
		else
		{
			DEM::ParamsFormat::Deserialize(Input, Value.Collection);
		}

		if constexpr (IsSorted) std::ranges::sort(Value.Collection, {}, &TSortKeyMember::Get);
	}

	static inline bool SerializeDiff(Data::CData& Output, const TRef& Value, const TRef& BaseValue)
	{
		if constexpr (IsAssociative)
		{
			Data::PParams Out(n_new(Data::CParams()));

			for (const auto& Element : Value.Collection)
			{
				const CStrID Key = GetKey(Element);
				auto BaseIt = std::ranges::find(BaseValue.Collection, Key, &GetKey);
				Data::CData ElementData;
				if (SerializeElement(ElementData, Element, (BaseIt == BaseValue.Collection.cend()) ? nullptr : &*BaseIt))
					Out->Set(Key, std::move(ElementData));
			}

			for (const auto& BaseElement : BaseValue.Collection)
			{
				const CStrID Key = GetKey(BaseElement);
				if (std::ranges::find(Value.Collection, Key, &GetKey) == Value.Collection.cend())
					Out->Set(Key, Data::CData()); // Deleted
			}

			if (!Out->GetCount()) return false;
			Output = std::move(Out);
			return true;
		}
		else
		{
			return DEM::ParamsFormat::SerializeDiff(Output, Value.Collection, BaseValue.Collection);
		}
	}

	static inline void DeserializeDiff(const Data::CData& Input, TRef& Value)
	{
		if constexpr (IsAssociative)
		{
			auto pParamsPtr = Input.As<Data::PParams>();
			if (!pParamsPtr) return;

			for (const auto& Param : *pParamsPtr->Get())
			{
				auto It = std::ranges::find(Value.Collection, Param.GetName(), &GetKey);
				if (Param.GetRawValue().IsVoid())
				{
					if (It != Value.Collection.end()) Value.Collection.erase(It);
				}
				else
				{
					auto& Element = (It == Value.Collection.end()) ? AddElement(Value.Collection, Param) : *It;
					DEM::ParamsFormat::DeserializeDiff(Param.GetRawValue(), Element);
				}
			}

			if constexpr (IsSorted) std::ranges::sort(Value.Collection, {}, &TSortKeyMember::Get);
		}
		else
		{
			DEM::ParamsFormat::DeserializeDiff(Input, Value.Collection);
		}
	}
};

}

}
