#pragma once
#include <Scripting/SolLow.h>
#include <Data/VarStorage.h>
#include <rtm/vector4f.h>

// Lua bindings for CVarStorage instantiations. Specialize api_name for new var types before registering a storage with them.

namespace DEM::Scripting
{
template<typename T> struct api_name { static constexpr const char* value = nullptr; };
template<typename T> constexpr auto api_name_v = api_name<T>::value;
template<> struct api_name<bool> { static constexpr const char* value = "Bool"; };
template<> struct api_name<int> { static constexpr const char* value = "Int"; };
template<> struct api_name<float> { static constexpr const char* value = "Float"; };
template<> struct api_name<std::string> { static constexpr const char* value = "String"; };
template<> struct api_name<CStrID> { static constexpr const char* value = "StrID"; };
template<> struct api_name<rtm::vector4f> { static constexpr const char* value = "Vector"; };

template<typename TVar, typename T>
void RegisterVarStorageTemplateMethods(sol::usertype<T>& UserType)
{
	const std::string TypeAPIName = api_name_v<TVar> ? api_name_v<TVar> : typeid(TVar).name();

	UserType.set(std::string("Is") + TypeAPIName, &T::template IsA<TVar>);

	// Only l-values can come from Lua to C++, can't use r-value references
	using TPass = std::conditional_t<DEM::Meta::should_pass_by_value<TVar>, TVar, const TVar&>;

	UserType.set(std::string("Set") + TypeAPIName, sol::overload(
		sol::resolve<HVar(CStrID, TPass)>(&T::template Set<TPass>),
		[](T& Self, std::string_view ID, TPass Value) { return Self.template Set<TPass>(CStrID::Intern(ID), Value); }));

	UserType.set(std::string("Get") + TypeAPIName, sol::overload(
		sol::resolve<TPass(HVar) const>(&T::template Get<TVar>),
		sol::resolve<TPass(HVar, TPass) const>(&T::template Get<TVar>),
		[](const T& Self, std::string_view ID) { return Self.template Get<TVar>(Self.Find(ID)); },
		[](const T& Self, std::string_view ID, TPass Dflt) { return Self.template Get<TVar>(Self.Find(ID), Dflt); }));
}
//---------------------------------------------------------------------

template<typename... TVar>
void RegisterVarStorageTemplateMethods(sol::usertype<CVarStorage<TVar...>>& UserType)
{
	(RegisterVarStorageTemplateMethods<TVar>(UserType), ...);
}
//---------------------------------------------------------------------

// Lossless only: an integer accepts 2.0 but not 2.5
template<typename T>
bool GetLuaValueAs(const sol::stack_object& Value, T& Out)
{
	const auto Type = Value.get_type();
	if constexpr (std::is_same_v<T, bool>)
	{
		if (Type != sol::type::boolean) return false;
		Out = Value.as<bool>();
		return true;
	}
	else if constexpr (std::is_integral_v<T>)
	{
		if (Type != sol::type::number) return false;
		int IsInteger;
		Out = static_cast<T>(lua_tointegerx(Value.lua_state(), Value.stack_index(), &IsInteger));
		return IsInteger;
	}
	else if constexpr (std::is_floating_point_v<T>)
	{
		if (Type != sol::type::number) return false;
		Out = Value.as<T>();
		return true;
	}
	else if constexpr (std::is_same_v<T, std::string>)
	{
		if (Type == sol::type::string) Out = Value.as<std::string>();
		else if (Value.is<CStrID>()) Out = Value.as<CStrID>().ToStringView();
		else return false;
		return true;
	}
	else if constexpr (std::is_same_v<T, CStrID>)
	{
		if (Type == sol::type::string) Out = CStrID::Intern(Value.as<std::string_view>());
		else if (Value.is<CStrID>()) Out = Value.as<CStrID>();
		else return false;
		return true;
	}
	else
	{
		if (Type != sol::type::userdata || !Value.is<T>()) return false;
		Out = Value.as<T>();
		return true;
	}
}
//---------------------------------------------------------------------

template<typename TVar, typename TStorage>
bool TrySetUserdata(TStorage& Self, CStrID Key, const sol::stack_object& Value)
{
	if constexpr (std::is_arithmetic_v<TVar> || std::is_same_v<TVar, std::string>)
	{
		return false;
	}
	else
	{
		TVar Typed{};
		return GetLuaValueAs(Value, Typed) && Self.Set(Key, std::move(Typed));
	}
}
//---------------------------------------------------------------------

template<typename... TVar>
bool SetUserdata(CVarStorage<TVar...>& Self, CStrID Key, const sol::stack_object& Value)
{
	return (TrySetUserdata<TVar>(Self, Key, Value) || ...);
}
//---------------------------------------------------------------------

template<typename T>
sol::usertype<T> RegisterVarStorage(sol::state& State, std::string_view Key)
{
	// Re-registration breaks the type after the next GC, because the old storage's __gc clears the new metatables
	n_assert_dbg(!State[sol::usertype_traits<T>::gc_table()].valid());
	auto UserType = State.new_usertype<T>(Key);

	UserType.set("new_shared", sol::factories([]() { return std::shared_ptr<T>(new T{}); }));
	UserType.set("new_unique", sol::factories([]() { return std::unique_ptr<T>(new T{}); }));
	UserType.set_function("clear", &T::clear);
	UserType.set_function("empty", &T::empty);
	UserType.set_function("size", &T::size);
	UserType.set_function("Find", static_cast<HVar(T::*)(CStrID ID) const>(&T::Find));
	UserType.set_function("Has", [](const T& Self, CStrID ID) { return !!Self.Find(ID); });

	RegisterVarStorageTemplateMethods(UserType);
	RegisterStringOperations(UserType);

	UserType.set_function(sol::meta_function::index, [](const T& Self, std::string_view KeyStr, sol::this_state s)
	{
		sol::object Result;
		if (const auto Handle = Self.Find(KeyStr))
			Self.Visit(Handle, [&Result, s](auto&& Value) { Result = sol::make_object(s, Value); });
		return Result;
	});

	// TODO: test and improve
	UserType.set_function(sol::meta_function::new_index, [](T& Self, std::string_view KeyStr, sol::stack_object Value)
	{
		const CStrID Key = CStrID::Intern(KeyStr);
		const auto ValueType = Value.get_type();
		if (ValueType == sol::type::none || ValueType == sol::type::lua_nil)
		{
			// TODO: Self.Erase(Key);
			NOT_IMPLEMENTED;
			return;
		}

		// An existing var keeps its type, the value is converted to it
		if (const auto Handle = Self.Find(Key))
		{
			bool Converted = false;
			Self.Visit(Handle, [&Self, Handle, &Value, &Converted](const auto& CurrValue)
			{
				std::decay_t<decltype(CurrValue)> NewValue{};
				Converted = GetLuaValueAs(Value, NewValue);
				if (Converted) Self.Set(Handle, std::move(NewValue));
			});

			if (!Converted)
				::Sys::Error("Var '{}' can't be assigned a value of Lua type {}"_format(KeyStr, sol::type_name(Value.lua_state(), ValueType)));
			return;
		}

		switch (ValueType)
		{
			case sol::type::string:
			{
				if (Self.TrySet(Key, Value.as<std::string>())) return;
				break;
			}
			case sol::type::number:
			{
				if (lua_isinteger(Value.lua_state(), Value.stack_index()))
				{
					// TODO: 64 bit integers?
					if (Self.TrySet(Key, Value.as<int>())) return;
				}
				else
				{
					if constexpr (T::template Supports<double>())
					{
						if (Self.TrySet(Key, Value.as<double>())) return;
					}
					else
					{
						if (Self.TrySet(Key, Value.as<float>())) return;
					}
				}
				break;
			}
			case sol::type::boolean:
			{
				if (Self.TrySet(Key, Value.as<bool>())) return;
				break;
			}
			case sol::type::userdata:
			{
				if (SetUserdata(Self, Key, Value)) return;
				break;
			}
			case sol::type::table:
			{
				// TODO: iterate over the table and add each record to the storage? But what about Key then?
				NOT_IMPLEMENTED;
				break;
			}
		}

		::Sys::Error("Unsupported type for this CVarStorage");
	});

	return UserType;
}
//---------------------------------------------------------------------

}
