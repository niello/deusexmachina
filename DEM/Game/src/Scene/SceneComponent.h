#pragma once
#include <Scene/SceneNode.h>
#include <Math/TransformSRT.h>
#include <Game/ECS/ComponentStorage.h>
#include <Math/SIMDMath.h>
#include <Data/Metadata.h>

// Scene component contains a part of scene hierarchy, including a root node
// with transform and different possible scene node attributes.

DEM_META_BEGIN(quaternion)
	DEM_META_FLAGS(NoDiff)
	DEM_FIELD(x)
	DEM_FIELD(y)
	DEM_FIELD(z)
	DEM_FIELD(w)
DEM_META_END

namespace Math
{

DEM_META_BEGIN(CTransformSRT)
	DEM_FIELD(Scale, Name("S"))
	DEM_FIELD(Rotation, Name("R"))
	DEM_FIELD(Translation, Name("T"))
DEM_META_END

}

namespace DEM::Game
{

struct CSceneComponent
{
	// New scene nodes need to be attached to the scene.
	// Deleted entity scene nodes need to be detached from the scene.
	static constexpr bool Signals = true;

	Scene::PSceneNode RootNode;

	CStrID            AssetID;
	std::string       RootPath;

	CSceneComponent() : RootNode(n_new(Scene::CSceneNode())) {}

	// FIXME: can instead use RTM SIMD in metadata?!
	// Problem: rtm::quatf and rtm::vector4f are both __m128, so serializers can't tell them apart, and 16-byte vectors bloat binary data.
	Math::CTransformSRT GetLocalTransform() const { return Math::FromSIMD(RootNode->GetLocalTransform()); }
	void                SetLocalTransform(const Math::CTransformSRT& Value) { RootNode->SetLocalTransform(Math::ToSIMD(Value)); }
};

DEM_META_BEGIN(CSceneComponent)
	DEM_FIELD(AssetID)
	DEM_FIELD(RootPath)
	DEM_PROPERTY(Transform, GetLocalTransform, SetLocalTransform)
DEM_META_END

}
