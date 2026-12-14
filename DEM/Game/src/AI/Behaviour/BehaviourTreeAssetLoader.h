#pragma once
#include <Resources/DataAssetLoader.h>

// Loads a BehaviourTree asset from HRD

namespace Resources
{
using PBehaviourTreeAssetLoader = Ptr<class CBehaviourTreeAssetLoader>;

class CBehaviourTreeAssetLoader : public CDataAssetLoader
{
public:

	using CDataAssetLoader::CDataAssetLoader;

	virtual const DEM::Core::CRTTI& GetResultType() const override;
	virtual DEM::Core::PObject      CreateFromParams(const Data::CParams& Params) override;
};

}
