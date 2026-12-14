#pragma once
#include <Resources/ResourceFwd.h>
#include <Resources/InlineAssetCreator.h>
#include <Core/Object.h>
#include <Data/StringID.h>
#include <Data/SerializeToParams.h>

// A container that wraps some actual resource object along with any information
// required for its management. This class is not intended to be a base class for
// specific resources. Inherit from a CObject instead.
// Resource UID may consist of 2 parts and must have at least one of them.
// Format is "engine:path/to/file.ext#Id". '#' is a delimiter, you can't
// use it as an identifier part. System processes UIDs as follows:
// a) "engine:path/to/file.ext" is loaded from file with 1 file - 1 resource relation;
// b) "#Id" is generated procedurally and is not associated with a file;
// c) "engine:path/to/file.ext#Id" is intended for loading from files that contain
//    multiple resources. Loader will use an "Id" part to select a subresource to load.

// TODO: can implement own refcounting and drop virtual table & destructor required by CRefCounted

namespace Resources
{

enum class EResourceState : U8
{
	NotLoaded,
	LoadingRequested,
	LoadingInProgress,
	Loaded,
	LoadingFailed,
	LoadingCancelled
};

class CResource final : public Data::CRefCounted
{
protected:

	CStrID             _UID;
	DEM::Core::PObject _Object;  // Actual object, such as a texture or a game object description
	PResourceCreator   _Creator; // For (re)creation of an actual resource object
	EResourceState     _State = EResourceState::NotLoaded;

public:

	CResource(CStrID UID);
	virtual ~CResource() override;

	template<class T> T* GetObject()
	{
		auto* pObj = GetObject();
		return (pObj && pObj->IsA<T>()) ? static_cast<T*>(pObj) : nullptr;
	}

	template<class T> T* ValidateObject()
	{
		auto* pObj = ValidateObject();
		return (pObj && pObj->IsA<T>()) ? static_cast<T*>(pObj) : nullptr;
	}

	DEM::Core::CObject* GetObject();
	DEM::Core::CObject* ValidateObject();
	void                Unload();

	//PJob ValidateObjectAsync(callback on finished); - doesn't create a job if already actual

	CStrID              GetUID() const { return _UID; }
	EResourceState      GetState() const { return _State; } //!!!must be thread-safe!
	bool                IsLoaded() const { return _State == EResourceState::Loaded; } //!!!must be thread-safe!
	IResourceCreator*   GetCreator() const { return _Creator.Get(); }
	void                SetCreator(IResourceCreator* pNewCreator);
};

template<typename T>
class CResourceRef
{
private:

	PResource _Resource;

public:

	using TResource = T;

	CResourceRef() = default;
	explicit CResourceRef(PResource Resource) : _Resource(std::move(Resource)) {}
	explicit CResourceRef(CStrID UID) : _Resource(UID ? n_new(CResource(UID)) : nullptr) {} // Unregistered, see ResolveResources

	explicit CResourceRef(Data::PParams Params)
	{
		if (!Params) return;
		_Resource = n_new(CResource(CStrID{}));
		_Resource->SetCreator(n_new(CInlineAssetCreator(std::move(Params))));
	}

	T*               GetObject() const { return _Resource ? _Resource->GetObject<T>() : nullptr; }
	T*               ValidateObject() const { return _Resource ? _Resource->ValidateObject<T>() : nullptr; }
	CStrID           GetUID() const { return _Resource ? _Resource->GetUID() : CStrID{}; }
	const PResource& GetResource() const { return _Resource; }

	// Only inline assets have no UID
	CInlineAssetCreator* GetInlineCreator() const
	{
		return (_Resource && !_Resource->GetUID()) ? static_cast<CInlineAssetCreator*>(_Resource->GetCreator()) : nullptr;
	}

	explicit operator bool() const noexcept { return _Resource.IsValidPtr(); }

	// By UID, so that an unregistered reference equals the resource it resolves to, e.g. in diffs. Inline assets are
	// equal when deserialized from the same params, e.g. a template and its unchanged instance.
	bool operator ==(const CResourceRef& Other) const noexcept
	{
		if (_Resource == Other._Resource) return true;
		if (const CStrID UID = GetUID()) return UID == Other.GetUID();
		const auto* pInline = GetInlineCreator();
		const auto* pOtherInline = Other.GetInlineCreator();
		return pInline && pOtherInline && pInline->GetParams() == pOtherInline->GetParams();
	}
};

// Attribute of a field of resource references, see ResolveResources
struct CPreload {};

}

namespace DEM::Serialization
{

template<typename T>
struct ParamsFormat<Resources::CResourceRef<T>>
{
	static inline void Serialize(Data::CData& Output, const Resources::CResourceRef<T>& Value)
	{
		if (const auto* pInline = Value.GetInlineCreator())
			Output = pInline->GetParams();
		else
			Output = Value.GetUID();
	}

	static inline void Deserialize(const Data::CData& Input, Resources::CResourceRef<T>& Value)
	{
		if (auto pStrID = Input.As<CStrID>())
			Value = Resources::CResourceRef<T>(*pStrID);
		else if (auto* pString = Input.As<std::string>())
			Value = Resources::CResourceRef<T>(CStrID(pString->c_str()));
		else if (auto* pParams = Input.As<Data::PParams>())
			Value = Resources::CResourceRef<T>(*pParams);
		else
			Value = {};
	}
};

}
