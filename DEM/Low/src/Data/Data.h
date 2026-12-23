#pragma once
#include <Data/Metadata.h>
#include <System/System.h>
#include <cstring>

// Variant data type on Meta::CTypeInfo: holds any copyable and comparable type, nothing is declared or registered

namespace Data
{
class CData;

template<typename T>
concept CDataValue = !std::is_same_v<T, CData> && DEM::Meta::CanCopyConstruct<T> && DEM::Meta::CanCopyAssign<T>;

class CData
{
private:

	union CStorage
	{
		void*     pHeap;
		std::byte Inline[sizeof(void*)];
	};

	const DEM::Meta::CTypeInfo* _pType = nullptr;
	CStorage                    _Value{};

	// Moves copy the bytes of CData, so only values that survive it are stored inside
	template<typename T>
	static constexpr bool IsInline = sizeof(T) <= sizeof(void*) && DEM::Meta::IsTriviallyRelocatable<T>;

	static bool IsInlineType(const DEM::Meta::CTypeInfo& Type) { return Type.Size <= sizeof(void*) && Type.IsTriviallyRelocatable; }

	static void* Allocate(size_t Size, size_t Alignment)
	{
		return (Alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__) ? ::operator new(Size, std::align_val_t{ Alignment }) : ::operator new(Size);
	}

	static void Free(void* pObj, size_t Alignment)
	{
		if (Alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__) ::operator delete(pObj, std::align_val_t{ Alignment });
		else ::operator delete(pObj);
	}

	void* GetObjectPtr() const { return IsInlineType(*_pType) ? const_cast<std::byte*>(_Value.Inline) : _Value.pHeap; }

	template<typename T>
	T* GetTypedPtr() const
	{
		if constexpr (IsInline<T>) return std::launder(reinterpret_cast<T*>(const_cast<std::byte*>(_Value.Inline)));
		else return static_cast<T*>(_Value.pHeap);
	}

	template<typename T, typename... TArgs>
	T& Construct(TArgs&&... Args)
	{
		T* pObj;
		if constexpr (IsInline<T>)
			pObj = new (_Value.Inline) T(std::forward<TArgs>(Args)...);
		else
		{
			_Value.pHeap = Allocate(sizeof(T), alignof(T));
			pObj = new (_Value.pHeap) T(std::forward<TArgs>(Args)...);
		}
		_pType = &DEM::Meta::TypeInfo<T>;
		return *pObj;
	}

	void ConstructFrom(const CData& Src)
	{
		_pType = Src._pType;
		if (!_pType) return;

		if (IsInlineType(*_pType))
		{
			if (_pType->IsTriviallyCopyable) _Value = Src._Value;
			else _pType->CopyConstruct(_Value.Inline, Src._Value.Inline);
		}
		else
		{
			_Value.pHeap = Allocate(_pType->Size, _pType->Alignment);
			if (_pType->IsTriviallyCopyable) std::memcpy(_Value.pHeap, Src._Value.pHeap, _pType->Size);
			else _pType->CopyConstruct(_Value.pHeap, Src._Value.pHeap);
		}
	}

	DEM_NO_INLINE void DestroyValue()
	{
		const bool Inline = IsInlineType(*_pType);
		if (_pType->Destruct) _pType->Destruct(Inline ? _Value.Inline : _Value.pHeap);
		if (!Inline) Free(_Value.pHeap, _pType->Alignment);
	}

	// Moved-from values are void and must not cost a call. Without both macros the compiler inlines DestroyValue
	// here and calls Destroy instead.
	DEM_FORCE_INLINE void Destroy() { if (_pType) DestroyValue(); }

public:

	CData() = default;
	CData(const CData& Src) { ConstructFrom(Src); }
	CData(CData&& Src) noexcept : _pType(Src._pType), _Value(Src._Value) { Src._pType = nullptr; }

