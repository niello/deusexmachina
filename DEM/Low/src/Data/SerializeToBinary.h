#pragma once
#include <Data/Serialization.h>
#include <Data/CategorizationTraits.h>
#include <Data/FixedArray.h> // for specialization
#include <IO/BinaryWriter.h>
#include <IO/BinaryReader.h>

// Serialization of arbitrary data to binary format

// TODO: use additional knowledge about field ranges for float quantization, max str len for small char counter etc

namespace DEM
{

namespace Serialization
{

// Specialize for a type with its own binary format
template<typename T, typename Enable = void>
struct BinaryFormat
{
	static constexpr size_t MaxSize = IO::CBinaryWriter::HasVariableWriteSize<T> ? SIZE_MAX : sizeof(T);

	static inline void Serialize(IO::CBinaryWriter& Output, const T& Value) { Output << Value; }
	static inline void Deserialize(IO::CBinaryReader& Input, T& Value) { Input >> Value; }
};

}

struct BinaryFormat
{
	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline void Serialize(IO::CBinaryWriter& Output, const T& Value)
	{
		if constexpr (DEM::Meta::IsDescribed<T>)
		{
			DEM::Meta::ForEachMember<T>([&Output, &Value](auto Member)
			{
				if constexpr (Serialization::IsSaved<decltype(Member)>)
					Serialize(Output, Member.Get(Value));
			});
		}
		else Serialization::BinaryFormat<T>::Serialize(Output, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_fixed_single_collection_v<T>>* = nullptr>
	static inline void Serialize(IO::CBinaryWriter& Output, const T& Vector)
	{
		for (const auto& Value : Vector)
			Serialize(Output, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_resizable_single_collection_v<T>>* = nullptr>
	static inline void Serialize(IO::CBinaryWriter& Output, const T& Vector)
	{
		Output << static_cast<uint32_t>(Vector.size());
		for (const auto& Value : Vector)
			Serialize(Output, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline void Serialize(IO::CBinaryWriter& Output, const T& Map)
	{
		Output << static_cast<uint32_t>(Map.size());
		for (const auto& [Key, Value] : Map)
		{
			Serialize(Output, Key);
			Serialize(Output, Value);
		}
	}
	//---------------------------------------------------------------------

	template<typename T>
	static inline bool SerializeIfChanged(IO::CBinaryWriter& Output, const T& Value, const T& BaseValue)
	{
		if (Serialization::SerializesEqually(BaseValue, Value)) return false;
		Serialize(Output, Value);
		return true;
	}
	//---------------------------------------------------------------------

	template<bool IsWhole, typename T>
	static inline bool SerializeChange(IO::CBinaryWriter& Output, const T& Value, const T& BaseValue)
	{
		if constexpr (IsWhole)
			return SerializeIfChanged(Output, Value, BaseValue);
		else
			return SerializeDiff(Output, Value, BaseValue);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline bool SerializeDiff(IO::CBinaryWriter& Output, const T& Value, const T& BaseValue)
	{
		if constexpr (Serialization::IsDiffedByMembers<T>)
		{
			bool HasDiff = false;
			DEM::Meta::ForEachMember<T>([&Output, &Value, &BaseValue, &HasDiff](auto Member)
			{
				if constexpr (Serialization::IsSaved<decltype(Member)>)
				{
					// Write the code to identify the member. If member is equal in both objects, this will be reverted.
					// TODO: PROFILE! Code is written for each member, but changed % is typically much less than 100.
					// If too slow, can write to RAM buffer and explicitly deny to flush. Then with first difference
					// detected flush the code too. Discarding code in RAM is just a pointer subtraction, not fseek.
					const auto CurrPos = Output.GetStream().Tell();
					Output << Member.Code;

					if (SerializeChange<Member.Has(DEM::Meta::NoDiff)>(Output, Member.Get(Value), Member.Get(BaseValue)))
						HasDiff = true;
					else
					{
						// "Unwrite" code
						Output.GetStream().Seek(CurrPos, IO::Seek_Begin);
						Output.GetStream().Truncate();
					}
				}
			});

			// End the list of changed members (much like a trailing \0).
			Output << DEM::Meta::NO_MEMBER_CODE;

			return HasDiff;
		}
		else return SerializeIfChanged(Output, Value, BaseValue);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_fixed_single_collection_v<T>>* = nullptr>
	static inline bool SerializeDiff(IO::CBinaryWriter& Output, const T& Vector, const T& BaseVector)
	{
		constexpr auto ArraySize = Meta::fixed_array_size_v<T>;

		// Only 32 bits are saved
		static_assert(ArraySize <= std::numeric_limits<uint32_t>().max());

		size_t FirstChange = 0;
		for (; FirstChange < ArraySize; ++FirstChange)
			if (!Serialization::SerializesEqually(Vector[FirstChange], BaseVector[FirstChange])) break;

		if (FirstChange == ArraySize) return false;

		for (size_t i = FirstChange; i < ArraySize; ++i)
		{
			// Write the index to identify the element. If values are equal in both objects, this will be reverted.
			// TODO: PROFILE! See writing member code SerializeDiff(in is_not_collection_v), the same situation.
			const auto CurrPos = Output.GetStream().Tell();
			Output << static_cast<uint32_t>(i);

			if (!SerializeDiff(Output, Vector[i], BaseVector[i]))
			{
				// "Unwrite" index
				Output.GetStream().Seek(CurrPos, IO::Seek_Begin);
				Output.GetStream().Truncate();
			}
		}

		// End the list of changed elements (much like a trailing \0).
		Output << std::numeric_limits<uint32_t>().max();

		return true;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_vector_v<T>>* = nullptr>
	static inline bool SerializeDiff(IO::CBinaryWriter& Output, const T& Vector, const T& BaseVector)
	{
		// Only 32 bits are saved
		n_assert_dbg(Vector.size() <= std::numeric_limits<uint32_t>().max() &&
			BaseVector.size() <= std::numeric_limits<uint32_t>().max());

		size_t FirstChange = 0;
		const size_t MinSize = std::min(Vector.size(), BaseVector.size());
		for (; FirstChange < MinSize; ++FirstChange)
			if (!Serialization::SerializesEqually(Vector[FirstChange], BaseVector[FirstChange])) break;

		if (FirstChange == MinSize && Vector.size() == BaseVector.size()) return false;

		// Write old array size to ensure for compatibility with base vector passed into diff loading
		Output << static_cast<uint32_t>(BaseVector.size());

		// Write new array size to load deleted or added tail elements
		Output << static_cast<uint32_t>(Vector.size());

		for (size_t i = FirstChange; i < MinSize; ++i)
		{
			// Write the index to identify the element. If values are equal in both objects, this will be reverted.
			// TODO: PROFILE! See writing member code SerializeDiff(in is_not_collection_v), the same situation.
			const auto CurrPos = Output.GetStream().Tell();
			Output << static_cast<uint32_t>(i);

			if (!SerializeDiff(Output, Vector[i], BaseVector[i]))
			{
				// "Unwrite" index
				Output.GetStream().Seek(CurrPos, IO::Seek_Begin);
				Output.GetStream().Truncate();
			}
		}

		// End the list of changed elements (much like a trailing \0).
		Output << std::numeric_limits<uint32_t>().max();

		// Process added elements. If new array is shorter, deleted elements will be detected from diff length.
		for (size_t i = MinSize; i < Vector.size(); ++i)
			Serialize(Output, Vector[i]);

		return true;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_set_v<T> || Meta::is_std_unordered_set_v<T>>* = nullptr>
	static inline bool SerializeDiff(IO::CBinaryWriter& Output, const T& Set, const T& BaseSet)
	{
		size_t AddedCount = 0, DeletedCount = 0;
		Algo::SetDifference(Set, BaseSet, [&AddedCount](auto) { ++AddedCount; });
		Algo::SetDifference(BaseSet, Set, [&DeletedCount](auto) { ++DeletedCount; });

		if (!AddedCount && !DeletedCount) return false;

		// Only 32 bits are saved
		n_assert_dbg(AddedCount <= std::numeric_limits<uint32_t>().max() &&
			DeletedCount <= std::numeric_limits<uint32_t>().max());

		Output << static_cast<uint32_t>(DeletedCount);
		if (DeletedCount)
			Algo::SetDifference(BaseSet, Set, [&Output, &DeletedCount](auto It)
			{
				Serialize(Output, *It);
				return --DeletedCount > 0;
			});

		Output << static_cast<uint32_t>(AddedCount);
		if (AddedCount)
			Algo::SetDifference(Set, BaseSet, [&Output, &AddedCount](auto It)
			{
				Serialize(Output, *It);
				return --AddedCount > 0;
			});

		return true;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline bool SerializeDiff(IO::CBinaryWriter& Output, const T& Map, const T& BaseMap)
	{
		// Can't choose value for termination key, so can't just do k-v-k-v-...-k(term).
		// Have to calculate how many keys will be in each category in advance.
		size_t AddedCount = 0, ModifiedCount = 0, DeletedCount = 0;
		for (const auto& [Key, Value] : Map)
		{
			auto BaseIt = BaseMap.find(Key);
			if (BaseIt == BaseMap.cend()) ++ AddedCount;
			else if (!Serialization::SerializesEqually(BaseIt->second, Value)) ++ModifiedCount;
		}
		for (const auto& [Key, Value] : BaseMap)
			if (!Map.contains(Key)) ++DeletedCount;

		if (!AddedCount && !DeletedCount && !ModifiedCount) return false;

		// Only 32 bits are saved
		n_assert_dbg(AddedCount <= std::numeric_limits<uint32_t>().max() &&
			DeletedCount <= std::numeric_limits<uint32_t>().max() &&
			ModifiedCount <= std::numeric_limits<uint32_t>().max());

		Output << static_cast<uint32_t>(DeletedCount);
		if (DeletedCount)
		{
			for (const auto& [Key, Value] : BaseMap)
			{
				if (!Map.contains(Key))
				{
					Serialize(Output, Key);
					if (--DeletedCount == 0) break;
				}
			}
		}

		Output << static_cast<uint32_t>(ModifiedCount);
		if (ModifiedCount)
		{
			for (const auto& [Key, Value] : Map)
			{
				auto BaseIt = BaseMap.find(Key);
				if (BaseIt != BaseMap.cend() && !Serialization::SerializesEqually(BaseIt->second, Value))
				{
					Serialize(Output, Key);
					SerializeDiff(Output, Value, BaseIt->second);
					if (--ModifiedCount == 0) break;
				}
			}
		}

		Output << static_cast<uint32_t>(AddedCount);
		if (AddedCount)
		{
			for (const auto& [Key, Value] : Map)
			{
				if (!BaseMap.contains(Key))
				{
					Serialize(Output, Key);
					Serialize(Output, Value);
					if (--AddedCount == 0) break;
				}
			}
		}

		return true;
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline void Deserialize(IO::CBinaryReader& Input, T& Value)
	{
		if constexpr (DEM::Meta::IsDescribed<T>)
		{
			DEM::Meta::ForEachMember<T>([&Input, &Value](auto Member)
			{
				if constexpr (!Serialization::IsSaved<decltype(Member)>)
				{
					return;
				}
				else if constexpr (Member.IsField)
				{
					Deserialize(Input, Member.Ref(Value));
				}
				else
				{
					DEM::Meta::TMemberValue<decltype(Member)> FieldValue;
					Deserialize(Input, FieldValue);
					Member.Set(Value, std::move(FieldValue));
				}
			});
		}
		else Serialization::BinaryFormat<T>::Deserialize(Input, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_fixed_single_collection_v<T>>* = nullptr>
	static inline void Deserialize(IO::CBinaryReader& Input, T& Vector)
	{
		for (size_t i = 0; i < Meta::fixed_array_size_v<T>; ++i)
			Deserialize(Input, Vector[i]);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_resizable_single_collection_v<T>>* = nullptr>
	static inline void Deserialize(IO::CBinaryReader& Input, T& Vector)
	{
		uint32_t Count;
		Input >> Count;

		if constexpr (std::is_same_v<std::vector<typename T::value_type>, T>) // Check that the collection is std vector
			Vector.resize(Count);
		else
			Vector.clear();

		for (size_t i = 0; i < Count; ++i)
		{
			if constexpr (std::is_same_v<std::vector<typename T::value_type>, T>) // Check that the collection is std vector
			{
				Deserialize(Input, Vector[i]);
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

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline void Deserialize(IO::CBinaryReader& Input, T& Map)
	{
		Map.clear();

		uint32_t Count;
		Input >> Count;
		for (size_t i = 0; i < Count; ++i)
		{
			typename T::key_type Key;
			Deserialize(Input, Key);
			Deserialize(Input, Map[std::move(Key)]);
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_not_collection_v<T>>* = nullptr>
	static inline void DeserializeDiff(IO::CBinaryReader& Input, T& Value)
	{
		if constexpr (Serialization::IsDiffedByMembers<T>)
		{
			auto Code = Input.Read<DEM::Meta::TMemberCode>();
			while (Code != DEM::Meta::NO_MEMBER_CODE)
			{
				// The size of an unloaded member is unknown, the rest of the stream can't be read
				bool IsLoaded = false;
				DEM::Meta::WithMember<T>(Code, [&Input, &Value, &IsLoaded](auto Member)
				{
					if constexpr (Serialization::IsSaved<decltype(Member)>)
					{
						IsLoaded = true;
						if constexpr (Member.IsField)
						{
							DeserializeChange<Member.Has(DEM::Meta::NoDiff)>(Input, Member.Ref(Value));
						}
						else
						{
							DEM::Meta::TMemberValue<decltype(Member)> FieldValue = Member.Get(Value);
							DeserializeChange<Member.Has(DEM::Meta::NoDiff)>(Input, FieldValue);
							Member.Set(Value, std::move(FieldValue));
						}
					}
				});
				if (!IsLoaded) ::Sys::Error("Diff of {} has member code {:04X}, which is unknown or not saved"_format(DEM::Meta::CMetadata<T>::Name, Code));

				Code = Input.Read<DEM::Meta::TMemberCode>();
			}
		}
		else
		{
			// If we're here, there is diff data to load
			Deserialize(Input, Value);
		}
	}
	//---------------------------------------------------------------------

	template<bool IsWhole, typename T>
	static inline void DeserializeChange(IO::CBinaryReader& Input, T& Value)
	{
		if constexpr (IsWhole)
			Deserialize(Input, Value);
		else
			DeserializeDiff(Input, Value);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_fixed_single_collection_v<T>>* = nullptr>
	static inline void DeserializeDiff(IO::CBinaryReader& Input, T& Vector)
	{
		uint32_t ChangedIndex = Input.Read<uint32_t>();
		while (ChangedIndex < std::numeric_limits<uint32_t>().max())
		{
			DeserializeDiff(Input, Vector[ChangedIndex]);
			ChangedIndex = Input.Read<uint32_t>();
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_vector_v<T>>* = nullptr>
	static inline void DeserializeDiff(IO::CBinaryReader& Input, T& Vector)
	{
		const auto OldSize = Input.Read<uint32_t>();
		const auto NewSize = Input.Read<uint32_t>();

		Vector.resize(NewSize);

		uint32_t ChangedIndex = Input.Read<uint32_t>();
		while (ChangedIndex < std::numeric_limits<uint32_t>().max())
		{
			DeserializeDiff(Input, Vector[ChangedIndex]);
			ChangedIndex = Input.Read<uint32_t>();
		}

		for (size_t i = OldSize; i < NewSize; ++i)
			Deserialize(Input, Vector[i]);
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_std_set_v<T> || Meta::is_std_unordered_set_v<T>>* = nullptr>
	static inline void DeserializeDiff(IO::CBinaryReader& Input, T& Set)
	{
		const auto DeletedSize = Input.Read<uint32_t>();
		for (size_t i = 0; i < DeletedSize; ++i)
		{
			typename T::value_type Value;
			Deserialize(Input, Value);
			Set.erase(Value);
		}

		const auto AddedSize = Input.Read<uint32_t>();
		for (size_t i = 0; i < AddedSize; ++i)
		{
			typename T::value_type Value;
			Deserialize(Input, Value);
			Set.insert(Value);
		}
	}
	//---------------------------------------------------------------------

	template<typename T, typename std::enable_if_t<Meta::is_pair_iterable_v<T>>* = nullptr>
	static inline void DeserializeDiff(IO::CBinaryReader& Input, T& Map)
	{
		const auto DeletedSize = Input.Read<uint32_t>();
		for (size_t i = 0; i < DeletedSize; ++i)
		{
			typename T::key_type Key;
			Deserialize(Input, Key);
			Map.erase(Key);
		}

		const auto ModifiedSize = Input.Read<uint32_t>();
		for (size_t i = 0; i < ModifiedSize; ++i)
		{
			typename T::key_type Key;
			Deserialize(Input, Key);
			DeserializeDiff(Input, Map[std::move(Key)]);
		}

		const auto AddedSize = Input.Read<uint32_t>();
		for (size_t i = 0; i < AddedSize; ++i)
		{
			typename T::key_type Key;
			Deserialize(Input, Key);
			Deserialize(Input, Map[std::move(Key)]);
		}
	}
	//---------------------------------------------------------------------

	// SIZE_MAX means unbounded, and sums saturate to it
	static constexpr size_t AddMaxSizes(size_t a, size_t b)
	{
		return (a > SIZE_MAX - b) ? SIZE_MAX : a + b;
	}
	//---------------------------------------------------------------------

	template<typename TValue>
	static constexpr size_t GetMaxSize()
	{
		if constexpr (Meta::is_single_iterable_v<TValue> || Meta::is_pair_iterable_v<TValue>)
		{
			return SIZE_MAX;
		}
		else if constexpr (DEM::Meta::IsDescribed<TValue>)
		{
			size_t Size = 0;
			DEM::Meta::ForEachMember<TValue>([&Size](auto Member)
			{
				if constexpr (Serialization::IsSaved<decltype(Member)>)
					Size = AddMaxSizes(Size, GetMaxSize<DEM::Meta::TMemberValue<decltype(Member)>>());
			});
			return Size;
		}
		else return Serialization::BinaryFormat<TValue>::MaxSize;
	}
	//---------------------------------------------------------------------

	template<typename TValue>
	static constexpr size_t GetMaxDiffSize()
	{
		if constexpr (Serialization::IsDiffedByMembers<TValue>)
		{
			constexpr size_t CodeSize = sizeof(DEM::Meta::TMemberCode);
			size_t Size = CodeSize; // Terminating code
			DEM::Meta::ForEachMember<TValue>([&Size](auto Member)
			{
				using TMember = DEM::Meta::TMemberValue<decltype(Member)>;
				if constexpr (Serialization::IsSaved<decltype(Member)>)
					Size = AddMaxSizes(Size, AddMaxSizes(CodeSize, Member.Has(DEM::Meta::NoDiff) ? GetMaxSize<TMember>() : GetMaxDiffSize<TMember>()));
			});
			return Size;
		}
		else return GetMaxSize<TValue>();
	}
	//---------------------------------------------------------------------
};

namespace Serialization
{

// A presence flag precedes params, so that empty params differ from null
template<>
struct BinaryFormat<Data::PParams>
{
	static constexpr size_t MaxSize = SIZE_MAX;

	static inline void Serialize(IO::CBinaryWriter& Output, const Data::PParams& Value)
	{
		Output << !!Value;
		if (Value) Output.WriteParams(*Value);
	}

	static inline void Deserialize(IO::CBinaryReader& Input, Data::PParams& Value)
	{
		bool HasValue = false;
		Input >> HasValue;
		Value = HasValue ? n_new(Data::CParams()) : nullptr;
		if (Value) Input.ReadParams(*Value);
	}
};

template<typename T, typename... TTraits>
struct BinaryFormat<CFixedArray<T, TTraits...>>
{
	static constexpr size_t MaxSize = SIZE_MAX;

	static inline void Serialize(IO::CBinaryWriter& Output, const CFixedArray<T, TTraits...>& Vector)
	{
		Output << static_cast<uint32_t>(Vector.size());
		for (const auto& Value : Vector)
			DEM::BinaryFormat::Serialize(Output, Value);
	}

	static inline void Deserialize(IO::CBinaryReader& Input, CFixedArray<T, TTraits...>& Vector)
	{
		uint32_t Count;
		Input >> Count;
		Vector.SetSize(Count);
		for (auto& Value : Vector)
			DEM::BinaryFormat::Deserialize(Input, Value);
	}
};

}

}
