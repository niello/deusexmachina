#pragma once
#include <Data/Hash.h>
#include <Data/TypeName.h>
#include <Data/TypeTraits.h>
#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <new>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

// Compile-time description of types without code generation. Place the description right after the type, in its namespace:
//
//   DEM_META_BEGIN(CFoo)
//       DEM_META_FLAGS(NoEdit)
//       DEM_ATTR(CTooltip{ "Type attribute" })
//       DEM_FIELD(Count)
//       DEM_FIELD(Cache, NoSave)
//       DEM_PROPERTY(ID, GetID, SetID, Code(1))
//       DEM_METHOD(Reset, NoScript)
//       DEM_METHOD_SIG(Add, void(int), Name("AddInt"))
//   DEM_META_END
//
// or inside the class with DEM_META_INTRUSIVE_BEGIN to describe private members. Consumers iterate members with
// Meta::ForEachMember<T>([](auto Member) { ... }), where Member is an empty handle with constexpr properties.
// Methods are iterated the same way with Meta::ForEachMethod<T>. Both are also found by name: TMemberNamed and
// TMethodNamed for names known at compile time, WithMember and WithMethod for runtime names.
// Type flags are added to all members and methods of the type and to all members of this type in other types.

#ifndef DEM_EDITOR
#define DEM_EDITOR 0
#endif

#if DEM_EDITOR
#define DEM_EDITOR_ONLY(...) __VA_ARGS__
#else
#define DEM_EDITOR_ONLY(...)
#endif