	template<typename T> requires CDataValue<std::remove_cvref_t<T>>
	CData(T&& Value) { Construct<std::remove_cvref_t<T>>(std::forward<T>(Value)); }

	~CData() { Destroy(); }

	CData& operator =(const CData& Src)
	{
		if (this == &Src) return *this;

		if (_pType && _pType == Src._pType)
		{
			if (_pType->IsTriviallyCopyable)
			{
				if (IsInlineType(*_pType)) _Value = Src._Value;
				else std::memcpy(_Value.pHeap, Src._Value.pHeap, _pType->Size);
			}
			else _pType->CopyAssign(GetObjectPtr(), Src.GetObjectPtr());
		}
		else
		{
			// Src may live inside the current value, so copy it before destroying that
			CData New(Src);
			Destroy();
			_pType = New._pType;
			_Value = New._Value;
			New._pType = nullptr;
		}
		return *this;
	}

	CData& operator =(CData&& Src) noexcept
	{
		// Src may live inside the current value, so take it before destroying that. Also handles self-move.
		const DEM::Meta::CTypeInfo* pType = Src._pType;
		const CStorage Value = Src._Value;
		Src._pType = nullptr;
		Destroy();
		_pType = pType;
		_Value = Value;
		return *this;
	}

	template<typename T> requires CDataValue<std::remove_cvref_t<T>>
	CData& operator =(T&& Value)
	{
		using TValue = std::remove_cvref_t<T>;
		if (IsA<TValue>()) *GetTypedPtr<TValue>() = std::forward<T>(Value);
		else Emplace<TValue>(std::forward<T>(Value));
		return *this;
	}

	template<CDataValue T, typename... TArgs>
	T& Emplace(TArgs&&... Args)
	{
		// Args may refer into the current value, so construct before destroying it
		if constexpr (IsInline<T>)
		{
			union CNew { T Obj; ~CNew() {} } New{ T(std::forward<TArgs>(Args)...) };
			Destroy();
			std::memcpy(_Value.Inline, &New.Obj, sizeof(T));
		}
		else
		{
			void* pObj = Allocate(sizeof(T), alignof(T));
			new (pObj) T(std::forward<TArgs>(Args)...);
			Destroy();
			_Value.pHeap = pObj;
		}
		_pType = &DEM::Meta::TypeInfo<T>;
		return *GetTypedPtr<T>();
	}

	void Clear() { Destroy(); _pType = nullptr; }

	const DEM::Meta::CTypeInfo* GetType() const { return _pType; }
	bool                        IsVoid() const { return !_pType; }
	template<typename T> bool   IsA() const { return _pType == &DEM::Meta::TypeInfo<T>; }

	template<typename T> T&       GetValue() { n_assert_dbg(IsA<T>()); return *GetTypedPtr<T>(); }
	template<typename T> const T& GetValue() const { n_assert_dbg(IsA<T>()); return *GetTypedPtr<T>(); }
	template<typename T> T*       As() { return IsA<T>() ? GetTypedPtr<T>() : nullptr; }
	template<typename T> const T* As() const { return IsA<T>() ? GetTypedPtr<T>() : nullptr; }

	// Values of a type without equality are never equal
	bool operator ==(const CData& Other) const
	{
		if (_pType != Other._pType) return false;
		return !_pType || (_pType->Equals && _pType->Equals(GetObjectPtr(), Other.GetObjectPtr()));
	}

	template<CDataValue T> requires DEM::Meta::CanCompareEqual<T>
	bool operator ==(const T& Other) const { return IsA<T>() && *GetTypedPtr<T>() == Other; }

	//!!!save, load!
};

// Empty for a void value, params, arrays, buffers and types not listed in Data/ValueTypes.h.
// A template, so that StringUtils::ToString doesn't accept any type by converting it to CData.
template<std::same_as<CData> T> std::string ToString(const T& Value);
template<> std::string ToString(const CData& Value);

}

namespace StringUtils
{
using Data::ToString;
}
