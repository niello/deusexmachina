#pragma once
#include "Data.h"
#include <Data/StringID.h>

// Named variant variable

namespace Data
{

class CParam
{
protected:

	CStrID   Name;	//???what about case-sensitivity for HRDs?
	CData    Value;

public:

	CParam() = default;
	template<class T> CParam(CStrID name, T&& value) : Name(name), Value(std::forward<T>(value)) {}

	template<class T> bool		IsA() const { return Value.IsA<T>(); }

	CStrID						GetName() const { return Name; }
	CData&						GetRawValue() { return Value; }
	const CData&				GetRawValue() const { return Value; }
	template<class T> T&		GetValue() { return Value.GetValue<T>(); }
	template<class T> const T&	GetValue() const { return Value.GetValue<T>(); }
	//template<class T> T*		GetValuePtr() { return Value.GetValuePtr<T>(); }
	//template<class T> const T*	GetValuePtr() const { return Value.GetValuePtr<T>(); }

	void						SetName(CStrID name) { Name = name; }
	template<class T> void		SetValue(T&& value) { Value = std::forward<T>(value); }
	template<class T> void		Set(CStrID name, T&& value) { Name = name; Value = std::forward<T>(value); }
	inline void					Clear() { Name = CStrID(); Value.Clear(); }

	//inline bool				operator ==(const CParam& Other) const { return Name == Other.Name && Value == Other.Value; }
};

};
