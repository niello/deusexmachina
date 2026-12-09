#pragma once
#include <sol/sol.hpp>
#include <Data/Ptr.h>
#include <Data/StringUtils.h>
#include <Data/Metadata.h>
#include <Data/Enum.h>
#include <Events/Signal.h>
#include <Data/ParamsUtils.h> // CParams::ToString

// Wrapper for Sol header with template overrides required for DEM Low layer

using namespace std::string_view_literals;

namespace sol
{
// FIXME: sol 3.3.0 - we may want explicit T& to be passed by ref, but sol checks trait for T& when passing T
template <> struct is_value_semantic_for_function<CStrID> : std::true_type {};
template <> struct is_value_semantic_for_function<const CStrID> : std::true_type {};
template <> struct is_value_semantic_for_function<CStrID&> : std::true_type {};
template <> struct is_value_semantic_for_function<const CStrID&> : std::true_type {};

template <typename T>
struct unique_usertype_traits<Ptr<T>>
{
	typedef T type;
	typedef Ptr<T> actual_type;
	static constexpr bool value = true;

	static bool  is_null(const actual_type& ptr) { return !ptr; }
	static type* get(const actual_type& ptr) { return ptr.Get(); }
};

}

namespace DEM::Scripting
{

void RegisterBasicTypes(sol::state& State);

// FIXME: sol::create_if_nil / sol::update_if_empty do not work in a loop
inline sol::table EnsureTable(sol::table Parent, std::string_view Name)
{
	return Parent[Name].get_or_create<sol::table>();
}
//---------------------------------------------------------------------

inline sol::table EnsureTable(sol::table Parent, std::initializer_list<std::string_view> Names)
{
	auto Table = Parent;
	for (const std::string_view Name : Names)
		Table = Table[Name].get_or_create<sol::table>();
	return Table;
}
//---------------------------------------------------------------------

template<typename T>
void RegisterSignalType(sol::state& State)
{
	using TSignal = Events::CSignal<T>;
	State.new_usertype<TSignal>(sol::detail::demangle<TSignal>()
		, "Subscribe", sol::overload(
			// NB: use lambda overloads to mitigate indefinitely long holding of temporary connection variable in Lua
			&TSignal::template Subscribe<sol::function>
			, [](TSignal& Self, Events::CConnection& Conn, const sol::function& Fn) { Conn = Self.Subscribe(Fn); }
			, [](TSignal& Self, std::vector<Events::CConnection>& Conn, const sol::function& Fn) { Conn.push_back(Self.Subscribe(Fn)); }
		)
		, "SubscribeAndForget", &TSignal::template SubscribeAndForget<sol::function>
		, "UnsubscribeAll", &TSignal::UnsubscribeAll
		, "Empty", &TSignal::Empty
	);
}
//---------------------------------------------------------------------

template<typename T>
void RegisterStringOperations(sol::usertype<T>& UserType)
{
	// TODO: need a trait for the matching overload type or address to bind ToString directly!
	// Now casting fails because some overloads accept T and others accept const T&.
	UserType.set(sol::meta_function::to_string, [](const T& Value) { using StringUtils::ToString; return ToString(Value); });

	UserType.set(sol::meta_function::concatenation, sol::overload(
		[](std::string_view a, const T& b)
		{
			using StringUtils::ToString;
			// TODO: ToString version with the Out param would help here!
			std::string bStr = ToString(b);
			std::string Result;
			Result.reserve(a.size() + bStr.size());
			return Result.append(a).append(bStr);
		},
		[](const T& a, std::string_view b) { using StringUtils::ToString; return ToString(a).append(b); }));
}
//---------------------------------------------------------------------

inline sol::table Namespace(sol::state_view& State, std::string_view FullName, std::string_view Delimiter = ".")
{
	sol::table Table = State.globals();
	const size_t NamespaceEnd = FullName.rfind(Delimiter);
	if (NamespaceEnd != std::string_view::npos)
	{
		StringUtils::Tokenize(FullName.substr(0, NamespaceEnd), Delimiter, [&Table](std::string_view NamespaceName)
		{
			Table = EnsureTable(Table, NamespaceName);
		});
	}
	return Table;
}
//---------------------------------------------------------------------

template<typename T>
sol::table Namespace(sol::state_view& State)
{
	return Namespace(State, Meta::CMetadata<T>::Name, "::");
}
//---------------------------------------------------------------------

template<typename T>
void RegisterMetadataMembers(sol::usertype<T>& UserType)
{
	Meta::ForEachMember<T>([&UserType](auto Member)
	{
		if constexpr (Member.Has(Meta::NoScript))
			return;
		else if constexpr (Member.IsField)
			UserType.set(Member.Name, sol::property(Member.FieldPtr(), Member.FieldPtr()));
		else if constexpr (Member.CanWrite)
			UserType.set(Member.Name, sol::property(Member.Access().Getter, Member.Access().Setter));
		else
			UserType.set(Member.Name, sol::readonly_property(Member.Access().Getter));
	});
}
//---------------------------------------------------------------------

template<typename T>
void RegisterMetadataMethods(sol::usertype<T>& UserType)
{
	Meta::ForEachMethod<T>([&UserType](auto Method)
	{
		if constexpr (!Method.Has(Meta::NoScript))
			UserType.set(Method.Name, Method.Ptr);
	});
}
//---------------------------------------------------------------------

template<typename T, typename... TArgs>
sol::usertype<T> RegisterTypeWithMetadata(sol::state_view& State, TArgs&&... Args)
{
	static_assert(!Meta::CMetadata<T>::Has(Meta::NoScript), "Type is marked NoScript");

	constexpr std::string_view FullName = Meta::CMetadata<T>::Name;
	constexpr size_t Pos = FullName.rfind("::");
	constexpr std::string_view Name = (Pos == std::string_view::npos) ? FullName : FullName.substr(Pos + 2);

	auto UserType = Namespace<T>(State).new_usertype<T>(Name, std::forward<TArgs>(Args)...);
	RegisterMetadataMembers(UserType);
	RegisterMetadataMethods(UserType);
	return UserType;
}
//---------------------------------------------------------------------

// Reverse enum_entries(). Things would be much easier if magic_enum would also offer (Name, Value) entry list.
template <typename T, size_t... Is>
void RegisterEnumImpl(sol::table Table, std::string_view Name, std::index_sequence<Is...>) {
	constexpr auto Entries = magic_enum::enum_entries<T>();
	Table.new_enum(Name, { std::make_pair(Entries[Is].second, Entries[Is].first)... });
}
//---------------------------------------------------------------------

template <typename T, std::enable_if_t<std::is_enum_v<T>, int> = 0>
void RegisterEnum(sol::state_view& State, std::string_view Name = {})
{
	constexpr std::string_view Dlm = "::"sv;

	if (Name.empty()) Name = magic_enum::enum_type_name<T>();

	// Separate type name from namespace
	const size_t Pos = Name.rfind(Dlm);
	const auto UnqualifiedName = (Pos != std::string_view::npos) ? Name.substr(Pos + Dlm.size()) : Name;

	RegisterEnumImpl<T>(Namespace(State, Name, Dlm), UnqualifiedName, std::make_index_sequence<magic_enum::enum_count<T>()>{});
}
//---------------------------------------------------------------------

template<typename F>
auto ObjectToString(const sol::object& Object, sol::state_view& State, F Callback)
{
	const auto ObjType = Object.get_type();
	switch (ObjType)
	{
		case sol::type::none:    return Callback(""sv);
		case sol::type::nil:     return Callback("nil"sv);
		case sol::type::string:  return Callback(Object.as<std::string_view>());
		case sol::type::boolean: return Callback(StringUtils::ToString(Object.as<bool>()));
		case sol::type::number:
		{
			if (Object.is<size_t>()) return Callback(StringUtils::ToString(Object.as<size_t>()));
			if (Object.is<intptr_t>()) return Callback(StringUtils::ToString(Object.as<intptr_t>()));
			return Callback(StringUtils::ToString(Object.as<double>()));
		}
		default:
		{
			// Try converting an object via Lua tostring. For DEM classes it is frequently bound to StringUtils::ToString(T).
			auto Result = State["tostring"](Object);
			if (Result.valid() && Result.get_type() == sol::type::string)
				return Callback(Result.get<std::string_view>());

			// Print a name of a non-printable type for easier debugging
			std::string TypeName;
			if (ObjType == sol::type::table || ObjType == sol::type::userdata)
			{
				sol::optional<std::string> TypeNameObj = Object.as<sol::table>()["__type"]["name"];
				if (TypeNameObj)
					TypeName = TypeNameObj.value();
				else
					TypeName = "unknown";
			}
			else
			{
				TypeName = sol::type_name(State, ObjType);
			}

			return Callback("Non-printable object of type " + TypeName);
		}
	}
}
//---------------------------------------------------------------------

template<typename TRet = bool, typename... TArgs>
TRet LuaCall(const sol::function& Fn, TArgs&&... Args)
{
	if (!Fn) return TRet{};

	auto Result = Fn(std::forward<TArgs>(Args)...);
	if (!Result.valid())
	{
		::Sys::Error(Result.get<sol::error>().what());
		return TRet{};
	}

	if constexpr (std::is_same_v<TRet, bool>)
	{
		//???SOL: why nil can't be negated? https://www.lua.org/pil/3.3.html
		const auto Type = Result.get_type();
		return (Type == sol::type::userdata) || (Type != sol::type::none && Type != sol::type::nil && Result);
	}
	else if constexpr (!std::is_same_v<TRet, void>)
	{
		return Result.get<TRet>();
	}
}
//---------------------------------------------------------------------

}
