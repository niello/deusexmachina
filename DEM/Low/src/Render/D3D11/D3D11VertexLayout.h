#pragma once
#include <Render/VertexLayout.h>
#include <map>

// Direct3D11 implementation of the vertex layout class

struct ID3D11InputLayout;
struct D3D11_INPUT_ELEMENT_DESC;

namespace Render
{

class CD3D11VertexLayout: public CVertexLayout
{
	DEM_RTTI(Render::CVertexLayout);

protected:

	std::map<UPTR, ID3D11InputLayout*> ShaderSignatureToLayout;  // Actual layouts indexed by a shader input signature
	D3D11_INPUT_ELEMENT_DESC*		   pD3DDesc = nullptr;       // Is reused for each actual input layout creation
	char*							   pSemanticNames = nullptr;

	void InternalDestroy();

public:

	virtual ~CD3D11VertexLayout() { InternalDestroy(); }

	bool							Create(const CVertexComponent* pComponents, UPTR Count, D3D11_INPUT_ELEMENT_DESC* pD3DElementDesc);
	virtual void					Destroy() { InternalDestroy(); CVertexLayout::InternalDestroy(); }
	virtual bool					IsValid() const { return !!pD3DDesc; }

	bool							AddLayoutObject(UPTR ShaderInputSignatureID, ID3D11InputLayout* pD3DLayout);
	ID3D11InputLayout*				GetD3DInputLayout(UPTR ShaderInputSignatureID) const;
	const D3D11_INPUT_ELEMENT_DESC*	GetCachedD3DLayoutDesc() const { return pD3DDesc; }
};

typedef Ptr<CD3D11VertexLayout> PD3D11VertexLayout;

inline bool CD3D11VertexLayout::AddLayoutObject(UPTR ShaderInputSignatureID, ID3D11InputLayout* pD3DLayout)
{
	if (!pD3DLayout) FAIL; //???or destroy if found existing?
	auto It = ShaderSignatureToLayout.find(ShaderInputSignatureID);
	if (It == ShaderSignatureToLayout.cend()) ShaderSignatureToLayout.emplace(ShaderInputSignatureID, pD3DLayout);
	OK;
}
//---------------------------------------------------------------------

inline ID3D11InputLayout* CD3D11VertexLayout::GetD3DInputLayout(UPTR ShaderInputSignatureID) const
{
	auto It = ShaderSignatureToLayout.find(ShaderInputSignatureID);
	return (It == ShaderSignatureToLayout.cend()) ? nullptr : It->second;
}
//---------------------------------------------------------------------

}
