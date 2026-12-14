#pragma once
#include <Resources/ResourceLoader.h>
#include <Resources/ResolveResources.h>
#include <IO/Stream.h>
#include <Data/Buffer.h>
#include <Data/HRDParser.h>
#include <Data/SerializeToParams.h>
#include <Data/FunctionTraits.h>

// A template for loading arbitrary C++ object as a DEM resource from HRD using metadata defined with DEM::Meta.
// Example of usage:
//
// class CAsset : public DEM::Core::CObject
// {
// public:
//
//     std::map<CStrID, size_t> Field1;
//     size_t                   Field2;
// };
//
// DEM_META_BEGIN(CAsset)
//     DEM_FIELD(Field1)
//     DEM_FIELD(Field2)
// DEM_META_END
//
// App.ResourceManager().RegisterDefaultCreator("hrd", &DEM::Core::RTTIOf<CAsset>, n_new(Resources::CDataAssetLoaderHRD<CAsset>(App.ResourceManager())));

namespace Resources
{
HAS_METHOD_WITH_SIGNATURE_TRAIT(OnPostLoad);

template<typename T>
class CDataAssetLoaderHRD : public Resources::CResourceLoader
{
public:

	static_assert(std::is_base_of_v<DEM::Core::CObject, T>, "Resource class must be derived from Core::CObject");

	explicit CDataAssetLoaderHRD(Resources::CResourceManager& ResourceManager) : CResourceLoader(ResourceManager) {}

	virtual const DEM::Core::CRTTI& GetResultType() const override { return DEM::Core::RTTIOf<T>; }

	virtual DEM::Core::PObject CreateResource(CStrID UID) override
	{
		// Load data stream contents to a buffer
		const char* pOutSubId;
		Data::PBuffer Buffer;
		{
			IO::PStream Stream = _ResMgr.CreateResourceStream(UID.CStr(), pOutSubId, IO::SAP_SEQUENTIAL);
			if (!Stream || !Stream->IsOpened()) return nullptr;
			Buffer = Stream->ReadAll();
		}
		if (!Buffer) return nullptr;

		// Read params from resource HRD
		Data::CParams Params;
		Data::CHRDParser Parser;
		if (!Parser.ParseBuffer(static_cast<const char*>(Buffer->GetConstPtr()), Buffer->GetSize(), Params)) return nullptr;

		return CreateFromParams(Params);
	}

	virtual DEM::Core::PObject CreateFromParams(const Data::CParams& Params) override
	{
		// Deserialize HRD to the C++ object using metadata
		Ptr<T> NewObject(n_new(T()));
		DEM::ParamsFormat::Deserialize(Params, *NewObject);
		ResolveResources(*NewObject, _ResMgr);

		// Do optional postprocessing
		if constexpr (has_method_with_signature_OnPostLoad_v<T, void()>)
			NewObject->OnPostLoad();
		else if constexpr (has_method_with_signature_OnPostLoad_v<T, void(Resources::CResourceManager&)>)
			NewObject->OnPostLoad(_ResMgr);
		else if constexpr (has_method_with_signature_OnPostLoad_v<T, void(const CDataAssetLoaderHRD<T>&)>)
			NewObject->OnPostLoad(*this);

		return NewObject;
	}
};

}
