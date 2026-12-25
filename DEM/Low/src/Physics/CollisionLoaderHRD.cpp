#include "CollisionLoaderHRD.h"
#include <Physics/CollisionShape.h>
#include <Resources/ResourceManager.h>
#include <IO/Stream.h>
#include <Data/Buffer.h>
#include <Data/HRDParser.h>
#include <Data/Params.h>
#include <Data/DataArray.h>
#include <Math/SIMDMath.h>

namespace Resources
{

const DEM::Core::CRTTI& CCollisionLoaderHRD::GetResultType() const
{
	return DEM::Core::RTTIOf<Physics::CCollisionShape>;
}
//---------------------------------------------------------------------

// Can also load CDLODData resource and acceletare raycasting with minmax map
DEM::Core::PObject CCollisionLoaderHRD::CreateResource(CStrID UID)
{
	const char* pOutSubId;
	Data::PBuffer Buffer;
	{
		IO::PStream Stream = _ResMgr.CreateResourceStream(UID.CStr(), pOutSubId, IO::SAP_SEQUENTIAL);
		if (!Stream || !Stream->IsOpened()) return nullptr;
		Buffer = Stream->ReadAll();
	}
	if (!Buffer) return nullptr;

	Data::CParams Params;
	{
		Data::CHRDParser Parser;
		if (!Parser.ParseBuffer(static_cast<const char*>(Buffer->GetConstPtr()), Buffer->GetSize(), Params)) return nullptr;
	}

	const auto Type = Params.Get("Type"_sid, CStrID::Empty);
	const rtm::vector4f Offset = Math::ToSIMD(Params.Get("Offset"_sid, vector3::Zero));
	const rtm::vector4f Scaling = Math::ToSIMD(Params.Get("Scaling"_sid, vector3::One));
	if (Type == "Box"_sid)
		return Physics::CCollisionShape::CreateBox(Math::ToSIMD(Params.Get("Size"_sid, vector3::Zero)), Offset, Scaling);
	else if (Type == "Sphere"_sid)
		return Physics::CCollisionShape::CreateSphere(Params.Get("Radius"_sid, 0.f), Offset, Scaling);
	else if (Type == "CapsuleX"_sid)
		return Physics::CCollisionShape::CreateCapsuleX(Params.Get("Radius"_sid, 0.f), Params.Get("Height"_sid, 0.f), Offset, Scaling);
	else if (Type == "CapsuleY"_sid)
		return Physics::CCollisionShape::CreateCapsuleY(Params.Get("Radius"_sid, 0.f), Params.Get("Height"_sid, 0.f), Offset, Scaling);
	else if (Type == "CapsuleZ"_sid)
		return Physics::CCollisionShape::CreateCapsuleZ(Params.Get("Radius"_sid, 0.f), Params.Get("Height"_sid, 0.f), Offset, Scaling);
	else if (Type == "ConvexHull"_sid)
	{
		// TODO: optimize, e.g. save convex hull in a .msh or simple binary file! May support both binary and HRD arrays!
		Data::PDataArray VerticesData;
		if (!Params.TryGet(VerticesData, "Vertices"_sid)) return nullptr;

		const auto VertexCount = VerticesData->size();
		std::unique_ptr<vector3[]> Vertices(new vector3[VertexCount]);
		for (size_t i = 0; i < VertexCount; ++i)
			Vertices[i] = VerticesData->Get<vector3>(i);

		return Physics::CCollisionShape::CreateConvexHull(Vertices.get(), VertexCount, Offset, Scaling);
	}

	return nullptr;
}
//---------------------------------------------------------------------

}
