#pragma once
#include <Resources/DataAssetLoader.h>
#include <Resources/Resource.h>
#include <Data/Params.h>

// Creates an asset described with params inline in its owner instead of a separate file. Such assets have no UID
// and are not registered. Deserialization has no resource manager, so ResolveResources sets the loader later.

namespace Resources
{

class CInlineAssetCreator : public IResourceCreator
{
	DEM_RTTI(IResourceCreator);

private:

	Data::PParams    _Params;
	PDataAssetLoader _Loader;

public:

	explicit CInlineAssetCreator(Data::PParams Params) : _Params(std::move(Params)) {}

	const Data::PParams& GetParams() const { return _Params; }
	void                 SetLoader(PDataAssetLoader Loader) { _Loader = std::move(Loader); }

	virtual const DEM::Core::CRTTI& GetResultType() const override { n_assert_dbg(_Loader); return _Loader->GetResultType(); }
	virtual DEM::Core::PObject      CreateResource(CStrID /*UID*/) override { return _Loader ? _Loader->CreateFromParams(*_Params) : nullptr; }
};

inline PResource CreateInlineAsset(Data::PParams Params)
{
	if (!Params) return nullptr;
	PResource Resource = n_new(CResource(CStrID{}));
	Resource->SetCreator(n_new(CInlineAssetCreator(std::move(Params))));
	return Resource;
}
//---------------------------------------------------------------------

inline CInlineAssetCreator* FindInlineAssetCreator(const PResource& Resource)
{
	auto* pCreator = Resource ? Resource->GetCreator() : nullptr;
	return pCreator ? pCreator->As<CInlineAssetCreator>() : nullptr;
}
//---------------------------------------------------------------------

}
