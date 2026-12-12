#pragma once
#include <algorithm>
#include <cstddef>
#include <string_view>
#include <type_traits>

// Type names, given inside the class with DEM_TYPE_NAME or extracted from compiler-specific function signatures
// at compile time. Metadata and RTTI both take names from here, so a type has one name everywhere.

// Names the class inside its definition. A data member, because RTTI is evaluated before member function bodies are.
#define DEM_TYPE_NAME(Name) \
public: \
	static constexpr std::string_view DEM_OwnTypeName = Name; \
	void DEM_OwnTypeNameTag() const; \
private:

namespace DEM::Meta
{

template<size_t N>
struct CFixedString
{
	char Data[N] {};

	constexpr CFixedString() = default;
	constexpr CFixedString(const char (&Str)[N]) { std::copy_n(Str, N, Data); }

	constexpr std::string_view View() const { return { Data, N - 1 }; }
};

namespace Detail
{

template<typename T>
constexpr std::string_view RawTypeName()
{
#if defined(_MSC_VER) && !defined(__clang__)
	return __FUNCSIG__;
#else
	return __PRETTY_FUNCTION__;
#endif
}
//---------------------------------------------------------------------

// Finds a type name inside a compiler-specific function signature by probing it with a known type
template<typename T>
constexpr std::string_view ExtractTypeName()
{
	constexpr std::string_view ProbeName = "double";
	const std::string_view Probe = RawTypeName<double>();
	const size_t Prefix = Probe.find(ProbeName);
	const size_t Suffix = Probe.size() - Prefix - ProbeName.size();

	const std::string_view Raw = RawTypeName<T>();
	std::string_view Name = Raw.substr(Prefix, Raw.size() - Prefix - Suffix);
	for (const std::string_view Keyword : { "class ", "struct ", "enum ", "union " })
	{
		if (Name.starts_with(Keyword))
		{
			Name.remove_prefix(Keyword.size());
			break;
		}
	}
	return Name;
}
//---------------------------------------------------------------------

template<typename T>
consteval auto MakeTypeNameStorage()
{
	constexpr std::string_view Name = ExtractTypeName<T>();
	CFixedString<Name.size() + 1> Storage;
	std::copy(Name.begin(), Name.end(), Storage.Data);
	return Storage;
}
//---------------------------------------------------------------------

template<typename T> inline constexpr auto TypeNameStorage = MakeTypeNameStorage<T>();

constexpr bool IsPortableTypeName(std::string_view Name)
{
	return Name.find_first_of("<({`'") == std::string_view::npos;
}
//---------------------------------------------------------------------

}

// Members are inherited, but a pointer to an inherited member function has the type of the base
template<typename T>
concept HasOwnTypeName = requires { requires std::is_same_v<decltype(&T::DEM_OwnTypeNameTag), void (T::*)() const>; };

namespace Detail
{

// Compilers spell these differently, e.g. MSVC says __int64 and GCC long long int
template<typename T> constexpr std::string_view FundamentalTypeName{};
template<> constexpr std::string_view FundamentalTypeName<short> = "short";
template<> constexpr std::string_view FundamentalTypeName<unsigned short> = "unsigned short";
template<> constexpr std::string_view FundamentalTypeName<long> = "long";
template<> constexpr std::string_view FundamentalTypeName<unsigned long> = "unsigned long";
template<> constexpr std::string_view FundamentalTypeName<long long> = "long long";
template<> constexpr std::string_view FundamentalTypeName<unsigned long long> = "unsigned long long";

template<typename T>
consteval std::string_view OwnOrAutoTypeName()
{
	if constexpr (HasOwnTypeName<T>)
		return T::DEM_OwnTypeName;
	else if constexpr (!FundamentalTypeName<T>.empty())
		return FundamentalTypeName<T>;
	else
		return TypeNameStorage<T>.View();
}
//---------------------------------------------------------------------

}

// Name given with DEM_TYPE_NAME or the fully qualified name of T, the same on all compilers.
// Automatic names of templates, local and anonymous namespace types are rejected.
template<typename T>
consteval std::string_view TypeName()
{
	constexpr std::string_view Name = Detail::OwnOrAutoTypeName<T>();
	static_assert(HasOwnTypeName<T> || Detail::IsPortableTypeName(Name), "Automatic type name differs between compilers for templates, local and anonymous namespace types, add DEM_TYPE_NAME");
	return Name;
}
//---------------------------------------------------------------------

}
