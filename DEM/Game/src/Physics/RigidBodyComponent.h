#pragma once
#include <Physics/RigidBody.h>
#include <Data/Metadata.h>

// Rigid body component runs a rigid body simulation on the entity,
// controlling its root transformation.

namespace DEM::Game
{

struct CRigidBodyComponent
{
	//???!!!DBG TMP!? or need?
	static constexpr bool Signals = true;

	Physics::PRigidBody RigidBody;

	// TODO: rel node path?
	// TODO: PhysicsMaterial - asset ID? Or enum?
	CStrID ShapeAssetID;
	CStrID CollisionGroupID;
	CStrID CollisionMaskID;
	float Mass = 1.f;
};

DEM_META_BEGIN(CRigidBodyComponent)
	DEM_FIELD(ShapeAssetID)
	DEM_FIELD(CollisionGroupID)
	DEM_FIELD(CollisionMaskID)
	DEM_FIELD(Mass)
DEM_META_END

}
