#pragma once
#include <rtm/math.h>
#include <cstddef>
#include <iterator>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

// Various compile-time type traits and utilities

namespace DEM::Meta
{
// TODO: C++20 std::equality_comparable, std::equality_comparable_with
template <class T, class U, class = void>
constexpr bool is_equality_comparable = false;

template <class T, class U>
constexpr bool is_equality_comparable<T, U, std::void_t<decltype(std::declval<T&>() == std::declval<U&>())>> = true;

template <class T, class U, class = void>
constexpr bool is_less_comparable = false;

template <class T, class U>
constexpr bool is_less_comparable<T, U, std::void_t<decltype(std::declval<T&>() < std::declval<U&>())>> = true;

template<typename T>
constexpr bool is_simd_type = false
#ifdef RTM_SSE2_INTRINSICS
	|| std::is_same_v<T, __m128>
#endif
#ifdef RTM_AVX_INTRINSICS
	|| std::is_same_v<T, __m256>
#endif
#ifdef __AVX512F__
	|| std::is_same_v<T, __m512>
#endif
;

template<typename T>
constexpr bool should_pass_by_value = (std::is_trivially_copyable_v<std::decay_t<T>> && sizeof(std::decay_t<T>) <= 2 * sizeof(void*)) || is_simd_type<std::decay_t<T>>;

template<typename T> concept IsNumber = std::is_arithmetic_v<T> && !std::is_same_v<T, bool>;

// Moving an object by copying its bytes and then forgetting the source is valid. Specialize for such non-trivial types.
template<typename T> constexpr bool IsTriviallyRelocatable = std::is_trivially_copyable_v<T>;

namespace Detail
{

template<typename E, typename T>
concept IsNonNarrowing = requires(T&& Value) { std::type_identity_t<E[]>{ std::forward<T>(Value) }; };

template<typename T, typename E>
struct CConversionOverload
{
	E operator ()(E) const requires IsNonNarrowing<E, T>;
};

template<typename T, typename... E>
struct CConversionOverloads : CConversionOverload<T, E>...
{
	using CConversionOverload<T, E>::operator ()...;
};

template<typename T, typename... E>
struct CNonNarrowingMatch { using type = void; };

template<typename T, typename... E> requires requires { CConversionOverloads<T, E...>{}(std::declval<T>()); }
struct CNonNarrowingMatch<T, E...> { using type = decltype(CConversionOverloads<T, E...>{}(std::declval<T>())); };

template<typename T, typename E>
constexpr bool IsSameNumberKind = (IsNumber<T> || std::is_enum_v<T>) && IsNumber<E> && (std::is_floating_point_v<T> == std::is_floating_point_v<E>);

template<typename T, typename... E> struct CSameKindNumber { using type = void; };

template<typename T, typename E1, typename... ERest>
struct CSameKindNumber<T, E1, ERest...>
{
	using type = std::conditional_t<IsSameNumberKind<T, E1>, E1, typename CSameKindNumber<T, ERest...>::type>;
};

template<typename T, typename... E>
struct CBestMatch
{
	using TNonNarrowing = typename CNonNarrowingMatch<T, E...>::type;
	using type = std::conditional_t<std::is_void_v<TNonNarrowing>, typename CSameKindNumber<std::remove_cvref_t<T>, E...>::type, TNonNarrowing>;
};

}

// The type from E to store T: the best non-narrowing conversion, as std::variant chooses it, or else the first number of
// the same kind, integral or floating, e.g. U32 or enum to int, double to float. Never bool for other types. void if none or ambiguous.
template<typename T, typename... E>
using best_match_t = typename Detail::CBestMatch<T, E...>::type;
//---------------------------------------------------------------------

template<typename T, typename... TTypes>
constexpr size_t index_of_type()
{
	size_t i = 0;
	const bool Found = ((++i && std::is_same_v<T, TTypes>) || ...);
	return i - Found;
}
//---------------------------------------------------------------------

template<typename T, typename... TTypes>
constexpr bool contains_type()
{
	return (std::is_same_v<T, TTypes> || ...);
}
//---------------------------------------------------------------------

// Index of the first true value, or the count if there is none
template<bool... Values>
consteval size_t FindFirstTrue()
{
	constexpr bool IsTrue[] = { Values..., false };
	for (size_t I = 0; I < sizeof...(Values); ++I)
		if (IsTrue[I]) return I;
	return sizeof...(Values);
}
//---------------------------------------------------------------------

template<typename T> concept IsContainer = requires { typename T::value_type; std::begin(std::declval<T&>()); };
template<typename T> concept IsMap = IsContainer<T> && requires { typename T::mapped_type; };
template<typename T> concept IsOptional = !IsContainer<T> && requires(const T& Value) { typename T::value_type; Value.has_value(); *Value; };
template<typename T> concept IsTupleLike = !IsContainer<T> && requires { std::tuple_size<T>::value; };

template<typename T> constexpr bool IsUniquePtr = false;
template<typename T, typename TDeleter> constexpr bool IsUniquePtr<std::unique_ptr<T, TDeleter>> = true;

template<typename T> constexpr bool IsComparedByPointee = false;

template<typename T> using TRangeValue = std::remove_cvref_t<decltype(*std::begin(std::declval<const T&>()))>;
template<typename T> using TPointee = std::remove_cvref_t<decltype(*std::declval<T&>())>;
//---------------------------------------------------------------------

template<typename T>
concept IsConstantDefault = requires { typename std::integral_constant<int, (static_cast<void>(T{}), 0)>; };

// A default constructed value of T, shared by all callers
template<typename T>
const T& DefaultValue()
{
	if constexpr (IsConstantDefault<T>)
	{
		static constexpr T Value{};
		return Value;
	}
	else
	{
		// Never destroyed, so that it doesn't depend on the destruction order of other statics
		alignas(T) static std::byte Storage[sizeof(T)];
		static const T* const pValue = new (Storage) T{};
		return *pValue;
	}
}
//---------------------------------------------------------------------

// https://stackoverflow.com/questions/46278997/variadic-templates-and-switch-statement
template<typename T, T... Is, typename F>
decltype(auto) compile_switch(T i, std::integer_sequence<T, Is...>, F f)
{
	using return_type = std::common_type_t<decltype(f(std::integral_constant<T, Is>{}))... > ;
	if constexpr (std::is_void_v<return_type>)
	{
		std::initializer_list<int>({ (i == Is ? (f(std::integral_constant<T, Is>{})),0 : 0)... });
	}
	else
	{
		return_type ret{};
		std::initializer_list<int>({ (i == Is ? (ret = f(std::integral_constant<T, Is>{})),0 : 0)... });
		return ret;
	}
}
//---------------------------------------------------------------------

}