#define DEM_META_BEGIN(Class) DEM_META_BEGIN_IMPL(Class, )
#define DEM_META_INTRUSIVE_BEGIN(Class) DEM_META_BEGIN_IMPL(Class, friend)
#define DEM_META_BEGIN_IMPL(Class, Friend) \
	Friend std::type_identity<Class> DEM_MetaSelf(const Class*); \
	Friend constexpr auto DEM_MetaDescribe(std::type_identity<Class>) \
	{ \
		using TClass = Class; \
		using namespace DEM::Meta::Decl; \
		return DEM::Meta::Describe<TClass>(DEM::Meta::CStart{}
#define DEM_META_END ); }
#define DEM_META_NAME(Name) , DEM::Meta::CTypeName{ Name }
#define DEM_META_FLAGS(Flags) , Flags
#define DEM_ATTR(...) , __VA_ARGS__
#define DEM_BASE(Base) , DEM::Meta::CBase<Base>{}
#define DEM_FIELD(Name, ...) , DEM::Meta::Field(#Name, &TClass::Name)(__VA_ARGS__)
#define DEM_PROPERTY(Name, Getter, Setter, ...) , DEM::Meta::Property(#Name, &TClass::Getter, &TClass::Setter)(__VA_ARGS__)
#define DEM_PROPERTY_READ(Name, Getter, ...) , DEM::Meta::Property(#Name, &TClass::Getter, nullptr)(__VA_ARGS__)
#define DEM_METHOD(Name, ...) , DEM::Meta::Method(#Name, &TClass::Name)(__VA_ARGS__)
#define DEM_METHOD_SIG(Name, Signature, ...) , DEM::Meta::Method(#Name, DEM::Meta::SelectOverload<Signature, TClass>(&TClass::Name))(__VA_ARGS__)

namespace DEM::Meta
{
using TMemberCode = uint16_t;
constexpr TMemberCode NO_MEMBER_CODE = (std::numeric_limits<TMemberCode>::max)();
constexpr size_t NO_MEMBER_INDEX = (std::numeric_limits<size_t>::max)();

// Declaration vocabulary available unqualified inside DEM_META_BEGIN/END
inline namespace Decl
{

enum EMetaFlags : uint8_t
{
	NoFlags   = 0,
	NoSave    = 1 << 0,
	NoScript  = 1 << 1,
	NoEdit    = 1 << 2,
	NoCompare = 1 << 3,
	NoDiff    = 1 << 4  // A changed value is saved whole, not as a list of changed members
};

constexpr EMetaFlags operator |(EMetaFlags a, EMetaFlags b)
{
	return static_cast<EMetaFlags>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}

struct CCode
{
	TMemberCode Value;
};

constexpr CCode Code(TMemberCode Value) { return { Value }; }

struct CName
{
	std::string_view Value;
};

constexpr CName Name(std::string_view Value) { return { Value }; }

}

struct CStart {};

template<typename T>
struct CBase {};

struct CTypeName
{
	std::string_view Value;
};

template<typename TSignature, typename TClass>
constexpr TSignature TClass::* SelectOverload(TSignature TClass::* Ptr) { return Ptr; }

template<typename TSignature, typename TClass>
constexpr TSignature* SelectOverload(TSignature* Ptr) { return Ptr; }

template<typename T> struct CMetadata;

constexpr TMemberCode HashMemberName(std::string_view Name)
{
	const uint32_t Hash = Utils::Hash(Name);
	return static_cast<TMemberCode>(Hash ^ (Hash >> 16));
}

template<typename T>
concept IsDescribed = requires { DEM_MetaDescribe(std::type_identity<T>{}); };

template<typename T>
concept HasDescribedAncestor = !IsDescribed<T> && requires { DEM_MetaSelf(static_cast<const T*>(nullptr)); };

template<typename T>
concept IsDescribedOrDerived = IsDescribed<T> || HasDescribedAncestor<T>;

namespace Detail
{

template<typename T> struct CMemberPtrTraits {};

template<typename C, typename V>
struct CMemberPtrTraits<V C::*>
{
	using TClass = C;
	using TType = V;
};

template<typename TFn> struct CFnTraits {};
template<typename R, typename... A> struct CFnTraits<R(A...)> { using TReturn = R; };
template<typename R, typename... A> struct CFnTraits<R(A...) const> { using TReturn = R; };
template<typename R, typename... A> struct CFnTraits<R(A...) noexcept> { using TReturn = R; };
template<typename R, typename... A> struct CFnTraits<R(A...) const noexcept> { using TReturn = R; };

template<typename TFnPtr>
using TGetterValue = std::remove_cvref_t<typename CFnTraits<typename CMemberPtrTraits<TFnPtr>::TType>::TReturn>;

}

template<typename TPtr>
struct CFieldAccess
{
	static_assert(std::is_member_object_pointer_v<TPtr>, "DEM_FIELD argument must be a data member, use DEM_PROPERTY or DEM_METHOD for methods");

	using TValue = typename Detail::CMemberPtrTraits<TPtr>::TType;

	static constexpr bool IsField = true;
	static constexpr bool CanWrite = true;

	TPtr Ptr;
};

template<typename TGetter, typename TSetter>
struct CPropertyAccess
{
	using TClass = typename Detail::CMemberPtrTraits<TGetter>::TClass;
	using TValue = Detail::TGetterValue<TGetter>;

	static_assert(std::is_invocable_v<TGetter, const TClass&>, "Getter must be callable on a const object without arguments");
	static_assert(std::is_null_pointer_v<TSetter> || std::is_invocable_v<TSetter, TClass&, const TValue&>, "Setter must accept the value returned by the getter");

	static constexpr bool IsField = false;
	static constexpr bool CanWrite = !std::is_null_pointer_v<TSetter>;

	TGetter Getter;
	TSetter Setter;
};

namespace Detail
{

template<size_t I, typename T>
struct CValueLeaf
{
	T Value;
};

template<typename TIndices, typename... T> struct CValueListImpl;

template<size_t... I, typename... T>
struct CValueListImpl<std::index_sequence<I...>, T...> : CValueLeaf<I, T>...
{
	static constexpr size_t Count = sizeof...(T);
};

// Aggregate used instead of std::tuple, which is much more expensive to instantiate in MSVC
template<typename... T>
using CValueList = CValueListImpl<std::index_sequence_for<T...>, T...>;

template<size_t I, typename T>
constexpr const T& GetAt(const CValueLeaf<I, T>& Leaf) { return Leaf.Value; }

constexpr uint8_t AsFlags(EMetaFlags Flags) { return Flags; }
template<typename T> constexpr uint8_t AsFlags(const T&) { return 0; }

template<typename... TExtras>
constexpr EMetaFlags CollectFlags(const TExtras&... Extras)
{
	return static_cast<EMetaFlags>((uint8_t{ 0 } | ... | AsFlags(Extras)));
}

template<typename T>
constexpr void TakeName(std::string_view& Name, const T& Extra)
{
	if constexpr (std::is_same_v<T, CName>) Name = Extra.Value;
}

template<typename... TExtras>
constexpr std::string_view CollectName(std::string_view DeclaredName, const TExtras&... Extras)
{
	std::string_view Name = DeclaredName;
	(TakeName(Name, Extras), ...);
	return Name;
}

template<typename T>
constexpr void TakeCode(TMemberCode& Code, const T& Extra)
{
	if constexpr (std::is_same_v<T, CCode>) Code = Extra.Value;
}

template<typename... TExtras>
constexpr TMemberCode CollectCode(std::string_view Name, const TExtras&... Extras)
{
	TMemberCode Code = HashMemberName(Name);
	(TakeCode(Code, Extras), ...);
	return Code;
}

template<typename T>
constexpr bool IsMemberExtra = std::is_same_v<T, EMetaFlags> || std::is_same_v<T, CCode> || std::is_same_v<T, CName>;

template<bool... Selected>
consteval auto MakeSelectedIndices()
{
	constexpr bool IsSelected[] = { Selected..., false };
	std::array<size_t, (size_t{ Selected } + ... + 0)> Result{};
	size_t K = 0;
	for (size_t I = 0; I < sizeof...(Selected); ++I)
		if (IsSelected[I]) Result[K++] = I;
	return Result;
}

template<auto Indices, typename TList, size_t... K>
constexpr auto SelectAt(std::index_sequence<K...>, const TList& List)
{
	return CValueList<std::remove_cvref_t<decltype(GetAt<Indices[K]>(List))>...>{ { GetAt<Indices[K]>(List) }... };
}

template<auto Indices, typename... TItems>
constexpr auto SelectItems(const TItems&... Items)
{
	if constexpr (Indices.empty())
		return CValueList<>{};
	else
		return SelectAt<Indices>(std::make_index_sequence<Indices.size()>{}, CValueList<const TItems&...>{ { Items }... });
}

template<typename... TExtras>
constexpr auto CollectAttributes(const TExtras&... Extras)
{
	return SelectItems<MakeSelectedIndices<!IsMemberExtra<TExtras>...>()>(Extras...);
}

inline constexpr size_t NO_ATTR_INDEX = (std::numeric_limits<size_t>::max)();

template<bool... Values>
consteval size_t FindFirstTrue()
{
	constexpr bool IsTrue[] = { Values..., false };
	for (size_t I = 0; I < sizeof...(Values); ++I)
		if (IsTrue[I]) return I;
	return NO_ATTR_INDEX;
}

// Attributes are queried by kind, which is the attribute type itself or its base, e.g. CAssetTypeTag for CAssetType<T>,
// and returned as their exact type
template<typename TKind, typename TList> constexpr size_t AttrIndex = NO_ATTR_INDEX;
template<typename TKind, size_t... I, typename... T>
constexpr size_t AttrIndex<TKind, CValueListImpl<std::index_sequence<I...>, T...>> = FindFirstTrue<std::is_base_of_v<TKind, T>...>();

// Handles forward to these instead of inheriting them, because an extra base class of every member handle noticeably
// slows down compilation
template<typename TKind, typename TInfo>
constexpr size_t AttrIndexIn = AttrIndex<TKind, std::remove_cvref_t<decltype(TInfo::Attrs)>>;

template<typename TKind, typename TInfo>
constexpr decltype(auto) GetAttrIn()
{
	if constexpr (AttrIndexIn<TKind, TInfo> != NO_ATTR_INDEX)
		return GetAt<AttrIndexIn<TKind, TInfo>>(TInfo::Attrs);
	else
		static_assert(AttrIndexIn<TKind, TInfo> != NO_ATTR_INDEX, "No attribute of this kind");
}

template<typename TKind, typename TInfo>
constexpr auto FindAttrIn()
{
	if constexpr (AttrIndexIn<TKind, TInfo> != NO_ATTR_INDEX)
		return &GetAt<AttrIndexIn<TKind, TInfo>>(TInfo::Attrs);
	else
		return static_cast<const TKind*>(nullptr);
}

template<typename T>
constexpr void TakeTypeName(std::string_view& Name, const T& Element)
{
	if constexpr (std::is_same_v<T, CTypeName>) Name = Element.Value;
}

template<typename... TElements>
constexpr std::string_view CollectTypeName(const TElements&... Elements)
{
	std::string_view Name;
	(TakeTypeName(Name, Elements), ...);
	return Name;
}

template<typename T, bool UseAutoName>
consteval std::string_view ResolveTypeName(std::string_view DeclaredName)
{
	if constexpr (UseAutoName)
		return OwnOrAutoTypeName<T>();
	else
		return DeclaredName;
}

enum class EMemberError : uint8_t
{
	None,
	ReservedCode,
	DuplicateCode,
	DuplicateName
};

struct CMemberError
{
	EMemberError Kind = EMemberError::None;
	size_t       First = 0; // 1-based positions of members in the description
	size_t       Second = 0;
	TMemberCode  Code = 0;
};

struct CEqualPair
{
	size_t First = 0; // 1-based positions, 0 if not found
	size_t Second = 0;
};

template<typename TValue, size_t N>
consteval CEqualPair FindEqualPair(const std::array<TValue, N>& Values)
{
	for (size_t i = 0; i < N; ++i)
		for (size_t j = i + 1; j < N; ++j)
			if (Values[i] == Values[j]) return { i + 1, j + 1 };
	return {};
}

template<size_t N>
consteval CMemberError FindMemberError(const std::array<std::string_view, N>& Names, const std::array<TMemberCode, N>& Codes)
{
	for (size_t i = 0; i < N; ++i)
		if (Codes[i] == NO_MEMBER_CODE) return { EMemberError::ReservedCode, i + 1, 0, NO_MEMBER_CODE };
	// Names first, because equal names also give equal automatic codes
	if (const auto [First, Second] = FindEqualPair(Names); First)
		return { EMemberError::DuplicateName, First, Second, Codes[First - 1] };
	if (const auto [First, Second] = FindEqualPair(Codes); First)
		return { EMemberError::DuplicateCode, First, Second, Codes[First - 1] };
	return {};
}

// Instantiated only on error, so that the compiler prints the type, member positions and code in the instantiation trail
template<typename T, size_t Member>
struct CReservedMemberCode { static_assert(Member == 0, "Member code equals NO_MEMBER_CODE, set an explicit Code() for this member"); };

template<typename T, size_t FirstMember, size_t SecondMember, TMemberCode Code>
struct CMemberCodeCollision { static_assert(FirstMember == 0, "Member codes collide, set an explicit Code() for one of the members"); };

template<typename T, size_t FirstMember, size_t SecondMember>
struct CMemberNameCollision { static_assert(FirstMember == 0, "Member names must be unique"); };

template<typename T, CMemberError Error>
consteval bool ReportMemberError()
{
	if constexpr (Error.Kind == EMemberError::ReservedCode)
		return sizeof(CReservedMemberCode<T, Error.First>) > 0;
	else if constexpr (Error.Kind == EMemberError::DuplicateCode)
		return sizeof(CMemberCodeCollision<T, Error.First, Error.Second, Error.Code>) > 0;
	else if constexpr (Error.Kind == EMemberError::DuplicateName)
		return sizeof(CMemberNameCollision<T, Error.First, Error.Second>) > 0;
	else
		return true;
}

template<typename T, size_t FirstMethod, size_t SecondMethod>
struct CMethodNameCollision { static_assert(FirstMethod == 0, "Method names must be unique, give overloads different names with Name()"); };

template<typename T, CEqualPair Collision>
consteval bool ReportMethodError()
{
	if constexpr (Collision.First != 0)
		return sizeof(CMethodNameCollision<T, Collision.First, Collision.Second>) > 0;
	else
		return true;
}

}

namespace Detail
{

// Callbacks must take handles by value, a reference breaks if constexpr (Member.Has(NoSave)) in C++20
template<typename TInfo, EMetaFlags TFlags>
struct CDeclHandle
{
	static constexpr std::string_view Name = TInfo::Name;
	static constexpr EMetaFlags       Flags = TFlags;

	static constexpr bool Has(EMetaFlags Mask) { return (Flags & Mask) == Mask; }

	template<typename TKind>
	static constexpr decltype(auto) GetAttr() { return GetAttrIn<TKind, TInfo>(); }

	template<typename TKind>
	static constexpr auto FindAttr() { return FindAttrIn<TKind, TInfo>(); }
};

// Read-only members can't be loaded, so they are never saved
template<typename TInfo>
constexpr EMetaFlags MemberFlags = std::remove_cvref_t<decltype(TInfo::Access)>::CanWrite ? TInfo::Flags : (TInfo::Flags | NoSave);

}

template<typename TClass, typename TInfo>
struct CMember : Detail::CDeclHandle<TInfo, Detail::MemberFlags<TInfo>>
{
	using TAccess = std::remove_cvref_t<decltype(TInfo::Access)>;
	using TValue = typename TAccess::TValue;

	static constexpr bool        IsField = TAccess::IsField;
	static constexpr bool        CanWrite = TAccess::CanWrite;
	static constexpr TMemberCode Code = TInfo::Code;

	static constexpr const TAccess& Access() { return TInfo::Access; }

	static constexpr decltype(auto) Get(const TClass& Obj)
	{
		if constexpr (IsField)
			return (Obj.*TInfo::Access.Ptr);
		else
			return (Obj.*TInfo::Access.Getter)();
	}

	static constexpr TValue& Ref(TClass& Obj) requires IsField { return Obj.*TInfo::Access.Ptr; }

	template<typename U>
	static constexpr void Set(TClass& Obj, U&& Value) requires CanWrite
	{
		if constexpr (IsField)
			Obj.*TInfo::Access.Ptr = std::forward<U>(Value);
		else
			(Obj.*TInfo::Access.Setter)(std::forward<U>(Value));
	}

	static constexpr TValue TClass::* FieldPtr() requires IsField { return TInfo::Access.Ptr; }
};

template<typename TMember>
using TMemberValue = typename std::remove_cvref_t<TMember>::TValue;

template<typename TAccess, typename TAttrs>
struct CMemberDesc
{
	std::string_view Name;
	TMemberCode      Code;
	EMetaFlags       Flags;
	TAccess          Access;
	TAttrs           Attrs;
};

template<typename TAccess>
struct CMemberDecl
{
	std::string_view DeclaredName;
	TAccess          Access;

	template<typename... TExtras>
	constexpr auto operator ()(const TExtras&... Extras) const
	{
		const std::string_view Name = Detail::CollectName(DeclaredName, Extras...);
		auto Attrs = Detail::CollectAttributes(Extras...);
		return CMemberDesc<TAccess, decltype(Attrs)>{ Name, Detail::CollectCode(Name, Extras...), Detail::CollectFlags(Extras...), Access, Attrs };
	}
};

template<typename TPtr>
constexpr CMemberDecl<CFieldAccess<TPtr>> Field(std::string_view Name, TPtr Ptr)
{
	return { Name, { Ptr } };
}

template<typename TGetter, typename TSetter>
constexpr CMemberDecl<CPropertyAccess<TGetter, TSetter>> Property(std::string_view Name, TGetter Getter, TSetter Setter)
{
	return { Name, { Getter, Setter } };
}

template<typename TPtr, typename TAttrs>
struct CMethodDesc
{
	std::string_view Name;
	EMetaFlags       Flags;
	TPtr             Ptr;
	TAttrs           Attrs;
};

template<typename TPtr>
struct CMethodDecl
{
	std::string_view DeclaredName;
	TPtr             Ptr;

	template<typename... TExtras>
	constexpr auto operator ()(const TExtras&... Extras) const
	{
		static_assert(!(std::is_same_v<TExtras, CCode> || ...), "Methods have no codes");
		auto Attrs = Detail::CollectAttributes(Extras...);
		return CMethodDesc<TPtr, decltype(Attrs)>{ Detail::CollectName(DeclaredName, Extras...), Detail::CollectFlags(Extras...), Ptr, Attrs };
	}
};

template<typename TPtr>
constexpr CMethodDecl<TPtr> Method(std::string_view Name, TPtr Ptr)
{
	static_assert(std::is_member_function_pointer_v<TPtr> || std::is_function_v<std::remove_pointer_t<TPtr>>, "DEM_METHOD argument must be a method or a static function");
	return { Name, Ptr };
}

template<typename TMembers, typename TMethods, typename TAttrs>
struct CTypeDesc
{
	std::string_view Name;
	EMetaFlags       Flags;
	TMembers         Members;
	TMethods         Methods;
	TAttrs           Attrs;
};

namespace Detail
{

// Elements of DEM_META_BEGIN/END other than these are type attributes
template<typename T> constexpr bool IsTypeElement = std::is_same_v<T, CTypeName> || std::is_same_v<T, EMetaFlags>;
template<typename TAccess, typename TAttrs> constexpr bool IsTypeElement<CMemberDesc<TAccess, TAttrs>> = true;
template<typename TPtr, typename TAttrs> constexpr bool IsTypeElement<CMethodDesc<TPtr, TAttrs>> = true;
template<typename TBase> constexpr bool IsTypeElement<CBase<TBase>> = true;

inline constexpr CValueList<> NoParts{};

template<typename TClass, typename T>
constexpr const auto& ToMemberPart(const T&) { return NoParts; }

template<typename TClass, typename TAccess, typename TAttrs>
constexpr const auto& ToMemberPart(const CMemberDesc<TAccess, TAttrs>& Member) { return Member; }

template<typename TClass, typename TBase>
constexpr const auto& ToMemberPart(const CBase<TBase>&)
{
	static_assert(std::is_base_of_v<TBase, TClass>, "DEM_BASE argument must be a base class of the described class");
	return CMetadata<TBase>::Desc.Members;
}

template<typename TClass, typename T>
constexpr const auto& ToMethodPart(const T&) { return NoParts; }

template<typename TClass, typename TPtr, typename TAttrs>
constexpr const auto& ToMethodPart(const CMethodDesc<TPtr, TAttrs>& Method) { return Method; }

template<typename TClass, typename TBase>
constexpr const auto& ToMethodPart(const CBase<TBase>&) { return CMetadata<TBase>::Desc.Methods; }

template<typename T> constexpr size_t PartSize = 1;
template<size_t... I, typename... T> constexpr size_t PartSize<CValueListImpl<std::index_sequence<I...>, T...>> = sizeof...(T);

template<size_t I, typename T>
constexpr const T& PartMember(const T& Single) { return Single; }

template<size_t I, size_t... J, typename... T>
constexpr const auto& PartMember(const CValueListImpl<std::index_sequence<J...>, T...>& Part) { return GetAt<I>(Part); }

struct CFlatIndex
{
	size_t Part;
	size_t Member;
};

template<typename... TParts>
consteval auto MakeFlatIndices()
{
	constexpr size_t Sizes[] = { PartSize<TParts>..., 0 };
	std::array<CFlatIndex, (PartSize<TParts> + ... + 0)> Result{};
	size_t K = 0;
	for (size_t Part = 0; Part < sizeof...(TParts); ++Part)
		for (size_t Member = 0; Member < Sizes[Part]; ++Member)
			Result[K++] = { Part, Member };
	return Result;
}

template<auto Indices, typename TParts, size_t... K>
constexpr auto FlattenPartsAt(std::index_sequence<K...>, const TParts& Parts)
{
	return CValueList<std::remove_cvref_t<decltype(PartMember<Indices[K].Member>(GetAt<Indices[K].Part>(Parts)))>...>{
		{ PartMember<Indices[K].Member>(GetAt<Indices[K].Part>(Parts)) }... };
}

// Inherited member lists are inlined into the flat list of the described type
template<typename... TParts>
constexpr auto FlattenParts(const TParts&... Parts)
{
	if constexpr ((PartSize<TParts> + ... + 0) == 0)
	{
		return CValueList<>{};
	}
	else
	{
		constexpr auto Indices = MakeFlatIndices<TParts...>();
		return FlattenPartsAt<Indices>(std::make_index_sequence<Indices.size()>{}, CValueList<const TParts&...>{ { Parts }... });
	}
}

template<size_t... I, typename... TMembers>
consteval CMemberError FindMemberError(const CValueListImpl<std::index_sequence<I...>, TMembers...>& Members)
{
	return FindMemberError<sizeof...(I)>({ GetAt<I>(Members).Name... }, { GetAt<I>(Members).Code... });
}

template<size_t... I, typename... TMethods>
consteval CEqualPair FindMethodNameCollision(const CValueListImpl<std::index_sequence<I...>, TMethods...>& Methods)
{
	return FindEqualPair(std::array<std::string_view, sizeof...(I)>{ GetAt<I>(Methods).Name... });
}

}

template<typename TClass, typename... TElements>
constexpr auto Describe(CStart, const TElements&... Elements)
{
	static_assert(!((std::is_same_v<TElements, CCode> || std::is_same_v<TElements, CName>) || ...), "Code() and Name() are written inside a member declaration, use DEM_META_NAME for the type name");

	auto Members = Detail::FlattenParts(Detail::ToMemberPart<TClass>(Elements)...);
	auto Methods = Detail::FlattenParts(Detail::ToMethodPart<TClass>(Elements)...);
	auto Attrs = Detail::SelectItems<Detail::MakeSelectedIndices<!Detail::IsTypeElement<TElements>...>()>(Elements...);
	return CTypeDesc<decltype(Members), decltype(Methods), decltype(Attrs)>{
		Detail::CollectTypeName(Elements...), Detail::CollectFlags(Elements...), Members, Methods, Attrs };
}

namespace Detail
{

// Type attributes are not inherited from DEM_BASE
template<typename T>
struct CTypeAttrs
{
	static constexpr const auto& Attrs = CMetadata<T>::Desc.Attrs;
};

// An undescribed type gets an empty description, so that only the failed check is reported, without follow-up errors
template<typename T>
consteval auto DescribeOrEmpty()
{
	if constexpr (IsDescribed<T>)
		return DEM_MetaDescribe(std::type_identity<T>{});
	else
		return Describe<T>(CStart{}, CTypeName{ "Undescribed" });
}

}

template<typename T>
struct CMetadata
{
	static_assert(IsDescribed<T> || !HasDescribedAncestor<T>, "Type has no own description while its ancestor has one, add DEM_META_BEGIN(Type) DEM_BASE(Ancestor) DEM_META_END");
	static_assert(IsDescribedOrDerived<T>, "Type has no metadata description");

	static constexpr auto             Desc = Detail::DescribeOrEmpty<T>();
	static constexpr size_t           MemberCount = Desc.Members.Count;
	static constexpr size_t           MethodCount = Desc.Methods.Count;
	static constexpr std::string_view Name = Detail::ResolveTypeName<T, Desc.Name.empty()>(Desc.Name);
	static constexpr EMetaFlags       Flags = Desc.Flags;

	// A polymorphic object may need its name at runtime where its description is not visible, only its class
	static constexpr bool HasDeclaredName = IsDescribed<T> && !Desc.Name.empty();
	static_assert(!HasDeclaredName || !HasOwnTypeName<T>, "Type is named inside the class with DEM_TYPE_NAME, remove DEM_META_NAME");
	static_assert(!HasDeclaredName || !std::is_polymorphic_v<T>, "Polymorphic classes are named inside the class with DEM_TYPE_NAME instead of DEM_META_NAME");
	static_assert(!Desc.Name.empty() || HasOwnTypeName<T> || Detail::IsPortableTypeName(Name), "Automatic type name differs between compilers for templates, local and anonymous namespace types, add DEM_META_NAME");
	static_assert(Detail::ReportMemberError<T, Detail::FindMemberError(Desc.Members)>());
	static_assert(Detail::ReportMethodError<T, Detail::FindMethodNameCollision(Desc.Methods)>());

	static constexpr bool Has(EMetaFlags Mask) { return (Flags & Mask) == Mask; }

	template<typename TKind>
	static constexpr decltype(auto) GetAttr() { return Detail::GetAttrIn<TKind, Detail::CTypeAttrs<T>>(); }

	template<typename TKind>
	static constexpr auto FindAttr() { return Detail::FindAttrIn<TKind, Detail::CTypeAttrs<T>>(); }
};

// Flags added to every member of type T in other types. Specialize for undescribed types, e.g. for signals:
// template<> inline constexpr EMetaFlags DEM::Meta::TypeFlags<CSignal> = NoSave | NoCompare;
template<typename T> constexpr EMetaFlags TypeFlags = NoFlags;
template<IsDescribed T> constexpr EMetaFlags TypeFlags<T> = CMetadata<T>::Flags;

template<typename T> concept IsDiffedByMembers = IsDescribed<T> && !(TypeFlags<T> & NoDiff);

namespace Detail
{

template<typename T, size_t I>
struct CIndexedMemberInfo
{
	static constexpr const auto&      Desc = GetAt<I>(CMetadata<T>::Desc.Members);
	static constexpr std::string_view Name = Desc.Name;
	static constexpr TMemberCode      Code = Desc.Code;
	static constexpr EMetaFlags       Flags = Desc.Flags | CMetadata<T>::Flags | TypeFlags<typename decltype(Desc.Access)::TValue>;
	static constexpr auto             Access = Desc.Access;
	static constexpr const auto&      Attrs = Desc.Attrs;
};

}

template<typename T, size_t I>
using TMemberAt = CMember<T, Detail::CIndexedMemberInfo<T, I>>;

template<typename T, typename F>
constexpr void ForEachMember(F&& Callback)
{
	[&]<size_t... I>(std::index_sequence<I...>)
	{
		(Callback(TMemberAt<T, I>{}), ...);
	}(std::make_index_sequence<CMetadata<T>::MemberCount>{});
}

template<typename TInfo>
struct CMethod : Detail::CDeclHandle<TInfo, TInfo::Flags>
{
	using TPtr = std::remove_cvref_t<decltype(TInfo::Ptr)>;

	static constexpr bool IsStatic = !std::is_member_function_pointer_v<TPtr>;
	static constexpr TPtr Ptr = TInfo::Ptr;

	template<typename... TArgs>
	static constexpr decltype(auto) Invoke(TArgs&&... Args) requires IsStatic
	{
		return Ptr(std::forward<TArgs>(Args)...);
	}

	template<typename TObj, typename... TArgs>
	static constexpr decltype(auto) Invoke(TObj&& Obj, TArgs&&... Args) requires (!IsStatic)
	{
		return (std::forward<TObj>(Obj).*Ptr)(std::forward<TArgs>(Args)...);
	}
};

namespace Detail
{

template<typename T, size_t I>
struct CIndexedMethodInfo
{
	static constexpr const auto&      Desc = GetAt<I>(CMetadata<T>::Desc.Methods);
	static constexpr std::string_view Name = Desc.Name;
	static constexpr EMetaFlags       Flags = Desc.Flags | CMetadata<T>::Flags;
	static constexpr auto             Ptr = Desc.Ptr;
	static constexpr const auto&      Attrs = Desc.Attrs;
};

}

template<typename T, size_t I>
using TMethodAt = CMethod<Detail::CIndexedMethodInfo<T, I>>;

template<typename T, typename F>
constexpr void ForEachMethod(F&& Callback)
{
	[&]<size_t... I>(std::index_sequence<I...>)
	{
		(Callback(TMethodAt<T, I>{}), ...);
	}(std::make_index_sequence<CMetadata<T>::MethodCount>{});
}

// Every runtime table is a separate variable template, so that it is instantiated only when used

struct CNameKey
{
	std::string_view Name;
	uint16_t         Index;
};

struct CMemberCodeKey
{
	TMemberCode Code;
	uint16_t    Index;
};

template<typename T, typename V>
struct CFieldKey
{
	std::string_view Name;
	V T::*           Ptr;
};

struct CTypeInfo;

struct CMemberInfo
{
	std::string_view Name;
	TMemberCode      Code;
	EMetaFlags       Flags;
	const CTypeInfo* pType; // Not null for described value types
};

namespace Detail
{

template<typename TKeys>
constexpr auto FindKeyByName(const TKeys& Keys, std::string_view Name)
{
	auto It = std::lower_bound(Keys.begin(), Keys.end(), Name, [](const auto& Key, std::string_view Value) { return Key.Name < Value; });
	return (It != Keys.end() && It->Name == Name) ? &*It : nullptr;
}

constexpr const CMemberCodeKey* FindKeyByCode(std::span<const CMemberCodeKey> Keys, TMemberCode Code)
{
	auto It = std::lower_bound(Keys.begin(), Keys.end(), Code, [](const CMemberCodeKey& Key, TMemberCode Value) { return Key.Code < Value; });
	return (It != Keys.end() && It->Code == Code) ? &*It : nullptr;
}

template<size_t... I, typename... TItems>
consteval auto MakeNameKeys(const CValueListImpl<std::index_sequence<I...>, TItems...>& Items)
{
	std::array<CNameKey, sizeof...(I)> Keys{ CNameKey{ GetAt<I>(Items).Name, static_cast<uint16_t>(I) }... };
	std::sort(Keys.begin(), Keys.end(), [](const CNameKey& a, const CNameKey& b) { return a.Name < b.Name; });
	return Keys;
}

template<typename T>
consteval auto MakeMemberCodeKeys()
{
	std::array<CMemberCodeKey, CMetadata<T>::MemberCount> Keys{};
	uint16_t Index = 0;
	ForEachMember<T>([&Keys, &Index](auto Member)
	{
		Keys[Index] = { Member.Code, Index };
		++Index;
	});
	std::sort(Keys.begin(), Keys.end(), [](const CMemberCodeKey& a, const CMemberCodeKey& b) { return a.Code < b.Code; });
	return Keys;
}

template<typename T> inline constexpr auto MemberNameKeys = MakeNameKeys(CMetadata<T>::Desc.Members);
template<typename T> inline constexpr auto MethodNameKeys = MakeNameKeys(CMetadata<T>::Desc.Methods);
template<typename T> inline constexpr auto MemberCodeKeys = MakeMemberCodeKeys<T>();

template<typename T, typename V>
consteval size_t CountFieldsOfType()
{
	size_t Count = 0;
	ForEachMember<T>([&Count](auto Member)
	{
		if constexpr (Member.IsField && std::is_same_v<typename decltype(Member)::TValue, V>) ++Count;
	});
	return Count;
}

template<typename T, typename V>
consteval auto MakeFieldKeys()
{
	std::array<CFieldKey<T, V>, CountFieldsOfType<T, V>()> Keys{};
	size_t Index = 0;
	ForEachMember<T>([&Keys, &Index](auto Member)
	{
		if constexpr (Member.IsField && std::is_same_v<typename decltype(Member)::TValue, V>)
			Keys[Index++] = { Member.Name, Member.FieldPtr() };
	});
	std::sort(Keys.begin(), Keys.end(), [](const CFieldKey<T, V>& a, const CFieldKey<T, V>& b) { return a.Name < b.Name; });
	return Keys;
}

template<typename T> consteval CTypeInfo MakeTypeInfo();

}

// Fields of T with value type V, sorted by name. Properties are not included.
template<typename T, typename V> inline constexpr auto FieldKeys = Detail::MakeFieldKeys<T, V>();

namespace Detail
{
enum class EOp { CopyConstruct, CopyAssign, CompareEqual };

template<typename T> concept IsContainer = requires { typename T::value_type; std::begin(std::declval<T&>()); };
template<typename T> concept IsOptional = !IsContainer<T> && requires(const T& Value) { typename T::value_type; Value.has_value(); *Value; };
template<typename T> concept IsTupleLike = !IsContainer<T> && requires { std::tuple_size<T>::value; };

template<EOp Op, typename T> constexpr bool IsDeclared =
	(Op == EOp::CopyConstruct) ? std::is_copy_constructible_v<T> :
	(Op == EOp::CopyAssign) ? std::is_copy_assignable_v<T> :
	std::equality_comparable<T>;

// Containers, optional, pair, tuple and implicit copies of described types are declared even when their parts lack
// the operation, so look at the parts too
template<EOp Op, typename T> constexpr bool Supports = IsDeclared<Op, T>;

// Ordered associative containers copy by constructing elements, others also assign over existing ones.
// MSVC unordered maps assign their pairs with the const removed from the key.
template<typename T> struct CAssignedElement { using TType = typename T::value_type; };
template<typename T> requires requires { typename T::mapped_type; }
struct CAssignedElement<T> { using TType = std::pair<typename T::key_type, typename T::mapped_type>; };

template<EOp Op, IsContainer T> constexpr bool Supports<Op, T> =
	IsDeclared<Op, T> && Supports<(Op == EOp::CopyAssign) ? EOp::CopyConstruct : Op, typename T::value_type> &&
	(Op != EOp::CopyAssign || requires { typename T::key_compare; } || Supports<EOp::CopyAssign, typename CAssignedElement<T>::TType>);

// Assigning a value to an empty optional constructs it
template<EOp Op, IsOptional T> constexpr bool Supports<Op, T> =
	IsDeclared<Op, T> && Supports<Op, typename T::value_type> && (Op != EOp::CopyAssign || Supports<EOp::CopyConstruct, typename T::value_type>);

template<EOp Op, typename T, size_t... I>
consteval bool ElementsSupport(std::index_sequence<I...>) { return (Supports<Op, std::tuple_element_t<I, T>> && ...); }

template<EOp Op, IsTupleLike T> constexpr bool Supports<Op, T> =
	IsDeclared<Op, T> && ElementsSupport<Op, T>(std::make_index_sequence<std::tuple_size_v<T>>{});

template<EOp Op, typename T>
consteval bool FieldsSupport()
{
	bool Result = true;
	ForEachMember<T>([&Result](auto Member)
	{
		if constexpr (Member.IsField) Result = Result && Supports<Op, typename decltype(Member)::TValue>;
	});
	return Result;
}

// Defaulted == is already deleted when a field lacks it. A described type containing itself, e.g. in a vector, can't
// be checked this way.
template<EOp Op, IsDescribed T> requires (Op != EOp::CompareEqual)
constexpr bool Supports<Op, T> = IsDeclared<Op, T> && FieldsSupport<Op, T>();
}

template<typename T> constexpr bool CanCopyConstruct = Detail::Supports<Detail::EOp::CopyConstruct, T>;
template<typename T> constexpr bool CanCopyAssign = Detail::Supports<Detail::EOp::CopyAssign, T>;
template<typename T> constexpr bool CanCompareEqual = Detail::Supports<Detail::EOp::CompareEqual, T>;

// Runtime view of any type. Members are listed only for described types.
struct CTypeInfo
{
	std::string_view                Name; // Compiler-specific for undescribed templates, local and anonymous namespace types, don't save these
	uint32_t                        Size;
	uint32_t                        Alignment;
	EMetaFlags                      Flags;
	bool                            IsTriviallyCopyable;
	bool                            IsTriviallyRelocatable;

	// Null when the type has no such operation
	void (*CopyConstruct)(void* pDest, const void* pSrc);
	void (*CopyAssign)(void* pDest, const void* pSrc);
	void (*Destruct)(void* pObj); // Also null when destruction is trivial
	bool (*Equals)(const void* pA, const void* pB);

	std::span<const CMemberInfo>    Members;
	std::span<const CNameKey>       MemberNameKeys;
	std::span<const CMemberCodeKey> MemberCodeKeys;

	constexpr const CMemberInfo* FindMember(std::string_view MemberName) const
	{
		const auto* pKey = Detail::FindKeyByName(MemberNameKeys, MemberName);
		return pKey ? &Members[pKey->Index] : nullptr;
	}

	constexpr const CMemberInfo* FindMember(TMemberCode Code) const
	{
		const auto* pKey = Detail::FindKeyByCode(MemberCodeKeys, Code);
		return pKey ? &Members[pKey->Index] : nullptr;
	}
};

template<typename T> inline constexpr CTypeInfo TypeInfo = Detail::MakeTypeInfo<T>();

namespace Detail
{

template<typename T>
consteval auto MakeMemberInfos()
{
	std::array<CMemberInfo, CMetadata<T>::MemberCount> Infos{};
	size_t Index = 0;
	ForEachMember<T>([&Infos, &Index](auto Member)
	{
		using TValue = typename decltype(Member)::TValue;
		const CTypeInfo* pType = nullptr;
		if constexpr (IsDescribed<TValue>) pType = &TypeInfo<TValue>;
		Infos[Index++] = { Member.Name, Member.Code, Member.Flags, pType };
	});
	return Infos;
}

template<typename T> inline constexpr auto MemberInfos = MakeMemberInfos<T>();

// Laundered, because objects may live in a byte array, e.g. inside CData
template<typename T> T& ObjectAt(void* pObj) { return *std::launder(static_cast<T*>(pObj)); }
template<typename T> const T& ObjectAt(const void* pObj) { return *std::launder(static_cast<const T*>(pObj)); }

template<typename T> void CopyConstructOp(void* pDest, const void* pSrc) { new (pDest) T(ObjectAt<T>(pSrc)); }
template<typename T> void CopyAssignOp(void* pDest, const void* pSrc) { ObjectAt<T>(pDest) = ObjectAt<T>(pSrc); }
template<typename T> void DestructOp(void* pObj) { ObjectAt<T>(pObj).~T(); }
template<typename T> bool EqualsOp(const void* pA, const void* pB) { return ObjectAt<T>(pA) == ObjectAt<T>(pB); }

template<typename T>
consteval CTypeInfo MakeTypeInfo()
{
	CTypeInfo Info{};
	if constexpr (IsDescribedOrDerived<T>)
	{
		Info.Name = CMetadata<T>::Name;
		Info.Members = MemberInfos<T>;
		Info.MemberNameKeys = MemberNameKeys<T>;
		Info.MemberCodeKeys = MemberCodeKeys<T>;
	}
	else
	{
		Info.Name = OwnOrAutoTypeName<T>();
	}

	Info.Size = sizeof(T);
	Info.Alignment = alignof(T);
	Info.Flags = TypeFlags<T>;
	Info.IsTriviallyCopyable = std::is_trivially_copyable_v<T>;
	Info.IsTriviallyRelocatable = Meta::IsTriviallyRelocatable<T>;
	if constexpr (CanCopyConstruct<T>) Info.CopyConstruct = &CopyConstructOp<T>;
	if constexpr (CanCopyAssign<T>) Info.CopyAssign = &CopyAssignOp<T>;
	if constexpr (std::is_destructible_v<T> && !std::is_trivially_destructible_v<T>) Info.Destruct = &DestructOp<T>;
	if constexpr (CanCompareEqual<T>) Info.Equals = &EqualsOp<T>;
	return Info;
}

}

template<typename T>
constexpr size_t FindMemberIndex(std::string_view Name)
{
	const auto* pKey = Detail::FindKeyByName(Detail::MemberNameKeys<T>, Name);
	return pKey ? pKey->Index : NO_MEMBER_INDEX;
}

template<typename T>
constexpr size_t FindMemberIndex(TMemberCode Code)
{
	const auto* pKey = Detail::FindKeyByCode(Detail::MemberCodeKeys<T>, Code);
	return pKey ? pKey->Index : NO_MEMBER_INDEX;
}

template<typename T>
constexpr size_t FindMethodIndex(std::string_view Name)
{
	const auto* pKey = Detail::FindKeyByName(Detail::MethodNameKeys<T>, Name);
	return pKey ? pKey->Index : NO_MEMBER_INDEX;
}

namespace Detail
{

// Fallbacks to 0 are not to cause follow-up errors after the failed check

template<typename T, CFixedString Name>
consteval size_t RequireMemberIndex()
{
	constexpr size_t Index = FindMemberIndex<T>(Name.View());
	static_assert(Index != NO_MEMBER_INDEX, "Type has no member with this name");
	return (Index != NO_MEMBER_INDEX) ? Index : 0;
}

template<typename T, CFixedString Name>
consteval size_t RequireMethodIndex()
{
	constexpr size_t Index = FindMethodIndex<T>(Name.View());
	static_assert(Index != NO_MEMBER_INDEX, "Type has no method with this name");
	return (Index != NO_MEMBER_INDEX) ? Index : 0;
}

}

template<typename T, CFixedString Name>
using TMemberNamed = TMemberAt<T, Detail::RequireMemberIndex<T, Name>()>;

template<typename T, CFixedString Name>
using TMethodNamed = TMethodAt<T, Detail::RequireMethodIndex<T, Name>()>;

namespace Detail
{

// A switch can't be generated from a pack, so cases are written for a block of indices, and each next block is
// handled by a recursive call from the default label. Cases past the count are discarded by if constexpr.
#define DEM_META_VISIT_CASE(I) case I: if constexpr (Offset + I < Count) { Callback(THandleAt<T, Offset + I>{}); return true; } else { return false; }
#define DEM_META_VISIT_CASES_8(I) DEM_META_VISIT_CASE(I) DEM_META_VISIT_CASE(I + 1) DEM_META_VISIT_CASE(I + 2) DEM_META_VISIT_CASE(I + 3) \
	DEM_META_VISIT_CASE(I + 4) DEM_META_VISIT_CASE(I + 5) DEM_META_VISIT_CASE(I + 6) DEM_META_VISIT_CASE(I + 7)

// MSVC compiles it to a jump table
template<template<typename, size_t> typename THandleAt, typename T, size_t Count, size_t Offset = 0, typename F>
constexpr bool VisitIndex(size_t Index, F&& Callback)
{
	switch (Index - Offset)
	{
		DEM_META_VISIT_CASES_8(0)
		DEM_META_VISIT_CASES_8(8)
		DEM_META_VISIT_CASES_8(16)
		DEM_META_VISIT_CASES_8(24)
		default:
		{
			if constexpr (Offset + 32 < Count)
				return VisitIndex<THandleAt, T, Count, Offset + 32>(Index, Callback);
			else
				return false;
		}
	}
}

#undef DEM_META_VISIT_CASES_8
#undef DEM_META_VISIT_CASE

}

template<typename T, typename F>
constexpr bool VisitMember(size_t Index, F&& Callback)
{
	return Detail::VisitIndex<TMemberAt, T, CMetadata<T>::MemberCount>(Index, Callback);
}

template<typename T, typename F>
constexpr bool VisitMethod(size_t Index, F&& Callback)
{
	return Detail::VisitIndex<TMethodAt, T, CMetadata<T>::MethodCount>(Index, Callback);
}

// These call VisitIndex directly, because MSVC doesn't always inline VisitMember into them, adding a jump

template<typename T, typename F>
bool WithMember(std::string_view Name, F&& Callback)
{
	return Detail::VisitIndex<TMemberAt, T, CMetadata<T>::MemberCount>(FindMemberIndex<T>(Name), Callback);
}

template<typename T, typename F>
bool WithMember(TMemberCode Code, F&& Callback)
{
	return Detail::VisitIndex<TMemberAt, T, CMetadata<T>::MemberCount>(FindMemberIndex<T>(Code), Callback);
}

// The callback receives a method handle, and must compile for every method of T, e.g. with if constexpr on Invoke
template<typename T, typename F>
bool WithMethod(std::string_view Name, F&& Callback)
{
	return Detail::VisitIndex<TMethodAt, T, CMetadata<T>::MethodCount>(FindMethodIndex<T>(Name), Callback);
}

template<typename T, typename V>
constexpr V T::* FindFieldPtr(std::string_view Name)
{
	static_assert(!FieldKeys<T, V>.empty(), "Type has no fields of the requested value type");
	const auto* pKey = Detail::FindKeyByName(FieldKeys<T, V>, Name);
	return pKey ? pKey->Ptr : nullptr;
}

template<typename V, typename T>
auto* FindMember(T& Obj, std::string_view Name)
{
	const auto Ptr = FindFieldPtr<std::remove_const_t<T>, V>(Name);
	return Ptr ? &(Obj.*Ptr) : nullptr;
}

// pValue points to the member's TValue. Set is nullptr for read-only members.
struct CMemberAccessor
{
	void (*Get)(const void* pObj, void* pValue);
	void (*Set)(void* pObj, const void* pValue);
};

namespace Detail
{

template<typename TMember, typename T>
void GetErased(const void* pObj, void* pValue)
{
	*static_cast<typename TMember::TValue*>(pValue) = TMember::Get(*static_cast<const T*>(pObj));
}

template<typename TMember, typename T>
void SetErased(void* pObj, const void* pValue)
{
	TMember::Set(*static_cast<T*>(pObj), *static_cast<const typename TMember::TValue*>(pValue));
}

template<typename T, size_t I>
consteval CMemberAccessor MakeAccessor()
{
	using TMember = TMemberAt<T, I>;
	if constexpr (TMember::CanWrite)
		return { &GetErased<TMember, T>, &SetErased<TMember, T> };
	else
		return { &GetErased<TMember, T>, nullptr };
}

template<typename T, size_t... I>
consteval auto MakeAccessors(std::index_sequence<I...>)
{
	return std::array<CMemberAccessor, sizeof...(I)>{ MakeAccessor<T, I>()... };
}

}

template<typename T>
inline constexpr auto MemberAccessors = Detail::MakeAccessors<T>(std::make_index_sequence<CMetadata<T>::MemberCount>{});

namespace Detail
{
template<typename T> using TRangeValue = std::remove_cvref_t<decltype(*std::begin(std::declval<const T&>()))>;
}

template<typename T, typename U>
bool IsEqualByValue(const T& a, const U& b)
{
	if constexpr (std::is_same_v<T, U> && IsDescribed<T>)
	{
		bool Result = true;
		ForEachMember<T>([&Result, &a, &b](auto Member)
		{
			if constexpr (!Member.Has(NoCompare))
				Result = Result && IsEqualByValue(Member.Get(a), Member.Get(b));
		});
		return Result;
	}
	else if constexpr (std::is_same_v<T, U> && (std::is_array_v<T> || requires { requires IsDescribed<Detail::TRangeValue<T>>; }))
	{
		using TElement = Detail::TRangeValue<T>;
		if constexpr (std::is_array_v<TElement> || IsDescribed<TElement>)
			return std::equal(std::begin(a), std::end(a), std::begin(b), std::end(b), IsEqualByValue<TElement, TElement>);
		else
			return std::equal(std::begin(a), std::end(a), std::begin(b), std::end(b)); // The STL uses memcmp where it gives the same result
	}
	else
	{
		return a == b;
	}
}

namespace Detail
{

template<typename T>
concept IsConstantDefault = requires { typename std::integral_constant<int, (static_cast<void>(T{}), 0)>; };

}

template<typename T>
const T& DefaultValue()
{
	if constexpr (Detail::IsConstantDefault<T>)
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

template<typename T>
concept IsCopyable = IsDescribed<T> && Detail::FieldsSupport<Detail::EOp::CopyAssign, T>();

template<IsCopyable T>
void CopyMembers(const T& From, T& To)
{
	ForEachMember<T>([&From, &To](auto Member)
	{
		if constexpr (Member.CanWrite) Member.Set(To, Member.Get(From));
	});
}

// Properties are moved only if their getter returns by value, otherwise they are copied
template<typename T>
void MoveMembers(std::type_identity_t<T>&& From, T& To)
{
	ForEachMember<T>([&From, &To](auto Member)
	{
		if constexpr (Member.IsField)
			Member.Ref(To) = std::move(Member.Ref(From));
		else if constexpr (Member.CanWrite)
			Member.Set(To, Member.Get(From));
	});
}

}
