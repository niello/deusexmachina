#include "D3D9GPUDriver.h"

#include <Render/D3D9/D3D9DriverFactory.h>
#include <Render/D3D9/D3D9DisplayDriver.h>
#include <Render/D3D9/D3D9VertexLayout.h>
#include <Render/D3D9/D3D9VertexBuffer.h>
#include <Render/D3D9/D3D9IndexBuffer.h>
#include <Render/D3D9/D3D9Texture.h>
#include <Render/D3D9/D3D9RenderTarget.h>
#include <Render/D3D9/D3D9DepthStencilBuffer.h>
#include <Render/D3D9/D3D9RenderState.h>
#include <Render/D3D9/D3D9Sampler.h>
#include <Render/D3D9/D3D9Shader.h>
#include <Render/D3D9/D3D9ConstantBuffer.h>
#include <Render/D3D9/SM30ShaderMetadata.h>
#include <Render/GPUFence.h>
#include <Render/RenderStateDesc.h>
#include <Render/SamplerDesc.h>
#include <Render/TextureData.h>
#include <Render/ImageUtils.h>
#include <Events/EventServer.h>
#include <IO/BinaryReader.h>
#include <System/Win32/OSWindowWin32.h>
#include <System/SystemEvents.h>
#include <Data/Buffer.h>
#ifdef DEM_STATS
#include <Core/CoreServer.h>
#include <Data/StringUtils.h>
#endif
#include <xmmintrin.h>
#include <emmintrin.h>

namespace Render
{

constexpr UPTR CB_Slot_Count = 4; // Pseudoregisters for CB binding
constexpr UPTR SM30_VS_Int4Count = 16;
constexpr UPTR SM30_VS_BoolCount = 16;
constexpr UPTR SM30_VS_SamplerCount = 4;
constexpr UPTR SM30_PS_Float4Count = 224;
constexpr UPTR SM30_PS_Int4Count = 16;
constexpr UPTR SM30_PS_BoolCount = 16;
constexpr UPTR SM30_PS_SamplerCount = 16;

CD3D9GPUDriver::CD3D9GPUDriver(CD3D9DriverFactory& DriverFactory)
	: _DriverFactory(&DriverFactory)
{
}
//---------------------------------------------------------------------

CD3D9GPUDriver::~CD3D9GPUDriver()
{
	Release();
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::Init(UPTR AdapterNumber, EGPUDriverType DriverType)
{
	if (!CGPUDriver::Init(AdapterNumber, DriverType)) FAIL;

	n_assert(AdapterID != Adapter_AutoSelect || Type != GPU_AutoSelect);
	n_assert(AdapterID == Adapter_AutoSelect || _DriverFactory->AdapterExists(AdapterID));

	Type = DriverType; // Cache requested value for further initialization
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::InitSwapChainRenderTarget(CD3D9SwapChain& SC)
{
	// Already initialized, can't reinitialize
	if (SC.BackBufferRT.IsValidPtr() && SC.BackBufferRT->IsValid()) FAIL;

	IDirect3DSurface9* pRTSurface = nullptr;
	if (SC.pSwapChain)
	{
		if (FAILED(SC.pSwapChain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &pRTSurface))) FAIL;
	}
	else
	{
		if (FAILED(pD3DDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &pRTSurface))) FAIL;
	}

	if (!SC.BackBufferRT.IsValidPtr()) SC.BackBufferRT = n_new(CD3D9RenderTarget);
	if (!SC.BackBufferRT->As<CD3D9RenderTarget>()->Create(pRTSurface, nullptr))
	{
		pRTSurface->Release();
		FAIL;
	}

	// Default swap chain may be automatically set as a render target
	if (!SC.pSwapChain)
	{
		IDirect3DSurface9* pCurrRTSurface = nullptr;
		if (SUCCEEDED(pD3DDevice->GetRenderTarget(0, &pCurrRTSurface)) && pCurrRTSurface == pRTSurface)
			CurrRT[0] = (CD3D9RenderTarget*)(SC.BackBufferRT.Get());
		if (pCurrRTSurface) pCurrRTSurface->Release();
	}

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::Reset(D3DPRESENT_PARAMETERS& D3DPresentParams, UPTR TargetSwapChainID)
{
	if (!pD3DDevice) FAIL;

	UNSUBSCRIBE_EVENT(OnPaint);

	//!!!unbind and release all resources!

	//for (int i = 0; i < VertexLayouts.GetCount() ; ++i)
	//{
	//	CVertexLayout* pVL = VertexLayouts.ValueAt(i).Get();
	//	if (pVL) pVL->Destroy();
	//}
	//VertexLayouts.Clear();

	for (UPTR i = 0; i < CurrRT.size() ; ++i)
		if (CurrRT[i].IsValidPtr())
		{
			CurrRT[i]->Destroy();
			CurrRT[i] = nullptr;
		}
	
	if (CurrDS.IsValidPtr())
	{
		CurrDS->Destroy();
		CurrDS = nullptr;
	}

	for (auto& SwapChain : SwapChains)
		SwapChain.Release();

	//!!!ReleaseQueries();

	//???call some Release() code instead? kill all except the device itself!
	EventSrv->FireEvent(CStrID("OnRenderDeviceLost"));

	HRESULT hr = pD3DDevice->TestCooperativeLevel();
	while (hr != S_OK && hr != D3DERR_DEVICENOTRESET)
	{
		// NB: In single-threaded app, engine will stuck here until device can be reset
		//???instead of Sleep() return and allow application to do frame & msg processing? then start from here again.
		Sys::Sleep(10);
		hr = pD3DDevice->TestCooperativeLevel();
	}

	// When we make fullscreen -> windowed transition, we must set implicit params
	// from swap chain 0, but params passed may belong to another swap chain that was
	// fullscreen. In that case we apply params passed later in CreateAdditionalSwapChain().
	D3DPRESENT_PARAMETERS SwapChainD3DPresentParams;
	D3DPRESENT_PARAMETERS* pD3DParams;
	if (TargetSwapChainID == 0) pD3DParams = &D3DPresentParams;
	else
	{
		if (!GetCurrD3DPresentParams(SwapChains[0], SwapChainD3DPresentParams)) FAIL;
		pD3DParams = &SwapChainD3DPresentParams;
	}

	hr = pD3DDevice->Reset(pD3DParams);
	if (FAILED(hr))
	{
		Sys::Log("Failed to reset Direct3D9 device object!\n");
		FAIL;
	}

	SetDefaultRenderState();
	SetDefaultSamplers();

	bool IsFullscreenNow = (D3DPresentParams.Windowed == FALSE);
	bool Failed = false;

	for (UPTR i = 0; i < SwapChains.size(); ++i)
	{
		CD3D9SwapChain& SC = SwapChains[i];

		if (!SC.IsValid()) continue;
		
		if (IsFullscreenNow)
		{
			// In a fullscreen mode only the fullscreen swap chain will be valid
			if (!SC.IsFullscreen()) continue;
			Sub_OnPaint = SC.TargetWindow->Subscribe<CD3D9GPUDriver>(CStrID("OnPaint"), this, &CD3D9GPUDriver::OnOSWindowPaint);
		}
		else
		{
			// Recreate additional swap chains. Skip implicit swap chain, index is always 0.
			if (i != 0)
			{
				if (TargetSwapChainID == i) pD3DParams = &D3DPresentParams;
				else
				{
					if (!GetCurrD3DPresentParams(SC, SwapChainD3DPresentParams))
					{
						n_assert_dbg(false);
						DestroySwapChain(i);
						Failed = true;
						continue;
					}
					pD3DParams = &SwapChainD3DPresentParams;
				}

				if (FAILED(pD3DDevice->CreateAdditionalSwapChain(pD3DParams, &SC.pSwapChain)))
				{
					n_assert_dbg(false);
					DestroySwapChain(i);
					Failed = true;
					continue;
				}
			}
		}

		n_assert(InitSwapChainRenderTarget(SC));

		SC.Sub_OnToggleFullscreen = SC.TargetWindow->Subscribe<CD3D9GPUDriver>(CStrID("OnToggleFullscreen"), this, &CD3D9GPUDriver::OnOSWindowToggleFullscreen);
		SC.Sub_OnClosing = SC.TargetWindow->Subscribe<CD3D9GPUDriver>(CStrID("OnClosing"), this, &CD3D9GPUDriver::OnOSWindowClosing);

		if (IsFullscreenNow) break;
	}

	EventSrv->FireEvent(CStrID("OnRenderDeviceReset"));

	IsInsideFrame = false;

	//???!!!resize DS!? (if auto-resize enabled or DS is attached to an SC)

	if (Failed)
	{
		// Partially failed, can handle specifically
		FAIL;
	}

	OK;
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::Release()
{
	if (!pD3DDevice) return;

	UNSUBSCRIBE_EVENT(OnPaint);

	//!!!UnbindD3D9Resources();
	//!!!can call the same event as on lost device!

	pD3DDevice->SetVertexDeclaration(nullptr);
	pD3DDevice->SetIndices(nullptr);
	pD3DDevice->SetVertexShader(nullptr);
	pD3DDevice->SetPixelShader(nullptr);
	pD3DDevice->SetDepthStencilSurface(nullptr);

	for (int i = 0; i < SM30_PS_SamplerCount; ++i)
		pD3DDevice->SetTexture(i, nullptr);

	pD3DDevice->SetTexture(D3DVERTEXTEXTURESAMPLER0, nullptr);
	pD3DDevice->SetTexture(D3DVERTEXTEXTURESAMPLER1, nullptr);
	pD3DDevice->SetTexture(D3DVERTEXTEXTURESAMPLER2, nullptr);
	pD3DDevice->SetTexture(D3DVERTEXTEXTURESAMPLER3, nullptr);

	for (DWORD i = 0; i < D3DCaps.MaxStreams; ++i)
		pD3DDevice->SetStreamSource(i, nullptr, 0, 0);

	for (DWORD i = 0; i < D3DCaps.NumSimultaneousRTs; ++i)
		pD3DDevice->SetRenderTarget(i, nullptr);

	for (auto& SwapChain : SwapChains)
		if (SwapChain.IsValid()) SwapChain.Destroy();
	SwapChains.clear();

	SAFE_FREE_ALIGNED(pCurrShaderConsts);
	pCurrVSFloat4 = nullptr;
	pCurrVSInt4 = nullptr;
	pCurrVSBool = nullptr;
	pCurrPSFloat4 = nullptr;
	pCurrPSInt4 = nullptr;
	pCurrPSBool = nullptr;

	CurrCB.SetSize(0);
	CurrSS.SetSize(0);
	CurrTex.SetSize(0);
	CurrVB.SetSize(0);
	CurrRT.SetSize(0);
	VertexLayouts.clear();
	RenderStates.clear();
	Samplers.clear();

	DefaultRenderState = nullptr;
	DefaultSampler = nullptr;
	CurrVL = nullptr;
	CurrIB = nullptr;
	CurrDS = nullptr;
	CurrRS = nullptr;

	TmpConstantBuffers.clear();
	pPendingCBHead = nullptr;
	TmpCBPool.Clear();

	//!!!ReleaseQueries();

	pD3DDevice->Release();
	pD3DDevice = nullptr;

	IsInsideFrame = false;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::FindNextShaderConstRegion(UPTR BufStart, UPTR BufEnd, UPTR CurrConst, UPTR ApplyFlag,
											   UPTR& FoundRangeStart, UPTR& FoundRangeEnd, CCBRec*& pFoundRec)
{
	FoundRangeStart = UINTPTR_MAX;

	for (UPTR i = BufStart; i < BufEnd; ++i)
	{
		CCBRec& Rec = CurrCB[i];
		if (Rec.ApplyFlags.IsNot(ApplyFlag)) continue;
		n_assert_dbg(Rec.CB.IsValidPtr());

		auto pMeta = Rec.CB->GetMetadata();

		UPTR j;
		const CSM30ConstantBufferParam::CRanges* pRanges;
		switch (ApplyFlag)
		{
			case CB_ApplyFloat4:	pRanges = &pMeta->Float4; break;
			case CB_ApplyInt4:		pRanges = &pMeta->Int4; break;
			case CB_ApplyBool:		pRanges = &pMeta->Bool; break;
			default:				FAIL;
		};

		for (j = Rec.NextRange; j < pRanges->size(); ++j)
		{
			auto& Range = pRanges->operator[](j);
			UPTR RangeStart = Range.first;
			UPTR RangeEnd = RangeStart + Range.second;
			if (RangeEnd > CurrConst)
			{
				Rec.NextRange = j;

				if (RangeStart < CurrConst)
				{
					// Skip already updated registers
					Rec.CurrRangeOffset += CurrConst - RangeStart;
					RangeStart = CurrConst;
				}

				if (RangeStart < FoundRangeStart)
				{
					FoundRangeStart = RangeStart;
					FoundRangeEnd = RangeEnd;
					pFoundRec = &Rec;
				}
						
				break;
			}
			else Rec.CurrRangeOffset += Range.second;
		}

		if (j >= pRanges->size()) Rec.ApplyFlags.Clear(ApplyFlag);

		if (FoundRangeStart == CurrConst) OK;
	}

	return FoundRangeStart != UINTPTR_MAX;
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::ApplyShaderConstChanges()
{
	///////////////////////////////////////////////////////////////////
	// VS Float4

	// Initialize supplementary fields
	for (UPTR i = 0; i < CB_Slot_Count; ++i)
	{
		CCBRec& Rec = CurrCB[i];
		if (Rec.ApplyFlags.Is(CB_ApplyFloat4))
		{
			Rec.NextRange = 0;
			Rec.CurrRangeOffset = 0;
		}
	}

	UPTR CurrConst = 0;
	UPTR CommitListSize = 0;
	UPTR CommitListEnd = 0;

	const UPTR MaxVSFloatConsts = D3DCaps.MaxVertexShaderConst;
	while (CurrConst < MaxVSFloatConsts)
	{
		// Find next range of constants in active buffers
		UPTR FoundRangeStart;
		UPTR FoundRangeEnd;
		CCBRec* pFoundRec;
		if (!FindNextShaderConstRegion(0, CB_Slot_Count, CurrConst, CB_ApplyFloat4, FoundRangeStart, FoundRangeEnd, pFoundRec)) break;
		n_assert_dbg(FoundRangeEnd <= MaxVSFloatConsts);

		const float* pBufferRangeData = pFoundRec->CB->GetFloat4Data() + (pFoundRec->CurrRangeOffset * 4);

		// Scan range found and commit changes
		for (CurrConst = FoundRangeStart; CurrConst < FoundRangeEnd; ++CurrConst)
		{
			if (CurrConst > CommitListEnd && CommitListSize)
			{
				// Commit pending list
				UPTR CommitListStart = CommitListEnd - CommitListSize;
				pD3DDevice->SetVertexShaderConstantF(CommitListStart, pCurrVSFloat4 + (CommitListStart * 4), CommitListSize);
				CommitListSize = 0;
			}

			float* pCurrValue = pCurrVSFloat4 + (CurrConst * 4);
			const float* pBufferValue = pBufferRangeData + ((CurrConst - FoundRangeStart) * 4);
			n_assert_dbg(Math::IsAligned<16>(pCurrValue) && Math::IsAligned<16>(pBufferValue));			
			__m128 BufferValue = _mm_load_ps(pBufferValue);
			if (_mm_movemask_ps(_mm_cmpneq_ps(_mm_load_ps(pCurrValue), BufferValue)))
			{
				// Update changed value and add it to a commit list
				_mm_store_ps(pCurrValue, BufferValue);
				if (CommitListSize)
				{
					++CommitListEnd;
					++CommitListSize;
				}
				else
				{
					CommitListEnd = CurrConst + 1;
					CommitListSize = 1;
				}
			}
		}

		++pFoundRec->NextRange;
		pFoundRec->CurrRangeOffset += (FoundRangeEnd - FoundRangeStart);
	}

	if (CommitListSize)
	{
		// Commit the last pending list
		UPTR CommitListStart = CommitListEnd - CommitListSize;
		pD3DDevice->SetVertexShaderConstantF(CommitListStart, pCurrVSFloat4 + (CommitListStart * 4), CommitListSize);
	}

	///////////////////////////////////////////////////////////////////
	// VS Int4

	// Initialize supplementary fields
	for (UPTR i = 0; i < CB_Slot_Count; ++i)
	{
		CCBRec& Rec = CurrCB[i];
		if (Rec.ApplyFlags.Is(CB_ApplyInt4))
		{
			Rec.NextRange = 0;
			Rec.CurrRangeOffset = 0;
		}
	}

	CurrConst = 0;
	CommitListSize = 0;
	CommitListEnd = 0;

	while (CurrConst < SM30_VS_Int4Count)
	{
		// Find next range of constants in active buffers
		UPTR FoundRangeStart;
		UPTR FoundRangeEnd;
		CCBRec* pFoundRec;
		if (!FindNextShaderConstRegion(0, CB_Slot_Count, CurrConst, CB_ApplyInt4, FoundRangeStart, FoundRangeEnd, pFoundRec)) break;
		n_assert_dbg(FoundRangeEnd <= SM30_VS_Int4Count);

		const int* pBufferRangeData = pFoundRec->CB->GetInt4Data() + (pFoundRec->CurrRangeOffset * 4);

		// Scan range found and commit changes
		for (CurrConst = FoundRangeStart; CurrConst < FoundRangeEnd; ++CurrConst)
		{
			if (CurrConst > CommitListEnd && CommitListSize)
			{
				// Commit pending list
				UPTR CommitListStart = CommitListEnd - CommitListSize;
				pD3DDevice->SetVertexShaderConstantI(CommitListStart, pCurrVSInt4 + (CommitListStart * 4), CommitListSize);
				CommitListSize = 0;
			}

			__m128i* pCurrValue = (__m128i*)(pCurrVSInt4 + (CurrConst * 4));
			const __m128i* pBufferValue = (const __m128i*)(pBufferRangeData + ((CurrConst - FoundRangeStart) * 4));
			n_assert_dbg(Math::IsAligned<16>(pCurrValue) && Math::IsAligned<16>(pBufferValue));			
			__m128i BufferValue = _mm_load_si128(pBufferValue);
			if (_mm_movemask_epi8(_mm_cmpeq_epi32(_mm_load_si128(pCurrValue), BufferValue)))
			{
				// Update changed value and add it to a commit list
				_mm_store_si128(pCurrValue, BufferValue);
				if (CommitListSize)
				{
					++CommitListEnd;
					++CommitListSize;
				}
				else
				{
					CommitListEnd = CurrConst + 1;
					CommitListSize = 1;
				}
			}
		}

		++pFoundRec->NextRange;
		pFoundRec->CurrRangeOffset += (FoundRangeEnd - FoundRangeStart);
	}

	if (CommitListSize)
	{
		// Commit the last pending list
		UPTR CommitListStart = CommitListEnd - CommitListSize;
		pD3DDevice->SetVertexShaderConstantI(CommitListStart, pCurrVSInt4 + (CommitListStart * 4), CommitListSize);
	}

	///////////////////////////////////////////////////////////////////
	// VS Bool

	// Initialize supplementary fields
	for (UPTR i = 0; i < CB_Slot_Count; ++i)
	{
		CCBRec& Rec = CurrCB[i];
		if (Rec.ApplyFlags.Is(CB_ApplyBool))
		{
			Rec.NextRange = 0;
			Rec.CurrRangeOffset = 0;
		}
	}

	CurrConst = 0;
	CommitListSize = 0;
	CommitListEnd = 0;

	while (CurrConst < SM30_VS_BoolCount)
	{
		// Find next range of constants in active buffers
		UPTR FoundRangeStart;
		UPTR FoundRangeEnd;
		CCBRec* pFoundRec;
		if (!FindNextShaderConstRegion(0, CB_Slot_Count, CurrConst, CB_ApplyBool, FoundRangeStart, FoundRangeEnd, pFoundRec)) break;
		n_assert_dbg(FoundRangeEnd <= SM30_VS_BoolCount);

		const BOOL* pBufferRangeData = pFoundRec->CB->GetBoolData() + pFoundRec->CurrRangeOffset;

		// Scan range found and commit changes
		for (CurrConst = FoundRangeStart; CurrConst < FoundRangeEnd; ++CurrConst)
		{
			if (CurrConst > CommitListEnd && CommitListSize)
			{
				// Commit pending list
				UPTR CommitListStart = CommitListEnd - CommitListSize;
				pD3DDevice->SetVertexShaderConstantB(CommitListStart, pCurrVSBool + CommitListStart, CommitListSize);
				CommitListSize = 0;
			}

			BOOL* pCurrValue = pCurrVSBool + CurrConst;
			BOOL BufferValue = *(pBufferRangeData + (CurrConst - FoundRangeStart));
			if (*pCurrValue != BufferValue)
			{
				// Update changed value and add it to a commit list
				*pCurrValue = BufferValue;
				if (CommitListSize)
				{
					++CommitListEnd;
					++CommitListSize;
				}
				else
				{
					CommitListEnd = CurrConst + 1;
					CommitListSize = 1;
				}
			}
		}

		++pFoundRec->NextRange;
		pFoundRec->CurrRangeOffset += (FoundRangeEnd - FoundRangeStart);
	}

	if (CommitListSize)
	{
		// Commit the last pending list
		UPTR CommitListStart = CommitListEnd - CommitListSize;
		pD3DDevice->SetVertexShaderConstantB(CommitListStart, pCurrVSBool + CommitListStart, CommitListSize);
	}

	///////////////////////////////////////////////////////////////////
	// PS Float4

	// Initialize supplementary fields
	for (UPTR i = CB_Slot_Count; i < 2 * CB_Slot_Count; ++i)
	{
		CCBRec& Rec = CurrCB[i];
		if (Rec.ApplyFlags.Is(CB_ApplyFloat4))
		{
			Rec.NextRange = 0;
			Rec.CurrRangeOffset = 0;
		}
	}

	CurrConst = 0;
	CommitListSize = 0;
	CommitListEnd = 0;

	while (CurrConst < SM30_PS_Float4Count)
	{
		// Find next range of constants in active buffers
		UPTR FoundRangeStart;
		UPTR FoundRangeEnd;
		CCBRec* pFoundRec;
		if (!FindNextShaderConstRegion(CB_Slot_Count, 2 * CB_Slot_Count, CurrConst, CB_ApplyFloat4, FoundRangeStart, FoundRangeEnd, pFoundRec)) break;
		n_assert_dbg(FoundRangeEnd <= SM30_PS_Float4Count);

		const float* pBufferRangeData = pFoundRec->CB->GetFloat4Data() + (pFoundRec->CurrRangeOffset * 4);

		// Scan range found and commit changes
		for (CurrConst = FoundRangeStart; CurrConst < FoundRangeEnd; ++CurrConst)
		{
			if (CurrConst > CommitListEnd && CommitListSize)
			{
				// Commit pending list
				UPTR CommitListStart = CommitListEnd - CommitListSize;
				pD3DDevice->SetPixelShaderConstantF(CommitListStart, pCurrPSFloat4 + (CommitListStart * 4), CommitListSize);
				CommitListSize = 0;
			}

			float* pCurrValue = pCurrPSFloat4 + (CurrConst * 4);
			const float* pBufferValue = pBufferRangeData + ((CurrConst - FoundRangeStart) * 4);
			n_assert_dbg(Math::IsAligned<16>(pCurrValue) && Math::IsAligned<16>(pBufferValue));			
			__m128 BufferValue = _mm_load_ps(pBufferValue);
			if (_mm_movemask_ps(_mm_cmpneq_ps(_mm_load_ps(pCurrValue), BufferValue)))
			{
				// Update changed value and add it to a commit list
				_mm_store_ps(pCurrValue, BufferValue);
				if (CommitListSize)
				{
					++CommitListEnd;
					++CommitListSize;
				}
				else
				{
					CommitListEnd = CurrConst + 1;
					CommitListSize = 1;
				}
			}
		}

		++pFoundRec->NextRange;
		pFoundRec->CurrRangeOffset += (FoundRangeEnd - FoundRangeStart);
	}

	if (CommitListSize)
	{
		// Commit the last pending list
		UPTR CommitListStart = CommitListEnd - CommitListSize;
		pD3DDevice->SetPixelShaderConstantF(CommitListStart, pCurrPSFloat4 + (CommitListStart * 4), CommitListSize);
	}

	///////////////////////////////////////////////////////////////////
	// PS Int4

	// Initialize supplementary fields
	for (UPTR i = CB_Slot_Count; i < 2 * CB_Slot_Count; ++i)
	{
		CCBRec& Rec = CurrCB[i];
		if (Rec.ApplyFlags.Is(CB_ApplyInt4))
		{
			Rec.NextRange = 0;
			Rec.CurrRangeOffset = 0;
		}
	}

	CurrConst = 0;
	CommitListSize = 0;
	CommitListEnd = 0;

	while (CurrConst < SM30_PS_Int4Count)
	{
		// Find next range of constants in active buffers
		UPTR FoundRangeStart;
		UPTR FoundRangeEnd;
		CCBRec* pFoundRec;
		if (!FindNextShaderConstRegion(CB_Slot_Count, 2 * CB_Slot_Count, CurrConst, CB_ApplyInt4, FoundRangeStart, FoundRangeEnd, pFoundRec)) break;
		n_assert_dbg(FoundRangeEnd <= SM30_PS_Int4Count);

		const int* pBufferRangeData = pFoundRec->CB->GetInt4Data() + (pFoundRec->CurrRangeOffset * 4);

		// Scan range found and commit changes
		for (CurrConst = FoundRangeStart; CurrConst < FoundRangeEnd; ++CurrConst)
		{
			if (CurrConst > CommitListEnd && CommitListSize)
			{
				// Commit pending list
				UPTR CommitListStart = CommitListEnd - CommitListSize;
				pD3DDevice->SetPixelShaderConstantI(CommitListStart, pCurrPSInt4 + (CommitListStart * 4), CommitListSize);
				CommitListSize = 0;
			}

			__m128i* pCurrValue = (__m128i*)(pCurrPSInt4 + (CurrConst * 4));
			const __m128i* pBufferValue = (const __m128i*)(pBufferRangeData + ((CurrConst - FoundRangeStart) * 4));
			n_assert_dbg(Math::IsAligned<16>(pCurrValue) && Math::IsAligned<16>(pBufferValue));			
			__m128i BufferValue = _mm_load_si128(pBufferValue);
			if (_mm_movemask_epi8(_mm_cmpeq_epi32(_mm_load_si128(pCurrValue), BufferValue)))
			{
				// Update changed value and add it to a commit list
				_mm_store_si128(pCurrValue, BufferValue);
				if (CommitListSize)
				{
					++CommitListEnd;
					++CommitListSize;
				}
				else
				{
					CommitListEnd = CurrConst + 1;
					CommitListSize = 1;
				}
			}
		}

		++pFoundRec->NextRange;
		pFoundRec->CurrRangeOffset += (FoundRangeEnd - FoundRangeStart);
	}

	if (CommitListSize)
	{
		// Commit the last pending list
		UPTR CommitListStart = CommitListEnd - CommitListSize;
		pD3DDevice->SetPixelShaderConstantI(CommitListStart, pCurrPSInt4 + (CommitListStart * 4), CommitListSize);
	}

	///////////////////////////////////////////////////////////////////
	// PS Bool

	// Initialize supplementary fields
	for (UPTR i = CB_Slot_Count; i < 2 * CB_Slot_Count; ++i)
	{
		CCBRec& Rec = CurrCB[i];
		if (Rec.ApplyFlags.Is(CB_ApplyBool))
		{
			Rec.NextRange = 0;
			Rec.CurrRangeOffset = 0;
		}
	}

	CurrConst = 0;
	CommitListSize = 0;
	CommitListEnd = 0;

	while (CurrConst < SM30_PS_BoolCount)
	{
		// Find next range of constants in active buffers
		UPTR FoundRangeStart;
		UPTR FoundRangeEnd;
		CCBRec* pFoundRec;
		if (!FindNextShaderConstRegion(CB_Slot_Count, 2 * CB_Slot_Count, CurrConst, CB_ApplyBool, FoundRangeStart, FoundRangeEnd, pFoundRec)) break;
		n_assert_dbg(FoundRangeEnd <= SM30_PS_BoolCount);

		const BOOL* pBufferRangeData = pFoundRec->CB->GetBoolData() + pFoundRec->CurrRangeOffset;

		// Scan range found and commit changes
		for (CurrConst = FoundRangeStart; CurrConst < FoundRangeEnd; ++CurrConst)
		{
			if (CurrConst > CommitListEnd && CommitListSize)
			{
				// Commit pending list
				UPTR CommitListStart = CommitListEnd - CommitListSize;
				pD3DDevice->SetPixelShaderConstantB(CommitListStart, pCurrPSBool + CommitListStart, CommitListSize);
				CommitListSize = 0;
			}

			BOOL* pCurrValue = pCurrPSBool + CurrConst;
			BOOL BufferValue = *(pBufferRangeData + (CurrConst - FoundRangeStart));
			if (*pCurrValue != BufferValue)
			{
				// Update changed value and add it to a commit list
				*pCurrValue = BufferValue;
				if (CommitListSize)
				{
					++CommitListEnd;
					++CommitListSize;
				}
				else
				{
					CommitListEnd = CurrConst + 1;
					CommitListSize = 1;
				}
			}
		}

		++pFoundRec->NextRange;
		pFoundRec->CurrRangeOffset += (FoundRangeEnd - FoundRangeStart);
	}

	if (CommitListSize)
	{
		// Commit the last pending list
		UPTR CommitListStart = CommitListEnd - CommitListSize;
		pD3DDevice->SetPixelShaderConstantB(CommitListStart, pCurrPSBool + CommitListStart, CommitListSize);
	}
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::CheckCaps(ECaps Cap) const
{
	n_assert(pD3DDevice);

	switch (Cap)
	{
		case Caps_VSTexFiltering_Linear:
			return (D3DCaps.VertexTextureFilterCaps & D3DPTFILTERCAPS_MINFLINEAR) && (D3DCaps.VertexTextureFilterCaps & D3DPTFILTERCAPS_MAGFLINEAR);
		case Caps_VSTex_R16:
		{
			// return SUCCEEDED(...) returns false for some reason
			HRESULT hr = SUCCEEDED(_DriverFactory->GetDirect3D9()->CheckDeviceFormat(	AdapterID,
																						GetD3DDriverType(Type),
																						D3DFMT_UNKNOWN, //D3DPresentParams.BackBufferFormat,
																						D3DUSAGE_QUERY_VERTEXTEXTURE,
																						D3DRTYPE_TEXTURE,
																						D3DFMT_L16));
			return SUCCEEDED(hr);
		}
		case Caps_ReadDepthAsTexture:
			return SUCCEEDED(_DriverFactory->GetDirect3D9()->CheckDeviceFormat(	AdapterID,
																				GetD3DDriverType(Type),
																				D3DFMT_UNKNOWN, //D3DPresentParams.BackBufferFormat,
																				D3DUSAGE_DEPTHSTENCIL,
																				D3DRTYPE_SURFACE,
																				(D3DFORMAT)MAKEFOURCC('I','N','T','Z')));
		default: FAIL;
	}
}
//---------------------------------------------------------------------

UPTR CD3D9GPUDriver::GetMaxVertexStreams() const
{
	n_assert(pD3DDevice);
	return (UPTR)D3DCaps.MaxStreams;
}
//---------------------------------------------------------------------

UPTR CD3D9GPUDriver::GetMaxTextureSize(ETextureType Type) const
{
	n_assert(pD3DDevice);
	switch (Type)
	{
		case Texture_1D: return (UPTR)D3DCaps.MaxTextureWidth;
		case Texture_3D: return (UPTR)D3DCaps.MaxVolumeExtent;
		default: return std::min((UPTR)D3DCaps.MaxTextureWidth, (UPTR)D3DCaps.MaxTextureHeight);
	}
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::FillD3DPresentParams(const CRenderTargetDesc& BackBufferDesc, const CSwapChainDesc& SwapChainDesc, HWND hWnd,
										  D3DPRESENT_PARAMETERS& D3DPresentParams) const
{
	D3DPresentParams.Flags = 0;

	UPTR BackBufferCount = SwapChainDesc.BackBufferCount ? SwapChainDesc.BackBufferCount : 1;

	switch (SwapChainDesc.SwapMode)
	{
		case SwapMode_CopyPersist:	D3DPresentParams.SwapEffect = BackBufferCount > 1 ? D3DSWAPEFFECT_FLIP : D3DSWAPEFFECT_COPY; break;
		//case SwapMode_FlipPersist:	// D3DSWAPEFFECT_FLIPEX, but it is available only in D3D9Ex
		case SwapMode_CopyDiscard:
		default:					D3DPresentParams.SwapEffect = D3DSWAPEFFECT_DISCARD; break; // Allows runtime to select the best
	}

	if (D3DPresentParams.SwapEffect == D3DSWAPEFFECT_DISCARD)
	{
		// NB: It is recommended to use non-MSAA swap chain, render to MSAA RT and then resolve it to the back buffer
		GetD3DMSAAParams(BackBufferDesc.MSAAQuality, CD3D9DriverFactory::PixelFormatToD3DFormat(BackBufferDesc.Format),
						 D3DPresentParams.MultiSampleType, D3DPresentParams.MultiSampleQuality);
	}
	else
	{
		// MSAA not supported for swap effects other than D3DSWAPEFFECT_DISCARD
		D3DPresentParams.MultiSampleType = D3DMULTISAMPLE_NONE;
		D3DPresentParams.MultiSampleQuality = 0;
	}

	D3DPresentParams.hDeviceWindow = hWnd;
	D3DPresentParams.BackBufferCount = BackBufferCount; //!!!N3 always sets 1 in windowed mode! why?
	D3DPresentParams.EnableAutoDepthStencil = FALSE;
	D3DPresentParams.AutoDepthStencilFormat = D3DFMT_UNKNOWN;

	// D3DPRESENT_INTERVAL_ONE - as _DEFAULT, but improves VSync quality at a little cost of processing time (uses another timer)
	D3DPresentParams.PresentationInterval = SwapChainDesc.Flags.Is(SwapChain_VSync) ? D3DPRESENT_INTERVAL_DEFAULT : D3DPRESENT_INTERVAL_IMMEDIATE;
	D3DPresentParams.FullScreen_RefreshRateInHz = D3DPRESENT_RATE_DEFAULT;

#if !defined(_DEBUG) && (!defined(DEM_RENDER_DEBUG) || DEM_RENDER_DEBUG == 0)
	D3DPresentParams.Flags |= D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL;
#endif

#if defined(_DEBUG) && DEM_RENDER_DEBUG
	D3DPresentParams.Flags |= D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
#endif
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::GetCurrD3DPresentParams(const CD3D9SwapChain& SC, D3DPRESENT_PARAMETERS& D3DPresentParams) const
{
	auto pWndWin32 = static_cast<DEM::Sys::COSWindowWin32*>(SC.TargetWindow.Get());
	FillD3DPresentParams(SC.BackBufferRT->GetDesc(), SC.Desc, pWndWin32->GetHWND(), D3DPresentParams);

	if (SC.IsFullscreen())
	{
		//!!!Can also request pDevice / pSC ->GetDisplayMode D3D9 method!
		CDisplayMode Mode;
		if (!SC.TargetDisplay->GetCurrentDisplayMode(Mode)) FAIL;
		D3DPresentParams.Windowed = FALSE;
		D3DPresentParams.BackBufferWidth = Mode.Width;
		D3DPresentParams.BackBufferHeight = Mode.Height;
		D3DPresentParams.BackBufferFormat = CD3D9DriverFactory::PixelFormatToD3DFormat(Mode.PixelFormat);
		//D3DPresentParams.FullScreen_RefreshRateInHz = Mode.RefreshRate.GetIntRounded();
	}
	else
	{
		const CRenderTargetDesc& BBDesc = SC.BackBufferRT->GetDesc();
		D3DPresentParams.Windowed = TRUE;
		D3DPresentParams.BackBufferWidth = BBDesc.Width;
		D3DPresentParams.BackBufferHeight = BBDesc.Height;
		D3DPresentParams.BackBufferFormat = D3DFMT_UNKNOWN; // Uses current desktop mode
	}

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::CreateD3DDevice(UPTR CurrAdapterID, EGPUDriverType CurrDriverType, D3DPRESENT_PARAMETERS D3DPresentParams)
{
	IDirect3D9* pD3D9 = _DriverFactory->GetDirect3D9();

	D3DDEVTYPE D3DDriverType = GetD3DDriverType(CurrDriverType);

	memset(&D3DCaps, 0, sizeof(D3DCaps));
	n_verify(SUCCEEDED(pD3D9->GetDeviceCaps((UINT)CurrAdapterID, D3DDriverType, &D3DCaps)));

	if (D3DCaps.VertexShaderVersion < D3DVS_VERSION(3, 0) || D3DCaps.PixelShaderVersion < D3DPS_VERSION(3, 0))
	{
		Sys::Log("CD3D9GPUDriver::CreateD3DDevice() > graphics device doesn't support shader model 3.0\n");
		FAIL;
	}

#if DEM_RENDER_DEBUG
	DWORD BhvFlags = D3DCREATE_FPU_PRESERVE | D3DCREATE_SOFTWARE_VERTEXPROCESSING;
#else
	DWORD BhvFlags = D3DCREATE_PUREDEVICE | D3DCREATE_HARDWARE_VERTEXPROCESSING;
#endif

	// NB: May fail if can't create requested number of backbuffers.
	// hDeviceWindow must be top-level for a fillscreen mode, and we
	// never go fullscreen from child windows.
	HRESULT hr = pD3D9->CreateDevice(CurrAdapterID,
									D3DDriverType,
									D3DPresentParams.hDeviceWindow,
									BhvFlags,
									&D3DPresentParams,
									&pD3DDevice);

	if (FAILED(hr))
	{
		Sys::Log("Failed to create Direct3D9 device object, hr = 0x{:x}!\n"_format(hr));
		FAIL;
	}

	FeatureLevel = GPU_Level_D3D9_3;

	CurrRT.SetSize(D3DCaps.NumSimultaneousRTs);
	CurrCB.SetSize(2 * CB_Slot_Count);
	CurrSS.SetSize(SM30_PS_SamplerCount + SM30_VS_SamplerCount);
	CurrTex.SetSize(SM30_PS_SamplerCount + SM30_VS_SamplerCount);

	CurrVB.SetSize(D3DCaps.MaxStreams);
	for (DWORD i = 0; i < D3DCaps.MaxStreams; ++i)
	{
		CVBRec& VBRec = CurrVB[i];
		VBRec.Offset = 0;
		VBRec.Frequency = 1;
	}

	UPTR ConstsSizeTotal =
		(D3DCaps.MaxVertexShaderConst + SM30_PS_Float4Count) * sizeof(float) * 4 +
		(SM30_VS_Int4Count + SM30_PS_Int4Count) * sizeof(int) * 4 +
		(SM30_VS_BoolCount + SM30_PS_BoolCount) * sizeof(BOOL);
	pCurrShaderConsts = (char*)n_malloc_aligned(ConstsSizeTotal, 16);
	n_assert(pCurrShaderConsts);
	memset(pCurrShaderConsts, 0, ConstsSizeTotal);
	char* pCurrOffsetPtr = pCurrShaderConsts;
	pCurrVSFloat4 = (float*)pCurrOffsetPtr;
	pCurrOffsetPtr += D3DCaps.MaxVertexShaderConst * sizeof(float) * 4;
	pCurrVSInt4 = (int*)pCurrOffsetPtr;
	pCurrOffsetPtr += SM30_VS_Int4Count * sizeof(int) * 4;
	pCurrVSBool = (BOOL*)pCurrOffsetPtr;
	pCurrOffsetPtr += SM30_VS_BoolCount * sizeof(BOOL) * 4;
	pCurrPSFloat4 = (float*)pCurrOffsetPtr;
	pCurrOffsetPtr += SM30_PS_Float4Count * sizeof(float) * 4;
	pCurrPSInt4 = (int*)pCurrOffsetPtr;
	pCurrOffsetPtr += SM30_PS_Int4Count * sizeof(int) * 4;
	pCurrPSBool = (BOOL*)pCurrOffsetPtr;

	OK;
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::SetDefaultRenderState()
{
	// Current state of just created device is a default state. Setting it as current,
	// we avoid resetting default render states when this->SetRenderState() is called.
	// Default values are described in D3DRENDERSTATETYPE docs at
	// https://msdn.microsoft.com/en-us/library/windows/desktop/bb172599(v=vs.85).aspx.
	// Some default values may be manually overridden and must be set just before
	// setting DefaultRenderState as current.
	if (!DefaultRenderState)
	{
		DefaultRenderState = n_new(CD3D9RenderState);
		DefaultRenderState->VS = nullptr;
		DefaultRenderState->PS = nullptr;

		DWORD* pValues = DefaultRenderState->D3DStateValues;

		pValues[CD3D9RenderState::D3D9_FILLMODE] = D3DFILL_SOLID;
		pValues[CD3D9RenderState::D3D9_CULLMODE] = D3DCULL_CCW;
		pValues[CD3D9RenderState::D3D9_SCISSORTESTENABLE] = FALSE;
		pValues[CD3D9RenderState::D3D9_MULTISAMPLEANTIALIAS] = TRUE;
		pValues[CD3D9RenderState::D3D9_ANTIALIASEDLINEENABLE] = FALSE;
		pValues[CD3D9RenderState::D3D9_DEPTHBIAS] = 0;
		pValues[CD3D9RenderState::D3D9_SLOPESCALEDEPTHBIAS] = 0;
		pValues[CD3D9RenderState::D3D9_ZENABLE] = D3DZB_FALSE;
		pValues[CD3D9RenderState::D3D9_ZWRITEENABLE] = TRUE;
		pValues[CD3D9RenderState::D3D9_STENCILENABLE] = FALSE;
		pValues[CD3D9RenderState::D3D9_ZFUNC] = D3DCMP_LESSEQUAL;
		pValues[CD3D9RenderState::D3D9_STENCILMASK] = 0xFFFFFFFF;
		pValues[CD3D9RenderState::D3D9_STENCILWRITEMASK] = 0xFFFFFFFF;
		pValues[CD3D9RenderState::D3D9_STENCILREF] = 0;
		pValues[CD3D9RenderState::D3D9_TWOSIDEDSTENCILMODE] = FALSE;
		pValues[CD3D9RenderState::D3D9_STENCILFUNC] = D3DCMP_ALWAYS;
		pValues[CD3D9RenderState::D3D9_STENCILPASS] = D3DSTENCILOP_KEEP;
		pValues[CD3D9RenderState::D3D9_STENCILFAIL] = D3DSTENCILOP_KEEP;
		pValues[CD3D9RenderState::D3D9_STENCILZFAIL] = D3DSTENCILOP_KEEP;
		pValues[CD3D9RenderState::D3D9_CCW_STENCILFUNC] = D3DCMP_ALWAYS;
		pValues[CD3D9RenderState::D3D9_CCW_STENCILPASS] = D3DSTENCILOP_KEEP;
		pValues[CD3D9RenderState::D3D9_CCW_STENCILFAIL] = D3DSTENCILOP_KEEP;
		pValues[CD3D9RenderState::D3D9_CCW_STENCILZFAIL] = D3DSTENCILOP_KEEP;
		pValues[CD3D9RenderState::D3D9_MULTISAMPLEMASK] = 0xFFFFFFFF;
		pValues[CD3D9RenderState::D3D9_BLENDFACTOR] = 0xffffffff;
		pValues[CD3D9RenderState::D3D9_ALPHABLENDENABLE] = FALSE;
		pValues[CD3D9RenderState::D3D9_SEPARATEALPHABLENDENABLE] = FALSE;
		pValues[CD3D9RenderState::D3D9_SRCBLEND] = D3DBLEND_ONE;
		pValues[CD3D9RenderState::D3D9_DESTBLEND] = D3DBLEND_ZERO;
		pValues[CD3D9RenderState::D3D9_BLENDOP] = D3DBLENDOP_ADD;
		pValues[CD3D9RenderState::D3D9_SRCBLENDALPHA] = D3DBLEND_ONE;
		pValues[CD3D9RenderState::D3D9_DESTBLENDALPHA] = D3DBLEND_ZERO;
		pValues[CD3D9RenderState::D3D9_BLENDOPALPHA] = D3DBLENDOP_ADD;
		pValues[CD3D9RenderState::D3D9_COLORWRITEENABLE] = 0x0000000F;
		pValues[CD3D9RenderState::D3D9_ALPHATESTENABLE] = FALSE;
		pValues[CD3D9RenderState::D3D9_ALPHAREF] = 0;
		pValues[CD3D9RenderState::D3D9_ALPHAFUNC] = D3DCMP_ALWAYS;
		pValues[CD3D9RenderState::D3D9_CLIPPLANEENABLE] = 0;

		RenderStates.push_back(DefaultRenderState);
	}

	// Can setup W-buffer: D3DCaps.RasterCaps | D3DPRASTERCAPS_WBUFFER -> D3DZB_USEW

	pD3DDevice->SetRenderState(D3DRS_LIGHTING, FALSE);

	CurrRS = DefaultRenderState;
}
//---------------------------------------------------------------------
	
void CD3D9GPUDriver::SetDefaultSamplers()
{
	// Setting default sampler state as current, we avoid resetting default sampler
	// states when this->BindSampler() is called. Default values are described in
	// D3DSAMPLERSTATETYPE docs. Some default values may be manually overridden and
	// must be set just before setting SetDefaultSampler as current.
	if (!DefaultSampler)
	{
		DefaultSampler = n_new(CD3D9Sampler);

		DWORD* pValues = DefaultSampler->D3DStateValues;

		float Zero = 0;
		pValues[CD3D9Sampler::D3D9_ADDRESSU] = D3DTADDRESS_WRAP;
		pValues[CD3D9Sampler::D3D9_ADDRESSV] = D3DTADDRESS_WRAP;
		pValues[CD3D9Sampler::D3D9_ADDRESSW] = D3DTADDRESS_WRAP;
		pValues[CD3D9Sampler::D3D9_BORDERCOLOR] = 0x00000000;
		pValues[CD3D9Sampler::D3D9_MINFILTER] = D3DTEXF_POINT;
		pValues[CD3D9Sampler::D3D9_MAGFILTER] = D3DTEXF_POINT;
		pValues[CD3D9Sampler::D3D9_MIPFILTER] = D3DTEXF_NONE;
		pValues[CD3D9Sampler::D3D9_MAXANISOTROPY] = 1;
		pValues[CD3D9Sampler::D3D9_MAXMIPLEVEL] = *(DWORD*)&Zero;
		pValues[CD3D9Sampler::D3D9_MIPMAPLODBIAS] = *(DWORD*)&Zero;

		Samplers.push_back(DefaultSampler);
	}

	for (UPTR i = 0; i < CurrSS.size(); ++i)
		CurrSS[i] = DefaultSampler;
}
//---------------------------------------------------------------------

// If device exists, creates additional swap chain. If device does not exist, creates a device with an implicit swap chain.
int CD3D9GPUDriver::CreateSwapChain(const CRenderTargetDesc& BackBufferDesc, const CSwapChainDesc& SwapChainDesc, DEM::Sys::COSWindow* pWindow)
{
	n_assert2(!BackBufferDesc.UseAsShaderInput, "D3D9 backbuffer reading in shaders currently not supported!");

	if (!pWindow || !pWindow->IsA<DEM::Sys::COSWindowWin32>())
	{
		n_assert2(false, "CD3D9GPUDriver::CreateSwapChain() > invalid or unsupported window passed");
		return -1;
	}

	auto pWndWin32 = static_cast<DEM::Sys::COSWindowWin32*>(pWindow);

	//???or destroy and recreate with new params?
	for (auto& SwapChain : SwapChains)
		if (SwapChain.TargetWindow.Get() == pWindow) return ERR_CREATION_ERROR;

	UINT BBWidth = BackBufferDesc.Width, BBHeight = BackBufferDesc.Height;
	PrepareWindowAndBackBufferSize(*pWindow, BBWidth, BBHeight);

	D3DPRESENT_PARAMETERS D3DPresentParams = { 0 };
	FillD3DPresentParams(BackBufferDesc, SwapChainDesc, pWndWin32->GetHWND(), D3DPresentParams);

	D3DPresentParams.Windowed = TRUE;
	D3DPresentParams.BackBufferWidth = BBWidth;
	D3DPresentParams.BackBufferHeight = BBHeight;
	D3DPresentParams.BackBufferFormat = D3DFMT_UNKNOWN; // Uses current desktop mode

	auto ItSC = SwapChains.end();

	if (pD3DDevice)
	{
		// As device exists, implicit swap chain exists too, so create additional one.
		// NB: additional swap chains work only in windowed mode

		IDirect3DSwapChain9* pD3DSwapChain = nullptr;
		HRESULT hr = pD3DDevice->CreateAdditionalSwapChain(&D3DPresentParams, &pD3DSwapChain);

		if (FAILED(hr))
		{
			Sys::Error("Failed to create additional Direct3D9 swap chain!\n");
			return ERR_CREATION_ERROR;
		}

		for (ItSC = SwapChains.begin(); ItSC != SwapChains.end(); ++ItSC)
			if (!ItSC->IsValid()) break;

		if (ItSC == SwapChains.end())
		{
			SwapChains.push_back({});
			ItSC = SwapChains.end() - 1;
		}
	
		ItSC->pSwapChain = pD3DSwapChain;
	}
	else
	{
		// There is no swap chain nor device, create D3D9 device with an implicit swap chain

		n_assert(SwapChains.empty());

		bool DeviceCreated = false;
		if (AdapterID == Adapter_AutoSelect)
		{
			UPTR AdapterCount = _DriverFactory->GetAdapterCount();
			for (UPTR CurrAdapterID = 0; CurrAdapterID < AdapterCount; ++CurrAdapterID)
			{
				DeviceCreated = CreateD3DDevice(CurrAdapterID, Type, D3DPresentParams);
				if (DeviceCreated)
				{
					AdapterID = CurrAdapterID;
					break;
				}
			}
		}
		else if (Type == GPU_AutoSelect)
		{
			DeviceCreated = CreateD3DDevice(AdapterID, GPU_Hardware, D3DPresentParams);
			if (DeviceCreated) Type = GPU_Hardware;
			else
			{
				DeviceCreated = CreateD3DDevice(AdapterID, GPU_Reference, D3DPresentParams);
				if (DeviceCreated) Type = GPU_Reference;
			}
		}
		else DeviceCreated = CreateD3DDevice(AdapterID, Type, D3DPresentParams);

		if (!DeviceCreated) return ERR_CREATION_ERROR;

		SetDefaultRenderState();
		SetDefaultSamplers();

		SwapChains.push_back({});
		ItSC = SwapChains.begin();
		ItSC->pSwapChain = nullptr;
	}

	if (!InitSwapChainRenderTarget(*ItSC))
	{
		ItSC->Release();
		return ERR_CREATION_ERROR;
	}

	ItSC->TargetWindow = pWindow;
	ItSC->LastWindowRect = pWindow->GetRect();
	ItSC->TargetDisplay = nullptr;
	ItSC->Desc = SwapChainDesc;

	ItSC->Sub_OnToggleFullscreen = pWindow->Subscribe<CD3D9GPUDriver>(CStrID("OnToggleFullscreen"), this, &CD3D9GPUDriver::OnOSWindowToggleFullscreen);
	ItSC->Sub_OnClosing = pWindow->Subscribe<CD3D9GPUDriver>(CStrID("OnClosing"), this, &CD3D9GPUDriver::OnOSWindowClosing);

	return std::distance(SwapChains.begin(), ItSC);
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::DestroySwapChain(UPTR SwapChainID)
{
	if (!SwapChainExists(SwapChainID)) FAIL;
	
	CD3D9SwapChain& SC = SwapChains[SwapChainID];

	// Never unset 0'th RT
	for (UPTR i = 1; i < CurrRT.size(); ++i)
		if (CurrRT[i].Get() == SC.BackBufferRT.Get())
			SetRenderTarget(i, nullptr);

	if (SwapChainID != 0 && SC.IsFullscreen()) SwitchToWindowed(SwapChainID);

	SC.Destroy();

	// Default swap chain destroyed means device is destroyed too
	if (SwapChainID == 0) Release();

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SwapChainExists(UPTR SwapChainID) const
{
	return SwapChainID < SwapChains.size() && SwapChains[SwapChainID].IsValid();
}
//---------------------------------------------------------------------

// Does not resize an OS window, because often is called in response to an OS window resize
//???bool ResizeOSWindow?
bool CD3D9GPUDriver::ResizeSwapChain(UPTR SwapChainID, unsigned int Width, unsigned int Height)
{
	if (!SwapChainExists(SwapChainID)) FAIL;

	CD3D9SwapChain& SC = SwapChains[SwapChainID];
	const CRenderTargetDesc& BackBufDesc = SC.BackBufferRT->GetDesc();

	if ((!Width || BackBufDesc.Width == Width) && (!Height || BackBufDesc.Height == Height)) OK;

	//???for child window, assert that size passed is a window size?

	D3DPRESENT_PARAMETERS D3DPresentParams = { 0 };
	if (!GetCurrD3DPresentParams(SC, D3DPresentParams)) FAIL;

	if (SC.IsFullscreen())
	{
		CDisplayMode Mode(
			Width ? Width : D3DPresentParams.BackBufferWidth,
			Height ? Height : D3DPresentParams.BackBufferHeight,
			CD3D9DriverFactory::D3DFormatToPixelFormat(D3DPresentParams.BackBufferFormat));
		if (!SC.TargetDisplay->SupportsDisplayMode(Mode))
		{
			//!!!if (!SC.pTargetDisplay->GetClosestDisplayMode(inout Mode)) FAIL;!
			FAIL;
		}
		D3DPresentParams.BackBufferWidth = Mode.Width;
		D3DPresentParams.BackBufferHeight = Mode.Height;
	}
	else
	{
		if (Width) D3DPresentParams.BackBufferWidth = Width;
		if (Height) D3DPresentParams.BackBufferHeight = Height;
	}

	if (SC.pSwapChain && !SC.IsFullscreen())
	{
		SC.BackBufferRT->Destroy();
		SC.pSwapChain->Release();
		if (FAILED(pD3DDevice->CreateAdditionalSwapChain(&D3DPresentParams, &SC.pSwapChain))) FAIL;
		n_assert(InitSwapChainRenderTarget(SC));
	}
	else if (!Reset(D3DPresentParams, SwapChainID)) FAIL;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SwitchToFullscreen(UPTR SwapChainID, CDisplayDriver* pDisplay, const CDisplayMode* pMode)
{
	if (!SwapChainExists(SwapChainID)) FAIL;
	if (pDisplay && AdapterID != pDisplay->GetAdapterID()) FAIL;

	CD3D9SwapChain& SC = SwapChains[SwapChainID];

	if (SC.TargetWindow->IsChild())
	{
		n_assert2(false, "WORTH TESTING!");
		FAIL;
	}

	// Only one output per adapter in a current implementation, use output ID 0 for default display
	SC.TargetDisplay = pDisplay ? PDisplayDriver(pDisplay) : _DriverFactory->CreateDisplayDriver(AdapterID, 0);
	if (!SC.TargetDisplay) FAIL;

	CDisplayMode CurrentMode;
	if (!pMode)
	{
		if (!SC.TargetDisplay->GetCurrentDisplayMode(CurrentMode))
		{
			SC.TargetDisplay = nullptr;
			FAIL;
		}
		pMode = &CurrentMode;
	}

	D3DPRESENT_PARAMETERS D3DPresentParams = { 0 };
	auto pWndWin32 = static_cast<DEM::Sys::COSWindowWin32*>(SC.TargetWindow.Get());
	FillD3DPresentParams(SC.BackBufferRT->GetDesc(), SC.Desc, pWndWin32->GetHWND(), D3DPresentParams);

	D3DPresentParams.Windowed = FALSE;
	D3DPresentParams.BackBufferWidth = pMode->Width;
	D3DPresentParams.BackBufferHeight = pMode->Height;
	D3DPresentParams.BackBufferFormat = CD3D9DriverFactory::PixelFormatToD3DFormat(pMode->PixelFormat);
	//D3DPresentParams.FullScreen_RefreshRateInHz = pMode->RefreshRate.GetIntRounded();

	// Resize window without resizing a swap chain
	CDisplayDriver::CMonitorInfo MonInfo;
	if (!SC.TargetDisplay->GetDisplayMonitorInfo(MonInfo))
	{
		SC.TargetDisplay = nullptr;
		FAIL;
	}
	SC.LastWindowRect = SC.TargetWindow->GetRect();
	SC.TargetWindow->SetRect(Data::CRect(MonInfo.Left, MonInfo.Top, pMode->Width, pMode->Height), true);
	//!!!check what system does with window on fullscreen transition! mb it resizes wnd itself.

	if (!Reset(D3DPresentParams, 0)) // Fullscreen swap chain may only be implicit
	{
		//???call SwitchToWindowed?
		SC.TargetWindow->SetRect(SC.LastWindowRect);
		FAIL;
	}

	SC.TargetWindow->SetInputFocus();

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SwitchToWindowed(UPTR SwapChainID, const Data::CRect* pWindowRect)
{
	if (!SwapChainExists(SwapChainID)) FAIL;

	CD3D9SwapChain& SC = SwapChains[SwapChainID];

	if (pWindowRect)
	{
		SC.LastWindowRect.X = pWindowRect->X;
		SC.LastWindowRect.Y = pWindowRect->Y;
		if (pWindowRect->W > 0) SC.LastWindowRect.W = pWindowRect->W;
		if (pWindowRect->H > 0) SC.LastWindowRect.H = pWindowRect->H;
	}

	D3DPRESENT_PARAMETERS D3DPresentParams = { 0 };
	auto pWndWin32 = static_cast<DEM::Sys::COSWindowWin32*>(SC.TargetWindow.Get());
	FillD3DPresentParams(SC.BackBufferRT->GetDesc(), SC.Desc, pWndWin32->GetHWND(), D3DPresentParams);

	D3DPresentParams.Windowed = TRUE;
	D3DPresentParams.BackBufferWidth = SC.LastWindowRect.W;
	D3DPresentParams.BackBufferHeight = SC.LastWindowRect.H;
	D3DPresentParams.BackBufferFormat = D3DFMT_UNKNOWN; // Uses current desktop mode

	SC.TargetDisplay = nullptr;
	SC.TargetWindow->SetRect(SC.LastWindowRect);

	return Reset(D3DPresentParams, SwapChainID);
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::IsFullscreen(UPTR SwapChainID) const
{
	return SwapChainExists(SwapChainID) && SwapChains[SwapChainID].IsFullscreen();
}
//---------------------------------------------------------------------

PRenderTarget CD3D9GPUDriver::GetSwapChainRenderTarget(UPTR SwapChainID) const
{
	return SwapChainExists(SwapChainID) ? SwapChains[SwapChainID].BackBufferRT : PRenderTarget();
}
//---------------------------------------------------------------------

DEM::Sys::COSWindow* CD3D9GPUDriver::GetSwapChainWindow(UPTR SwapChainID) const
{
	return SwapChainExists(SwapChainID) ? SwapChains[SwapChainID].TargetWindow.Get() : nullptr;
}
//---------------------------------------------------------------------

PDisplayDriver CD3D9GPUDriver::GetSwapChainDisplay(UPTR SwapChainID) const
{
	if (!SwapChainExists(SwapChainID)) return nullptr;

	// Only one output per adapter in a current implementation, use output ID 0 for default display
	auto Display = SwapChains[SwapChainID].TargetDisplay;
	return Display ? Display : _DriverFactory->CreateDisplayDriver(AdapterID, 0);
}
//---------------------------------------------------------------------

// NB: Present() should be called as late as possible after EndFrame()
// to improve parallelism between the GPU and the CPU
bool CD3D9GPUDriver::Present(UPTR SwapChainID)
{
	if (IsInsideFrame || !SwapChainExists(SwapChainID)) FAIL;

	CD3D9SwapChain& SC = SwapChains[SwapChainID];

	// For swap chain: Present will fail if called between BeginScene and EndScene pairs unless the
	// render target is not the current render target. //???so don't fail if IsInsideFrame?
	HRESULT hr = SC.pSwapChain ? SC.pSwapChain->Present(nullptr, nullptr, nullptr, nullptr, 0) : pD3DDevice->Present(nullptr, nullptr, nullptr, nullptr);
	if (FAILED(hr))
	{
		if (hr == D3DERR_DEVICELOST)
		{
			CD3D9SwapChain& ImplicitSC = SwapChains[0];

			D3DPRESENT_PARAMETERS D3DPresentParams = { 0 };
			if (!GetCurrD3DPresentParams(ImplicitSC, D3DPresentParams)) FAIL;
			if (!Reset(D3DPresentParams, 0)) FAIL;
		}
		else if (hr == D3DERR_INVALIDCALL) FAIL;
		else // D3DERR_DRIVERINTERNALERROR, D3DERR_OUTOFVIDEOMEMORY, E_OUTOFMEMORY
		{
			// Destroy and recreate device and all swap chains
			Sys::Error("CD3D9GPUDriver::Present() > IMPLEMENT ME FAILED(hr)!!!");
			FAIL;
		}
	}
	else ++SC.FrameID;

	//// Sync CPU thread with GPU
	//// wait till gpu has finsihed rendering the previous frame
	//gpuSyncQuery[frameId % numSyncQueries]->Issue(D3DISSUE_END);                              
	//++FrameID; //???why here?
	//while (S_FALSE == gpuSyncQuery[frameId % numSyncQueries]->GetData(nullptr, 0, D3DGETDATA_FLUSH)) ;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::CaptureScreenshot(UPTR SwapChainID, IO::IStream& OutStream) const
{
	if (!pD3DDevice || IsInsideFrame || !SwapChainExists(SwapChainID)) FAIL;

	const CD3D9SwapChain& SC = SwapChains[SwapChainID];
	const CD3D9RenderTarget* pRT = (const CD3D9RenderTarget*)SC.BackBufferRT.Get();
	if (!pRT) FAIL;

	const CRenderTargetDesc& Desc = pRT->GetDesc();

	IDirect3DSurface9* pCaptureSurface = nullptr;
	HRESULT hr = pD3DDevice->CreateOffscreenPlainSurface(	Desc.Width,
															Desc.Height,
															CD3D9DriverFactory::PixelFormatToD3DFormat(Desc.Format),
															D3DPOOL_SYSTEMMEM,
															&pCaptureSurface,
															nullptr);
	if (FAILED(hr) || !pCaptureSurface) FAIL;

	if (FAILED(pD3DDevice->GetRenderTargetData(pRT->GetD3DSurface(), pCaptureSurface))) FAIL;

	D3DLOCKED_RECT D3DRect;
	if (FAILED(pCaptureSurface->LockRect(&D3DRect, nullptr, D3DLOCK_READONLY)))
	{
		pCaptureSurface->Release();
		FAIL;
	}

	OutStream.Write(D3DRect.pBits, D3DRect.Pitch * Desc.Height);

	const bool Result = SUCCEEDED(pCaptureSurface->UnlockRect());
	pCaptureSurface->Release();
	return Result;
}
//---------------------------------------------------------------------

//!!!if cache VP, handle implicit cjanges like on set RT!

bool CD3D9GPUDriver::SetViewport(UPTR Index, const CViewport* pViewport)
{
	if (!pD3DDevice || Index > 0) FAIL;

	//???store curr VP not to reset?

	if (!pViewport) return SUCCEEDED(pD3DDevice->SetViewport(nullptr));

	D3DVIEWPORT9 D3DVP;
	D3DVP.X = (DWORD)pViewport->Left;
	D3DVP.Y = (DWORD)pViewport->Top;
	D3DVP.Width = (DWORD)pViewport->Width;
	D3DVP.Height = (DWORD)pViewport->Height;
	D3DVP.MinZ = pViewport->MinDepth;
	D3DVP.MaxZ = pViewport->MaxDepth;
	return SUCCEEDED(pD3DDevice->SetViewport(&D3DVP));
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::GetViewport(UPTR Index, CViewport& OutViewport)
{
	if (!pD3DDevice || Index > 0) FAIL;

	D3DVIEWPORT9 D3DVP = { 0 };
	if (FAILED(pD3DDevice->GetViewport(&D3DVP))) FAIL;

	OutViewport.Left = (float)D3DVP.X;
	OutViewport.Top = (float)D3DVP.Y;
	OutViewport.Width = (float)D3DVP.Width;
	OutViewport.Height = (float)D3DVP.Height;
	OutViewport.MinDepth = D3DVP.MinZ;
	OutViewport.MaxDepth = D3DVP.MaxZ;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SetScissorRect(UPTR Index, const Data::CRect* pScissorRect)
{
	if (!pD3DDevice || Index > 0) FAIL;

	//???store curr SR not to reset?

	if (!pScissorRect) return SUCCEEDED(pD3DDevice->SetScissorRect(nullptr));

	RECT SR;
	SR.left = pScissorRect->X;
	SR.top = pScissorRect->Y;
	SR.right = pScissorRect->Right();
	SR.bottom = pScissorRect->Bottom();
	return SUCCEEDED(pD3DDevice->SetScissorRect(&SR));
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::GetScissorRect(UPTR Index, Data::CRect& OutScissorRect)
{
	if (!pD3DDevice || Index > 0) FAIL;

	RECT SR = { 0 };
	if (FAILED(pD3DDevice->GetScissorRect(&SR))) FAIL;

	OutScissorRect.X = SR.left;
	OutScissorRect.Y = SR.top;
	OutScissorRect.W = SR.right - SR.left;
	OutScissorRect.H = SR.bottom - SR.top;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SetVertexLayout(CVertexLayout* pVLayout)
{
	if (CurrVL.Get() == pVLayout) OK;
	IDirect3DVertexDeclaration9* pDecl;
	if (pVLayout)
	{
		pDecl = ((CD3D9VertexLayout*)pVLayout)->GetD3DVertexDeclaration();
		n_assert_dbg(pDecl); // Must not set instance-only layouts
	}
	else pDecl = nullptr;
	if (FAILED(pD3DDevice->SetVertexDeclaration(pDecl))) FAIL;
	CurrVL = (CD3D9VertexLayout*)pVLayout;
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SetVertexBuffer(UPTR Index, CVertexBuffer* pVB, UPTR OffsetVertex)
{
	if (Index >= CurrVB.size() || (pVB && OffsetVertex >= pVB->GetVertexCount())) FAIL;

	CVBRec& VBRec = CurrVB[Index];
	if (VBRec.VB.Get() == pVB && VBRec.Offset == OffsetVertex) OK;

	IDirect3DVertexBuffer9* pD3DVB = pVB ? ((CD3D9VertexBuffer*)pVB)->GetD3DBuffer() : nullptr;
	UPTR VertexSize = pVB ? pVB->GetVertexLayout()->GetVertexSizeInBytes() : 0;
	if (FAILED(pD3DDevice->SetStreamSource(Index, pD3DVB, VertexSize * OffsetVertex, VertexSize))) FAIL;
	VBRec.VB = (CD3D9VertexBuffer*)pVB;
	VBRec.Offset = OffsetVertex;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SetIndexBuffer(CIndexBuffer* pIB)
{
	if (CurrIB.Get() == pIB) OK;
	IDirect3DIndexBuffer9* pD3DIB = pIB ? ((CD3D9IndexBuffer*)pIB)->GetD3DBuffer() : nullptr;
	if (FAILED(pD3DDevice->SetIndices(pD3DIB))) FAIL;
	CurrIB = (CD3D9IndexBuffer*)pIB;
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SetRenderState(CRenderState* pState)
{
	CD3D9RenderState* pD3DState = pState ? (CD3D9RenderState*)pState : DefaultRenderState.Get();
	n_assert_dbg(pD3DState);

	if (CurrRS.Get() == pD3DState) OK;

	if (pD3DState->VS != CurrRS->VS)
		pD3DDevice->SetVertexShader(pD3DState->VS.IsValidPtr() ? pD3DState->VS.Get()->GetD3DVertexShader() : nullptr);
	if (pD3DState->PS != CurrRS->PS)
		pD3DDevice->SetPixelShader(pD3DState->PS.IsValidPtr() ? pD3DState->PS.Get()->GetD3DPixelShader() : nullptr);

	// FIXME: if shader changes, do I need to resend all constants? Mark all dirty?
	// https://developer.nvidia.com/content/constant-buffers-without-constant-pain-0

	DWORD* pValues = pD3DState->D3DStateValues;
	for (int i = 0; i < CD3D9RenderState::D3D9_RS_COUNT; ++i)
	{
		DWORD Value = pValues[i];
		if (Value != CurrRS->D3DStateValues[i])
			n_verify_dbg(SUCCEEDED(pD3DDevice->SetRenderState(CD3D9RenderState::D3DStates[i], Value)));
	}

	CurrRS = pD3DState;
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SetRenderTarget(UPTR Index, CRenderTarget* pRT)
{
	if (Index >= CurrRT.size()) FAIL;
	if (CurrRT[Index].Get() == pRT) OK;

	if (!pRT && Index == 0)
	{
		// Invalid case for D3D9. Restore main RT to default backbuffer.
		for (const auto& SC : SwapChains)
		{
			if (SC.IsValid() && !SC.pSwapChain)
			{
				pRT = SC.BackBufferRT.Get();
				break;
			}
		}
	}

	n_assert_dbg(pRT || Index > 0); // D3D9 can't set nullptr to 0'th RT

	IDirect3DSurface9* pRTSurface = pRT ? ((CD3D9RenderTarget*)pRT)->GetD3DSurface() : nullptr;
	if (FAILED(pD3DDevice->SetRenderTarget(Index, pRTSurface))) FAIL;
	CurrRT[Index] = (CD3D9RenderTarget*)pRT;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SetDepthStencilBuffer(CDepthStencilBuffer* pDS)
{
	if (CurrDS.Get() == pDS) OK;

	CD3D9DepthStencilBuffer* pD3D9DS = (CD3D9DepthStencilBuffer*)pDS;
	IDirect3DSurface9* pDSSurface = pD3D9DS ? pD3D9DS->GetD3DSurface() : nullptr;
	if (FAILED(pD3DDevice->SetDepthStencilSurface(pDSSurface))) FAIL;

	// Execute delayed clear operation
	if (pD3D9DS && pD3D9DS->D3D9ClearFlags)
	{
		n_verify(SUCCEEDED(pD3DDevice->Clear(0, nullptr, pD3D9DS->D3D9ClearFlags, 0, pD3D9DS->ZClearValue, pD3D9DS->StencilClearValue)));
		pD3D9DS->D3D9ClearFlags = 0;
	}

	CurrDS = pD3D9DS;

	OK;

	//!!!COMPATIBILITY TEST! (separate method)
	//!!!also test MSAA compatibility (all the same)!
	//// Check that the depth buffer format is compatible with the backbuffer format
	//hr = pD3D9->CheckDepthStencilMatch(	AdapterID,
	//									D3DDriverType,
	//									D3DPresentParams.BackBufferFormat,
	//									D3DPresentParams.BackBufferFormat,
	//									D3DPresentParams.AutoDepthStencilFormat);
	//if (FAILED(hr)) return nullptr;
}
//---------------------------------------------------------------------

CRenderTarget* CD3D9GPUDriver::GetRenderTarget(UPTR Index) const
{
	return CurrRT[Index].Get();
}
//---------------------------------------------------------------------

CDepthStencilBuffer* CD3D9GPUDriver::GetDepthStencilBuffer() const
{
	return CurrDS.Get();
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::FreePendingTemporaryBuffer(const CD3D9ConstantBuffer* pBuffer, EShaderType Stage, UPTR Slot)
{
	if (!pPendingCBHead || !pBuffer || !pBuffer->IsTemporary()) return;

	// We have only two slots where the buffer may be bound (one in VS and one in PS)
	const UPTR OppositeIndex = (Stage == ShaderType_Vertex) ? (CB_Slot_Count + Slot) : Slot;

	// Is this buffer bound to the other shader stage, don't free
	if (CurrCB[OppositeIndex].CB == pBuffer) return;

	CTmpCB* pPrevNode = nullptr;
	CTmpCB* pCurrNode = pPendingCBHead;
	while (pCurrNode)
	{
		if (pCurrNode->CB == pBuffer)
		{
			if (pPrevNode) pPrevNode->pNext = pCurrNode->pNext;
			else pPendingCBHead = pCurrNode->pNext;

			const auto* pParam = pCurrNode->CB->GetMetadata();
			auto It = TmpConstantBuffers.find(pParam);
			if (It != TmpConstantBuffers.cend())
			{
				pCurrNode->pNext = It->second;
				It->second = pCurrNode;
			}
			else
			{
				pCurrNode->pNext = nullptr;
				TmpConstantBuffers.emplace(pParam, pCurrNode);
			}
			break;
		}
		pPrevNode = pCurrNode;
		pCurrNode = pCurrNode->pNext;
	}
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::BindConstantBuffer(EShaderType ShaderType, U32 SlotIndex, CD3D9ConstantBuffer* pBuffer)
{
	n_assert_dbg(ShaderType == ShaderType_Vertex || ShaderType == ShaderType_Pixel);

	//???control user not to bind the same CB to different shader stages?

	const UPTR Index = (ShaderType == ShaderType_Vertex) ? SlotIndex : (CB_Slot_Count + SlotIndex);
	CCBRec& CurrCBRec = CurrCB[Index];
	CD3D9ConstantBuffer* pCurrBuffer = CurrCBRec.CB.Get();
	if (pCurrBuffer == pBuffer) OK;

	// Free temporary buffer, if not bound to other stages
	FreePendingTemporaryBuffer(pCurrBuffer, ShaderType, SlotIndex);

	CurrCBRec.CB = pBuffer;
	if (pBuffer) CurrCBRec.ApplyFlags.Set(CB_ApplyAll);
	else CurrCBRec.ApplyFlags.ClearAll();

	OK;
}
//---------------------------------------------------------------------

static bool GetD3DSamplerIndex(EShaderType ShaderType, U32& InOutRegister, DWORD& OutIndex)
{
	if (ShaderType == ShaderType_Vertex)
	{
		switch (InOutRegister)
		{
			case 0: OutIndex = D3DVERTEXTEXTURESAMPLER0; OK;
			case 1: OutIndex = D3DVERTEXTEXTURESAMPLER1; OK;
			case 2: OutIndex = D3DVERTEXTEXTURESAMPLER2; OK;
			case 3: OutIndex = D3DVERTEXTEXTURESAMPLER3; OK;
			default: FAIL;
		}
		InOutRegister += SM30_PS_SamplerCount; // Vertex samplers are located after pixel ones in CurrSS
	}
	else if (ShaderType == ShaderType_Pixel)
	{
		if (InOutRegister >= SM30_PS_SamplerCount) FAIL;
		OutIndex = InOutRegister;
		OK;
	}

	FAIL;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::BindResource(EShaderType ShaderType, U32 Register, CD3D9Texture* pResource)
{
	DWORD D3DSamplerIndex;
	if (!GetD3DSamplerIndex(ShaderType, Register, D3DSamplerIndex)) FAIL;

	CD3D9Texture* pCurrTex = CurrTex[Register].Get();
	if (pCurrTex == pResource) OK;

	if (FAILED(pD3DDevice->SetTexture(D3DSamplerIndex, pResource ? pResource->GetD3DBaseTexture() : nullptr))) FAIL;

	CurrTex[Register] = pResource;
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::BindSampler(EShaderType ShaderType, U32 RegisterStart, U32 RegisterCount, CD3D9Sampler* pSampler)
{
	CD3D9Sampler* pD3DSampler = pSampler ? pSampler : DefaultSampler.Get();
	n_assert_dbg(pD3DSampler);

	DWORD D3DSamplerIndex;
	if (!GetD3DSamplerIndex(ShaderType, RegisterStart, D3DSamplerIndex)) FAIL;

	const U32 LastIndex = RegisterStart + RegisterCount;
	for (U32 Index = RegisterStart; Index < LastIndex; ++Index, ++D3DSamplerIndex)
	{
		CD3D9Sampler* pCurrSampler = CurrSS[Index].Get();
		if (pCurrSampler == pD3DSampler) continue;

		DWORD* pValues = pD3DSampler->D3DStateValues;
		for (int i = 0; i < CD3D9Sampler::D3D9_SS_COUNT; ++i)
		{
			DWORD Value = pValues[i];
			if (Value != pCurrSampler->D3DStateValues[i])
				n_verify_dbg(SUCCEEDED(pD3DDevice->SetSamplerState(D3DSamplerIndex, CD3D9Sampler::D3DStates[i], Value)));
		}

		CurrSS[Index] = pD3DSampler;
	}

	OK;
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::UnbindConstantBuffer(EShaderType ShaderType, U32 SlotIndex, CD3D9ConstantBuffer& Buffer)
{
	n_assert_dbg(ShaderType == ShaderType_Vertex || ShaderType == ShaderType_Pixel);

	const UPTR Index = (ShaderType == ShaderType_Vertex) ? SlotIndex : (CB_Slot_Count + SlotIndex);
	CCBRec& CurrCBRec = CurrCB[Index];
	if (CurrCBRec.CB == &Buffer)
	{
		// Free temporary buffer, if not bound to other stages
		FreePendingTemporaryBuffer(&Buffer, ShaderType, SlotIndex);

		CurrCBRec.CB = nullptr;
		CurrCBRec.ApplyFlags.ClearAll();
	}
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::UnbindResource(EShaderType ShaderType, U32 Register, CD3D9Texture& Resource)
{
	DWORD D3DSamplerIndex;
	if (!GetD3DSamplerIndex(ShaderType, Register, D3DSamplerIndex)) return;

	if (CurrTex[Register] == &Resource)
	{
		pD3DDevice->SetTexture(D3DSamplerIndex, nullptr);
		CurrTex[Register] = nullptr;
	}
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::UnbindSampler(EShaderType ShaderType, U32 RegisterStart, U32 RegisterCount, CD3D9Sampler& Sampler)
{
	DWORD D3DSamplerIndex;
	if (!GetD3DSamplerIndex(ShaderType, RegisterStart, D3DSamplerIndex)) return;

	const U32 LastIndex = RegisterStart + RegisterCount;
	for (U32 Index = RegisterStart; Index < LastIndex; ++Index, ++D3DSamplerIndex)
	{
		CD3D9Sampler* pCurrSampler = CurrSS[Index].Get();
		if (pCurrSampler == &Sampler)
		{
			CurrSS[Index] = DefaultSampler;

			DWORD* pValues = DefaultSampler->D3DStateValues;
			for (int i = 0; i < CD3D9Sampler::D3D9_SS_COUNT; ++i)
			{
				DWORD Value = pValues[i];
				if (Value != pCurrSampler->D3DStateValues[i])
					n_verify_dbg(SUCCEEDED(pD3DDevice->SetSamplerState(D3DSamplerIndex, CD3D9Sampler::D3DStates[i], Value)));
			}
		}
	}
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::BeginFrame()
{
	n_assert_dbg(!IsInsideFrame);
	if (!pD3DDevice) FAIL;

	IsInsideFrame = SUCCEEDED(pD3DDevice->BeginScene());

#ifdef DEM_STATS
	PrimitivesRendered = 0;
	DrawsRendered = 0;
#endif

	return IsInsideFrame;
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::EndFrame()
{
	n_assert_dbg(IsInsideFrame);
	n_verify(SUCCEEDED(pD3DDevice->EndScene()));
	IsInsideFrame = false;

#ifdef DEM_STATS
	std::string RTString;
	for (UPTR i = 0; i < CurrRT.size(); ++i)
		if (CurrRT[i].IsValidPtr())
			RTString.append(StringUtils::ToString((int)CurrRT[i].Get()));
	if (DEM::Core::CCoreServer::HasInstance())
	{
		CoreSrv->SetGlobal<int>("Render_Primitives_" + RTString, PrimitivesRendered);
		CoreSrv->SetGlobal<int>("Render_Draws_" + RTString, DrawsRendered);
	}
#endif

	// It seems that pipeline fails to render depth pre-pass if current RT mismatches
	// DS buffer, which may happen, for example, during a multi-window rendering
	for (UPTR i = 0; i < CurrRT.size(); ++i)
		SetRenderTarget(i, nullptr);
	//SetDepthStencilBuffer(nullptr);

//	//???is all below necessary? PIX requires it for debugging frame
//	for (int i = 0; i < MaxVertexStreamCount; ++i)
//		CurrVB[i] = nullptr;
//	CurrVLayout = nullptr;
//	CurrIB = nullptr;
//	//!!!UnbindD3D9Resources()
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::Clear(UPTR Flags, const vector4& ColorRGBA, float Depth, U8 Stencil)
{
	if (!Flags) return;

	DWORD D3DFlags = 0;

	if (Flags & Clear_Color) D3DFlags |= D3DCLEAR_TARGET;

	if (CurrDS.IsValidPtr())
	{
		if (Flags & Clear_Depth) D3DFlags |= D3DCLEAR_ZBUFFER;

		D3DFORMAT Fmt = CD3D9DriverFactory::PixelFormatToD3DFormat(CurrDS->GetDesc().Format);
		if ((Flags & Clear_Stencil) && CD3D9DriverFactory::D3DFormatStencilBits(Fmt) > 0)
			D3DFlags |= D3DCLEAR_STENCIL;
	}

	DWORD ColorARGB = D3DCOLOR_COLORVALUE(ColorRGBA.x, ColorRGBA.y, ColorRGBA.z, ColorRGBA.w);
	n_verify(SUCCEEDED(pD3DDevice->Clear(0, nullptr, D3DFlags, ColorARGB, Depth, Stencil)));
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::ClearRenderTarget(CRenderTarget& RT, const vector4& ColorRGBA)
{
	if (!RT.IsValid()) return;
	const D3DCOLOR ColorARGB = D3DCOLOR_COLORVALUE(ColorRGBA.x, ColorRGBA.y, ColorRGBA.z, ColorRGBA.w);
	CD3D9RenderTarget& D3D9RT = (CD3D9RenderTarget&)RT;
	pD3DDevice->ColorFill(D3D9RT.GetD3DSurface(), nullptr, ColorARGB);
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::ClearDepthStencilBuffer(CDepthStencilBuffer& DS, UPTR Flags, float Depth, U8 Stencil)
{
	if (!DS.IsValid()) return;
	CD3D9DepthStencilBuffer& D3D9DS = (CD3D9DepthStencilBuffer&)DS;

	DWORD D3DFlags = 0;
	if (Flags & Clear_Depth) D3DFlags |= D3DCLEAR_ZBUFFER;

	D3DFORMAT Fmt = CD3D9DriverFactory::PixelFormatToD3DFormat(D3D9DS.GetDesc().Format);
	if ((Flags & Clear_Stencil) && CD3D9DriverFactory::D3DFormatStencilBits(Fmt) > 0)
		D3DFlags |= D3DCLEAR_STENCIL;

	if (D3DFlags)
	{
		if (CurrDS.Get() == &D3D9DS)
		{
			n_verify(SUCCEEDED(pD3DDevice->Clear(0, nullptr, D3DFlags, 0, Depth, Stencil)));
		}
		else
		{
			// Delay clear. See more info in these fields declaration.
			D3D9DS.D3D9ClearFlags |= D3DFlags;
			if (D3DFlags & D3DCLEAR_ZBUFFER) D3D9DS.ZClearValue = Depth;
			if (D3DFlags & D3DCLEAR_STENCIL) D3D9DS.StencilClearValue = Stencil;
		}
	}
}
//---------------------------------------------------------------------

UPTR CD3D9GPUDriver::InternalDraw(const CPrimitiveGroup& PrimGroup)
{
	D3DPRIMITIVETYPE D3DPrimType;
	UPTR PrimCount = (PrimGroup.IndexCount > 0) ? PrimGroup.IndexCount : PrimGroup.VertexCount;
	switch (PrimGroup.Topology)
	{
		case Prim_PointList:	D3DPrimType = D3DPT_POINTLIST; break;
		case Prim_LineList:		D3DPrimType = D3DPT_LINELIST; PrimCount >>= 1; break;
		case Prim_LineStrip:	D3DPrimType = D3DPT_LINESTRIP; --PrimCount; break;
		case Prim_TriList:		D3DPrimType = D3DPT_TRIANGLELIST; PrimCount /= 3; break;
		case Prim_TriStrip:		D3DPrimType = D3DPT_TRIANGLESTRIP; PrimCount -= 2; break;
		default:				Sys::Error("CD3D9GPUDriver::InternalDraw() -> Invalid primitive topology!"); FAIL;
	}

	ApplyShaderConstChanges();

	HRESULT hr;
	if (PrimGroup.IndexCount > 0)
	{
		n_assert_dbg(CurrIB.IsValidPtr());
		hr = pD3DDevice->DrawIndexedPrimitive(	D3DPrimType,
												0,
												PrimGroup.FirstVertex,
												PrimGroup.VertexCount,
												PrimGroup.FirstIndex,
												PrimCount);
	}
	else
	{
		hr = pD3DDevice->DrawPrimitive(D3DPrimType, PrimGroup.FirstVertex, PrimCount);
	}

	return SUCCEEDED(hr) ? PrimCount : 0;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::Draw(const CPrimitiveGroup& PrimGroup)
{
	n_assert_dbg(pD3DDevice && IsInsideFrame && CurrVL.IsValidPtr());

	for (DWORD i = 0; i < D3DCaps.MaxStreams; ++i)
	{
		CVBRec& VBRec = CurrVB[i];
		if (VBRec.VB.IsValidPtr() && VBRec.Frequency != 1)
		{
			pD3DDevice->SetStreamSourceFreq(i, 1);
			VBRec.Frequency = 1;
		}
	}

	UPTR PrimCount = InternalDraw(PrimGroup);
	if (!PrimCount) FAIL;

#ifdef DEM_STATS
	PrimitivesRendered += PrimCount;
	++DrawsRendered;
#endif

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::DrawInstanced(const CPrimitiveGroup& PrimGroup, UPTR InstanceCount)
{
	n_assert_dbg(pD3DDevice && InstanceCount && IsInsideFrame && CurrVL.IsValidPtr());

	UINT VertexDataFreq;
	UINT InstanceDataFreq;
	if (PrimGroup.IndexCount > 0)
	{
		VertexDataFreq = D3DSTREAMSOURCE_INDEXEDDATA | InstanceCount;
		InstanceDataFreq = D3DSTREAMSOURCE_INSTANCEDATA | 1;
	}
	else
	{
		VertexDataFreq = 1;
		InstanceDataFreq = PrimGroup.VertexCount;
	}

	U32 InstanceStreamFlags = CurrVL.Get()->GetInstanceStreamFlags();
	for (DWORD i = 0; i < D3DCaps.MaxStreams; ++i)
	{
		CVBRec& VBRec = CurrVB[i];
		if (VBRec.VB.IsValidPtr())
		{
			UINT Freq = (InstanceStreamFlags & (1 << i)) ? InstanceDataFreq : VertexDataFreq;
			if (VBRec.Frequency != Freq)
			{
				pD3DDevice->SetStreamSourceFreq(i, Freq);
				VBRec.Frequency = Freq;
			}
		}
	}

	UPTR PrimCount = InternalDraw(PrimGroup);
	if (!PrimCount) FAIL;

#ifdef DEM_STATS
	PrimitivesRendered += InstanceCount * PrimCount;
	++DrawsRendered;
#endif

	OK;
}
//---------------------------------------------------------------------

PVertexLayout CD3D9GPUDriver::CreateVertexLayout(const CVertexComponent* pComponents, UPTR Count)
{
	const UPTR MAX_VERTEX_COMPONENTS = 32;

	if (!pComponents || !Count || Count > MAX_VERTEX_COMPONENTS) return nullptr;

	CStrID Signature = CVertexLayout::BuildSignature(pComponents, Count);

	auto It = VertexLayouts.find(Signature);
	if (It != VertexLayouts.cend()) return It->second;

	D3DVERTEXELEMENT9 DeclData[MAX_VERTEX_COMPONENTS] = { 0 };

	UPTR* StreamOffset = (UPTR*)_malloca(D3DCaps.MaxStreams * sizeof(UPTR));
	ZeroMemory(StreamOffset, D3DCaps.MaxStreams * sizeof(UPTR));

	bool InstanceDataOnly = true;
	for (UPTR i = 0; i < Count; ++i)
	{
		if (!pComponents[i].PerInstanceData)
		{
			InstanceDataOnly = false;
			break;
		}
	}

	IDirect3DVertexDeclaration9* pDecl = nullptr;
	if (!InstanceDataOnly)
	{
		for (UPTR i = 0; i < Count; ++i)
		{
			const CVertexComponent& Component = pComponents[i];

			WORD StreamIndex = (WORD)Component.Stream;
			if (StreamIndex >= D3DCaps.MaxStreams)
			{
				_freea(StreamOffset);
				return nullptr;
			}

			D3DVERTEXELEMENT9& DeclElement = DeclData[i];

			DeclElement.Stream = StreamIndex;

			DeclElement.Offset =
				(Component.OffsetInVertex == VertexComponentOffsetAuto) ? (WORD)StreamOffset[StreamIndex] : (WORD)Component.OffsetInVertex;
			StreamOffset[StreamIndex] = DeclElement.Offset + Component.GetSize();

			// NB: D3DCOLOR is 31->ARGB->0, but we use 31->ABGR->0, so D3DDECLTYPE_D3DCOLOR is not used
			switch (Component.Format)
			{
				case EVertexComponentFormat::Float32_1:		DeclElement.Type = D3DDECLTYPE_FLOAT1; break;
				case EVertexComponentFormat::Float32_2:		DeclElement.Type = D3DDECLTYPE_FLOAT2; break;
				case EVertexComponentFormat::Float32_3:		DeclElement.Type = D3DDECLTYPE_FLOAT3; break;
				case EVertexComponentFormat::Float32_4:		DeclElement.Type = D3DDECLTYPE_FLOAT4; break;
				case EVertexComponentFormat::Float16_2:		DeclElement.Type = D3DDECLTYPE_FLOAT16_2; break;
				case EVertexComponentFormat::Float16_4:		DeclElement.Type = D3DDECLTYPE_FLOAT16_4; break;
				case EVertexComponentFormat::UInt8_4:			DeclElement.Type = D3DDECLTYPE_UBYTE4; break;
				case EVertexComponentFormat::UInt8_4_Norm:	DeclElement.Type = D3DDECLTYPE_UBYTE4N; break;
				case EVertexComponentFormat::SInt16_2:		DeclElement.Type = D3DDECLTYPE_SHORT2; break;
				case EVertexComponentFormat::SInt16_4:		DeclElement.Type = D3DDECLTYPE_SHORT4; break;
				case EVertexComponentFormat::SInt16_2_Norm:	DeclElement.Type = D3DDECLTYPE_SHORT2N; break;
				case EVertexComponentFormat::SInt16_4_Norm:	DeclElement.Type = D3DDECLTYPE_SHORT4N; break;
				case EVertexComponentFormat::UInt16_2_Norm:	DeclElement.Type = D3DDECLTYPE_USHORT2N; break;
				case EVertexComponentFormat::UInt16_4_Norm:	DeclElement.Type = D3DDECLTYPE_USHORT4N; break;
				default:
				{
					_freea(StreamOffset);
					return nullptr;
				}
			}

			DeclElement.Method = D3DDECLMETHOD_DEFAULT;

			//???D3DDECLUSAGE_PSIZE?
			switch (Component.Semantic)
			{
				case EVertexComponentSemantic::Position:	DeclElement.Usage = D3DDECLUSAGE_POSITION; break;
				case EVertexComponentSemantic::Normal:		DeclElement.Usage = D3DDECLUSAGE_NORMAL; break;
				case EVertexComponentSemantic::Tangent:		DeclElement.Usage = D3DDECLUSAGE_TANGENT; break;
				case EVertexComponentSemantic::Bitangent:	DeclElement.Usage = D3DDECLUSAGE_BINORMAL; break;
				case EVertexComponentSemantic::TexCoord:	DeclElement.Usage = D3DDECLUSAGE_TEXCOORD; break;
				case EVertexComponentSemantic::Color:		DeclElement.Usage = D3DDECLUSAGE_COLOR; break;
				case EVertexComponentSemantic::BoneWeights:	DeclElement.Usage = D3DDECLUSAGE_BLENDWEIGHT; break;
				case EVertexComponentSemantic::BoneIndices:	DeclElement.Usage = D3DDECLUSAGE_BLENDINDICES; break;
				default:
				{
					_freea(StreamOffset);
					return nullptr;
				}
			}

			DeclElement.UsageIndex = (BYTE)Component.Index;
		}

		_freea(StreamOffset);

		DeclData[Count].Stream = 0xff;
		DeclData[Count].Type = D3DDECLTYPE_UNUSED;

		if (FAILED(pD3DDevice->CreateVertexDeclaration(DeclData, &pDecl))) return nullptr;
	}

	PD3D9VertexLayout Layout = n_new(CD3D9VertexLayout);
	if (!Layout->Create(pComponents, Count, pDecl))
	{
		pDecl->Release();
		return nullptr;
	}

	VertexLayouts.emplace(Signature, Layout);

	return Layout.Get();
}
//---------------------------------------------------------------------

PVertexBuffer CD3D9GPUDriver::CreateVertexBuffer(CVertexLayout& VertexLayout, UPTR VertexCount, UPTR AccessFlags, const void* pData)
{
	if (!pD3DDevice || !VertexCount || !VertexLayout.GetVertexSizeInBytes()) return nullptr;

	DWORD Usage;
	D3DPOOL Pool;
	if (!GetUsagePool(AccessFlags, Usage, Pool)) return nullptr;
	if (Pool == D3DPOOL_DEFAULT) Usage |= D3DUSAGE_WRITEONLY;

	UPTR ByteSize = VertexCount * VertexLayout.GetVertexSizeInBytes();

	IDirect3DVertexBuffer9* pD3DBuf = nullptr;
	if (FAILED(pD3DDevice->CreateVertexBuffer(ByteSize, Usage, 0, Pool, &pD3DBuf, nullptr))) return nullptr;

	if (pData)
	{
		void* pDestData = nullptr;
		if (FAILED(pD3DBuf->Lock(0, 0, &pDestData, D3DLOCK_NOSYSLOCK)))
		{
			pD3DBuf->Release();
			return nullptr;
		}

		std::memcpy(pDestData, pData, ByteSize);

		if (FAILED(pD3DBuf->Unlock()))
		{
			pD3DBuf->Release();
			return nullptr;
		}
	}

	PD3D9VertexBuffer VB = n_new(CD3D9VertexBuffer);
	if (!VB->Create(VertexLayout, pD3DBuf))
	{
		pD3DBuf->Release();
		return nullptr;
	}

	return VB.Get();
}
//---------------------------------------------------------------------

PIndexBuffer CD3D9GPUDriver::CreateIndexBuffer(EIndexType IndexType, UPTR IndexCount, UPTR AccessFlags, const void* pData)
{
	if (!pD3DDevice || !IndexCount) return nullptr;

	DWORD Usage;
	D3DPOOL Pool;
	if (!GetUsagePool(AccessFlags, Usage, Pool)) return nullptr;
	if (Pool == D3DPOOL_DEFAULT) Usage |= D3DUSAGE_WRITEONLY;

	D3DFORMAT Format = (IndexType == Index_16) ? D3DFMT_INDEX16 : D3DFMT_INDEX32;
	UPTR ByteSize = IndexCount * (UPTR)IndexType;

	IDirect3DIndexBuffer9* pD3DBuf = nullptr;
	if (FAILED(pD3DDevice->CreateIndexBuffer(ByteSize, Usage, Format, Pool, &pD3DBuf, nullptr))) return nullptr;

	if (pData)
	{
		void* pDestData = nullptr;
		if (FAILED(pD3DBuf->Lock(0, 0, &pDestData, D3DLOCK_NOSYSLOCK)))
		{
			pD3DBuf->Release();
			return nullptr;
		}

		std::memcpy(pDestData, pData, ByteSize);

		if (FAILED(pD3DBuf->Unlock()))
		{
			pD3DBuf->Release();
			return nullptr;
		}
	}

	PD3D9IndexBuffer IB = n_new(CD3D9IndexBuffer);
	if (!IB->Create(IndexType, pD3DBuf))
	{
		pD3DBuf->Release();
		return nullptr;
	}

	return IB.Get();
}
//---------------------------------------------------------------------

PConstantBuffer CD3D9GPUDriver::CreateConstantBuffer(IConstantBufferParam& Param, UPTR /*AccessFlags*/, const CConstantBuffer* pData)
{
	n_assert_dbg(!pData || pData->IsA<CD3D9ConstantBuffer>());

	auto pSM30Param = Param.As<CSM30ConstantBufferParam>();
	if (!pSM30Param) return nullptr;

	return n_new(CD3D9ConstantBuffer(pSM30Param, static_cast<const CD3D9ConstantBuffer*>(pData), false));
}
//---------------------------------------------------------------------

PConstantBuffer CD3D9GPUDriver::CreateTemporaryConstantBuffer(IConstantBufferParam& Param)
{
	if (!pD3DDevice) return nullptr;

	auto pSM30Param = Param.As<CSM30ConstantBufferParam>();
	if (!pSM30Param) return nullptr;

	auto It = TmpConstantBuffers.find(pSM30Param);
	if (It != TmpConstantBuffers.cend())
	{
		if (CTmpCB* pHead = It->second)
		{
			It->second = pHead->pNext;
			PConstantBuffer CB = pHead->CB.Get();
			TmpCBPool.Destroy(pHead);
			return CB;
		}
	}

	return n_new(CD3D9ConstantBuffer(pSM30Param, nullptr, true));
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::FreeTemporaryConstantBuffer(CConstantBuffer& Buffer)
{
	CD3D9ConstantBuffer& CB9 = (CD3D9ConstantBuffer&)Buffer;
	n_assert_dbg(CB9.IsTemporary());

	CTmpCB* pNewNode = TmpCBPool.Construct();
	pNewNode->CB = &CB9;

	const auto SlotIdx = CB9.GetMetadata()->SlotIndex;
	const bool IsBound = (CurrCB[SlotIdx].CB.Get() == &CB9 || CurrCB[CB_Slot_Count + SlotIdx].CB.Get() == &CB9);
	if (IsBound)
	{
		pNewNode->pNext = pPendingCBHead;
		pPendingCBHead = pNewNode;
	}
	else
	{
		auto It = TmpConstantBuffers.find(CB9.GetMetadata());
		if (It != TmpConstantBuffers.cend())
		{
			pNewNode->pNext = It->second;
			It->second = pNewNode;
		}
		else
		{
			pNewNode->pNext = nullptr;
			TmpConstantBuffers.emplace(CB9.GetMetadata(), pNewNode);
		}
	}
}
//---------------------------------------------------------------------

//???how to handle MipDataProvided? lock levels one by one and upload data?
PTexture CD3D9GPUDriver::CreateTexture(PTextureData Data, UPTR AccessFlags)
{
	if (!pD3DDevice || !Data) return nullptr;

	const CTextureDesc& Desc = Data->Desc;
	const void* pData = Data->Data ? Data->Data->GetConstPtr() : nullptr;

	n_assert_dbg(!Data->MipDataProvided || Desc.MipLevels);

	PD3D9Texture Tex = n_new(CD3D9Texture);
	if (!Tex) return nullptr;

	D3DFORMAT D3DFormat = CD3D9DriverFactory::PixelFormatToD3DFormat(Desc.Format);

	DWORD Usage;
	D3DPOOL Pool;
	if (!GetUsagePool(AccessFlags, Usage, Pool)) return nullptr;
	if (!Data->MipDataProvided && Desc.MipLevels != 1) Usage |= D3DUSAGE_AUTOGENMIPMAP;

	if (Desc.Type == Texture_1D || Desc.Type == Texture_2D)
	{
		UINT Height = (Desc.Type == Texture_1D) ? 1 : Desc.Height;
		IDirect3DTexture9* pD3DTex = nullptr;
		if (FAILED(pD3DDevice->CreateTexture(Desc.Width, Height, Desc.MipLevels, Usage, D3DFormat, Pool, &pD3DTex, nullptr)))
			return nullptr;
		
		if (!Tex->Create(Data, Usage, Pool, pD3DTex))
		{
			pD3DTex->Release();
			return nullptr;
		}

		UPTR MipsToLoad = Data->MipDataProvided ? Desc.MipLevels : 1;
		if (pData)
		{
			UPTR BlockSize = CD3D9DriverFactory::D3DFormatBlockSize(D3DFormat);

			// D3DPOOL_DEFAULT non-D3DUSAGE_DYNAMIC textures can't be locked, but must be modified
			// by calling IDirect3DDevice9::UpdateTexture (from temporary D3DPOOL_SYSTEMMEM texture)
			const char* pCurrLevelData = (const char*)pData;
			for (UPTR Mip = 0; Mip < MipsToLoad; ++Mip)
			{
				D3DLOCKED_RECT LockedRect = { 0 };
				if (SUCCEEDED(pD3DTex->LockRect(Mip, &LockedRect, nullptr, D3DLOCK_NOSYSLOCK)))
				{
					UPTR MipHeight = Desc.Height >> Mip;
					if (!MipHeight) MipHeight = 1;
					UPTR DataSize = LockedRect.Pitch * ((MipHeight + BlockSize - 1) / BlockSize);
					std::memcpy(LockedRect.pBits, pCurrLevelData, DataSize);
					n_verify(SUCCEEDED(pD3DTex->UnlockRect(Mip)));
					pCurrLevelData += DataSize;
				}
				else
				{
					pD3DTex->Release();
					return nullptr;
				}
			}
		}
	}
	else if (Desc.Type == Texture_3D)
	{
		IDirect3DVolumeTexture9* pD3DTex = nullptr;
		if (FAILED(pD3DDevice->CreateVolumeTexture(Desc.Width, Desc.Height, Desc.Depth, Desc.MipLevels, Usage, D3DFormat, Pool, &pD3DTex, nullptr)))
			return nullptr;

		if (!Tex->Create(Data, Usage, Pool, pD3DTex))
		{
			pD3DTex->Release();
			return nullptr;
		}

		if (pData)
		{
			if (Data->MipDataProvided) NOT_IMPLEMENTED_MSG("D3D9 3D texture mip levels uploading\n");

			// D3DPOOL_DEFAULT non-D3DUSAGE_DYNAMIC textures can't be locked, but must be
			// modified by calling IDirect3DDevice9::UpdateTexture (from temporary D3DPOOL_SYSTEMMEM texture)
			D3DLOCKED_BOX LockedBox = { 0 };
			if (SUCCEEDED(pD3DTex->LockBox(0, &LockedBox, nullptr, D3DLOCK_NOSYSLOCK)))
			{
				std::memcpy(LockedBox.pBits, pData, LockedBox.SlicePitch * Desc.Depth);
				n_verify(SUCCEEDED(pD3DTex->UnlockBox(0)));
			}
			else
			{
				pD3DTex->Release();
				return nullptr;
			}
		}
	}
	else if (Desc.Type == Texture_Cube)
	{
		IDirect3DCubeTexture9* pD3DTex = nullptr;
		if (FAILED(pD3DDevice->CreateCubeTexture(Desc.Width, Desc.MipLevels, Usage, D3DFormat, Pool, &pD3DTex, nullptr)))
			return nullptr;

		if (!Tex->Create(Data, Usage, Pool, pD3DTex))
		{
			pD3DTex->Release();
			return nullptr;
		}

		if (pData)
		{
			UPTR MipLevels = Desc.MipLevels;
			UPTR BlockSize = CD3D9DriverFactory::D3DFormatBlockSize(D3DFormat);

			// D3DPOOL_DEFAULT non-D3DUSAGE_DYNAMIC textures can't be locked, but must be
			// modified by calling IDirect3DDevice9::UpdateTexture (from temporary D3DPOOL_SYSTEMMEM texture)
			const char* pCurrFaceData = (const char*)pData;
			for (U32 i = 0; i < 6; ++i)
			{
				D3DCUBEMAP_FACES Face = (D3DCUBEMAP_FACES)i;
				D3DLOCKED_RECT LockedRect = { 0 };
				if (SUCCEEDED(pD3DTex->LockRect(Face, 0, &LockedRect, nullptr, D3DLOCK_NOSYSLOCK)))
				{
					const UPTR DataSize = LockedRect.Pitch * ((Desc.Height + BlockSize - 1) / BlockSize);
					std::memcpy(LockedRect.pBits, pCurrFaceData, DataSize);
					n_verify(SUCCEEDED(pD3DTex->UnlockRect(Face, 0)));
					pCurrFaceData += DataSize;
				}
				else
				{
					pD3DTex->Release();
					return nullptr;
				}

				if (!Data->MipDataProvided) continue;

				for (UPTR Mip = 1; Mip < MipLevels; ++Mip)
				{
					const UPTR MipHeight = std::max<UPTR>(1, Desc.Height >> Mip);
					if (SUCCEEDED(pD3DTex->LockRect(Face, Mip, &LockedRect, nullptr, D3DLOCK_NOSYSLOCK)))
					{
						const UPTR DataSize = LockedRect.Pitch * ((MipHeight + BlockSize - 1) / BlockSize);
						std::memcpy(LockedRect.pBits, pCurrFaceData, DataSize);
						n_verify(SUCCEEDED(pD3DTex->UnlockRect(Face, Mip)));
						pCurrFaceData += DataSize;
					}
					else
					{
						pD3DTex->Release();
						return nullptr;
					}
				}
			}
		}
	}
	else
	{
		Sys::Error("CD3D9GPUDriver::CreateTexture() > Unknown texture type {}\n"_format(fmt::underlying(Desc.Type)));
		return nullptr;
	}

	return Tex.Get();
}
//---------------------------------------------------------------------

// CmpFunc is not supported, no comparison samplers
PSampler CD3D9GPUDriver::CreateSampler(const CSamplerDesc& Desc)
{
	if (!pD3DDevice) return nullptr;

	PD3D9Sampler Samp = n_new(CD3D9Sampler);

	DWORD* pValues = Samp->D3DStateValues;
	pValues[CD3D9Sampler::D3D9_ADDRESSU] = GetD3DTexAddressMode(Desc.AddressU);
	pValues[CD3D9Sampler::D3D9_ADDRESSV] = GetD3DTexAddressMode(Desc.AddressV);
	pValues[CD3D9Sampler::D3D9_ADDRESSW] = GetD3DTexAddressMode(Desc.AddressW);
	pValues[CD3D9Sampler::D3D9_BORDERCOLOR] =
		D3DCOLOR_COLORVALUE(Desc.BorderColorRGBA[0], Desc.BorderColorRGBA[1], Desc.BorderColorRGBA[2], Desc.BorderColorRGBA[3]);
	GetD3DTexFilter(Desc.Filter,
					(D3DTEXTUREFILTERTYPE&)pValues[CD3D9Sampler::D3D9_MINFILTER],
					(D3DTEXTUREFILTERTYPE&)pValues[CD3D9Sampler::D3D9_MAGFILTER],
					(D3DTEXTUREFILTERTYPE&)pValues[CD3D9Sampler::D3D9_MIPFILTER]);
	pValues[CD3D9Sampler::D3D9_MAXANISOTROPY] = std::clamp<unsigned int>(Desc.MaxAnisotropy, 1, D3DCaps.MaxAnisotropy);
	pValues[CD3D9Sampler::D3D9_MAXMIPLEVEL] = *(DWORD*)&Desc.FinestMipMapLOD;
	pValues[CD3D9Sampler::D3D9_MIPMAPLODBIAS] = *(DWORD*)&Desc.MipMapLODBias;

	// Since sampler creation should be load-time, it is not performance critical.
	// We can omit it and allow to create duplicate samplers, but maintaining uniquity
	// serves both for memory saving and early exits on redundant binding.
	for (auto& Sampler : Samplers)
		if (memcmp(Sampler->D3DStateValues, pValues, sizeof(Sampler->D3DStateValues)) == 0) return Sampler;

	Samplers.push_back(Samp);

	return Samp.Get();
}
//---------------------------------------------------------------------

//???need mips (add to desc)?
//???allow 3D and cubes? will need RT.Create or CreateRenderTarget(Texture, SurfaceLocation)
PRenderTarget CD3D9GPUDriver::CreateRenderTarget(const CRenderTargetDesc& Desc)
{
	D3DFORMAT RTFmt = CD3D9DriverFactory::PixelFormatToD3DFormat(Desc.Format);
	D3DMULTISAMPLE_TYPE MSAAType;
	DWORD MSAAQuality;
	if (!GetD3DMSAAParams(Desc.MSAAQuality, RTFmt, MSAAType, MSAAQuality)) return nullptr;

	IDirect3DSurface9* pSurface = nullptr;
	IDirect3DTexture9* pTexture = nullptr;

	// Using RT as a shader input requires a texture. Since MSAA textures are not supported in D3D9,
	// MSAA RT will be created as a separate surface anyway and then it will be resolved into a texture.

	DWORD Usage = 0;
	if (Desc.UseAsShaderInput)
	{
		UINT Mips = 1;
		if (MSAAType == D3DMULTISAMPLE_NONE)
		{
			Usage |= D3DUSAGE_RENDERTARGET;
			if (Desc.MipLevels != 1)
			{
				Usage |= D3DUSAGE_AUTOGENMIPMAP;
				Mips = Desc.MipLevels; //???or always 0 for D3DUSAGE_AUTOGENMIPMAP?
			}
		}
		if (FAILED(pD3DDevice->CreateTexture(Desc.Width, Desc.Height, Mips, Usage, RTFmt, D3DPOOL_DEFAULT, &pTexture, nullptr)))
			return nullptr;
	}

	// Initialize RT surface, use texture level 0 when possible, else create separate surface

	HRESULT hr;
	if (Usage & D3DUSAGE_RENDERTARGET) hr = pTexture->GetSurfaceLevel(0, &pSurface);
	else hr = pD3DDevice->CreateRenderTarget(Desc.Width, Desc.Height, RTFmt, MSAAType, MSAAQuality, FALSE, &pSurface, nullptr);

	if (FAILED(hr))
	{
		if (pTexture) pTexture->Release();
		return nullptr;
	}

	PD3D9Texture Tex = nullptr;
	if (pTexture)
	{
		PTextureData TexData = n_new(CTextureData);
		TexData->Desc = GetRenderTargetTextureDesc(Desc);

		Tex = n_new(CD3D9Texture);
		if (!Tex->Create(TexData, Usage, D3DPOOL_DEFAULT, pTexture))
		{
			pSurface->Release();
			pTexture->Release();
			return nullptr;
		}
	}

	PD3D9RenderTarget RT = n_new(CD3D9RenderTarget);
	if (!RT->Create(pSurface, Tex))
	{
		Tex = nullptr;
		pSurface->Release();
		return nullptr;
	}
	return RT.Get();
}
//---------------------------------------------------------------------

PDepthStencilBuffer CD3D9GPUDriver::CreateDepthStencilBuffer(const CRenderTargetDesc& Desc)
{
	D3DFORMAT DSFmt = CD3D9DriverFactory::PixelFormatToD3DFormat(Desc.Format);
	D3DMULTISAMPLE_TYPE MSAAType;
	DWORD MSAAQuality;
	if (!GetD3DMSAAParams(Desc.MSAAQuality, DSFmt, MSAAType, MSAAQuality)) return nullptr;

	D3DFORMAT BBFmt = CD3D9DriverFactory::PixelFormatToD3DFormat(PixelFmt_DefaultBackBuffer);

	// Make sure the device supports a depth buffer specified
	HRESULT hr = _DriverFactory->GetDirect3D9()->CheckDeviceFormat(	AdapterID,
																	GetD3DDriverType(Type),
																	BBFmt,
																	D3DUSAGE_DEPTHSTENCIL,
																	D3DRTYPE_SURFACE,
																	DSFmt);
	if (FAILED(hr)) return nullptr;

	IDirect3DSurface9* pSurface = nullptr;
	if (FAILED(pD3DDevice->CreateDepthStencilSurface(Desc.Width, Desc.Height, DSFmt, MSAAType, MSAAQuality, TRUE, &pSurface, nullptr))) return nullptr;

	if (Desc.UseAsShaderInput)
	{
		// INTZ for reading DS as texture
		// May be unsupported, if so, use another tech like rendering depth into an RT
		//or create depthstencil texture (D fmt, usage DS)
		//need to CheckDeviceFormat (through CheckCaps())
		Sys::Log("Current D3D9 implementation doesn't support UseAsShaderInput for depth-stencil buffers\n");
		pSurface->Release();
		return nullptr;
	}

	PD3D9DepthStencilBuffer DS = n_new(CD3D9DepthStencilBuffer);
	if (!DS->Create(pSurface))
	{
		pSurface->Release();
		return nullptr;
	}
	return DS.Get();
}
//---------------------------------------------------------------------

PRenderState CD3D9GPUDriver::CreateRenderState(const CRenderStateDesc& Desc)
{
	IDirect3DVertexShader9* pVS = nullptr;
	IDirect3DPixelShader9* pPS = nullptr;

	// try to find each shader already loaded (some compiled shader file)
	// if not loaded, load and add into the cache
	//???how to determine final compiled shader file? when compile my effect, serialize it
	//with final shader file names? can even use DSS for effects!

	PD3D9RenderState RS = n_new(CD3D9RenderState);
	RS->VS = (CD3D9Shader*)Desc.VertexShader.Get();
	RS->PS = (CD3D9Shader*)Desc.PixelShader.Get();

	DWORD* pValues = RS->D3DStateValues;

	// Not supported:
	// - Rasterizer_DepthClipEnable
	// - DepthBiasClamp
	// - Blend_AlphaToCoverage
	// - Blend_Independent
	// - D3DRS_COLORWRITEENABLE1, 2, 3

	// Rasterizer

	pValues[CD3D9RenderState::D3D9_FILLMODE] = Desc.Flags.Is(CRenderStateDesc::Rasterizer_Wireframe) ? D3DFILL_WIREFRAME : D3DFILL_SOLID;
	const bool CullFront = Desc.Flags.Is(CRenderStateDesc::Rasterizer_CullFront);
	const bool CullBack = Desc.Flags.Is(CRenderStateDesc::Rasterizer_CullBack);
	const bool FrontCCW = Desc.Flags.Is(CRenderStateDesc::Rasterizer_FrontCCW);
	if (!CullFront && !CullBack) pValues[CD3D9RenderState::D3D9_CULLMODE] = D3DCULL_NONE;
	else if (CullBack) pValues[CD3D9RenderState::D3D9_CULLMODE] = FrontCCW ? D3DCULL_CW : D3DCULL_CCW;
	else pValues[CD3D9RenderState::D3D9_CULLMODE] = FrontCCW ? D3DCULL_CCW : D3DCULL_CW;
	pValues[CD3D9RenderState::D3D9_SCISSORTESTENABLE] = Desc.Flags.Is(CRenderStateDesc::Rasterizer_ScissorEnable) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_MULTISAMPLEANTIALIAS] = Desc.Flags.Is(CRenderStateDesc::Rasterizer_MSAAEnable) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_ANTIALIASEDLINEENABLE] = Desc.Flags.Is(CRenderStateDesc::Rasterizer_MSAALinesEnable) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_DEPTHBIAS] = *((DWORD*)&Desc.DepthBias);
	pValues[CD3D9RenderState::D3D9_SLOPESCALEDEPTHBIAS] = *((DWORD*)&Desc.SlopeScaledDepthBias);

	// Depth-stencil

	pValues[CD3D9RenderState::D3D9_ZENABLE] = Desc.Flags.Is(CRenderStateDesc::DS_DepthEnable) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_ZWRITEENABLE] = Desc.Flags.Is(CRenderStateDesc::DS_DepthWriteEnable) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_STENCILENABLE] = Desc.Flags.Is(CRenderStateDesc::DS_StencilEnable) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_ZFUNC] = GetD3DCmpFunc(Desc.DepthFunc);
	pValues[CD3D9RenderState::D3D9_STENCILMASK] = Desc.StencilReadMask;
	pValues[CD3D9RenderState::D3D9_STENCILWRITEMASK] = Desc.StencilWriteMask;
	pValues[CD3D9RenderState::D3D9_STENCILREF] = Desc.StencilRef;

	//???to separate bool TWOSIDEDSTENCILMODE in Desc? always on in D3D11
	pValues[CD3D9RenderState::D3D9_TWOSIDEDSTENCILMODE] = (!CullFront && !CullBack) ? TRUE : FALSE;
	const CRenderStateDesc::CStencilSide& StencilCW = FrontCCW ? Desc.StencilBackFace : Desc.StencilFrontFace;
	const CRenderStateDesc::CStencilSide& StencilCCW = FrontCCW ? Desc.StencilFrontFace : Desc.StencilBackFace;
	pValues[CD3D9RenderState::D3D9_STENCILFUNC] = GetD3DCmpFunc(StencilCW.StencilFunc);
	pValues[CD3D9RenderState::D3D9_STENCILPASS] = GetD3DStencilOp(StencilCW.StencilPassOp);
	pValues[CD3D9RenderState::D3D9_STENCILFAIL] = GetD3DStencilOp(StencilCW.StencilFailOp);
	pValues[CD3D9RenderState::D3D9_STENCILZFAIL] = GetD3DStencilOp(StencilCW.StencilDepthFailOp);
	pValues[CD3D9RenderState::D3D9_CCW_STENCILFUNC] = GetD3DCmpFunc(StencilCCW.StencilFunc);
	pValues[CD3D9RenderState::D3D9_CCW_STENCILPASS] = GetD3DStencilOp(StencilCCW.StencilPassOp);
	pValues[CD3D9RenderState::D3D9_CCW_STENCILFAIL] = GetD3DStencilOp(StencilCCW.StencilFailOp);
	pValues[CD3D9RenderState::D3D9_CCW_STENCILZFAIL] = GetD3DStencilOp(StencilCCW.StencilDepthFailOp);

	// Blend

	pValues[CD3D9RenderState::D3D9_MULTISAMPLEMASK] = Desc.SampleMask;
	pValues[CD3D9RenderState::D3D9_BLENDFACTOR] =
		D3DCOLOR_COLORVALUE(Desc.BlendFactorRGBA[0], Desc.BlendFactorRGBA[1], Desc.BlendFactorRGBA[2], Desc.BlendFactorRGBA[3]);

	const CRenderStateDesc::CRTBlend& RTBlend = Desc.RTBlend[0];
	pValues[CD3D9RenderState::D3D9_COLORWRITEENABLE] = RTBlend.WriteMask & 0x0f; //!!!can add D3D9_COLORWRITEENABLE1, 2, 3!
	pValues[CD3D9RenderState::D3D9_ALPHABLENDENABLE] = Desc.Flags.Is(CRenderStateDesc::Blend_RTBlendEnable << 0) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_SEPARATEALPHABLENDENABLE] = TRUE;
	pValues[CD3D9RenderState::D3D9_SRCBLEND] = GetD3DBlendArg(RTBlend.SrcBlendArg);
	pValues[CD3D9RenderState::D3D9_DESTBLEND] = GetD3DBlendArg(RTBlend.DestBlendArg);
	pValues[CD3D9RenderState::D3D9_BLENDOP] = GetD3DBlendOp(RTBlend.BlendOp);
	pValues[CD3D9RenderState::D3D9_SRCBLENDALPHA] = GetD3DBlendArg(RTBlend.SrcBlendArgAlpha);
	pValues[CD3D9RenderState::D3D9_DESTBLENDALPHA] = GetD3DBlendArg(RTBlend.DestBlendArgAlpha);
	pValues[CD3D9RenderState::D3D9_BLENDOPALPHA] = GetD3DBlendOp(RTBlend.BlendOpAlpha);

	// Misc

	pValues[CD3D9RenderState::D3D9_ALPHATESTENABLE] = Desc.Flags.Is(CRenderStateDesc::Misc_AlphaTestEnable) ? TRUE : FALSE;
	pValues[CD3D9RenderState::D3D9_ALPHAREF] = Desc.AlphaTestRef;
	pValues[CD3D9RenderState::D3D9_ALPHAFUNC] = GetD3DCmpFunc(Desc.AlphaTestFunc);

	DWORD ClipPlanes = 0;
	if (Desc.Flags.Is(CRenderStateDesc::Misc_ClipPlaneEnable << 0)) ClipPlanes |= D3DCLIPPLANE0;
	if (Desc.Flags.Is(CRenderStateDesc::Misc_ClipPlaneEnable << 1)) ClipPlanes |= D3DCLIPPLANE1;
	if (Desc.Flags.Is(CRenderStateDesc::Misc_ClipPlaneEnable << 2)) ClipPlanes |= D3DCLIPPLANE2;
	if (Desc.Flags.Is(CRenderStateDesc::Misc_ClipPlaneEnable << 3)) ClipPlanes |= D3DCLIPPLANE3;
	if (Desc.Flags.Is(CRenderStateDesc::Misc_ClipPlaneEnable << 4)) ClipPlanes |= D3DCLIPPLANE4;
	if (Desc.Flags.Is(CRenderStateDesc::Misc_ClipPlaneEnable << 5)) ClipPlanes |= D3DCLIPPLANE5;
	pValues[CD3D9RenderState::D3D9_CLIPPLANEENABLE] = ClipPlanes;

	// Since render state creation should be load-time, it is not performance critical. If we
	// skip this and create new CRenderState, sorting will consider them as different state sets.
	for (const auto& ExistingRS : RenderStates)
	{
		if (ExistingRS->VS == Desc.VertexShader.Get() &&
			ExistingRS->PS == Desc.PixelShader.Get() &&
			memcmp(ExistingRS->D3DStateValues, pValues, sizeof(ExistingRS->D3DStateValues)) == 0)
		{
			return ExistingRS;
		}
	}

	RenderStates.push_back(RS);

	return RS.Get();
}
//---------------------------------------------------------------------

PShader CD3D9GPUDriver::CreateShader(IO::IStream& Stream, bool LoadParamTable)
{
	IO::CBinaryReader R(Stream);

	U32 ShaderFormatCode;
	if (!R.Read(ShaderFormatCode) || !SupportsShaderFormat(ShaderFormatCode)) return nullptr;

	U32 MinFeatureLevel;
	if (!R.Read(MinFeatureLevel) || static_cast<EGPUFeatureLevel>(MinFeatureLevel) > FeatureLevel) return nullptr;

	U8 ShaderTypeCode;
	if (!R.Read(ShaderTypeCode)) return nullptr;
	Render::EShaderType ShaderType = static_cast<EShaderType>(ShaderTypeCode);

	U32 MetadataSize;
	if (!R.Read(MetadataSize)) return nullptr;

	PShaderParamTable Params;
	if (LoadParamTable)
	{
		Params = LoadShaderParamTable(ShaderFormatCode, Stream);
		if (!Params) return nullptr;
	}
	else
	{
		if (!Stream.Seek(MetadataSize, IO::Seek_Current)) return nullptr;
	}

	// Read the shader binary from rest of the stream
	auto ShaderBinary = Stream.ReadAll();
	if (!ShaderBinary || !ShaderBinary->GetSize()) return nullptr;

	Render::PD3D9Shader Shader;

	switch (ShaderType)
	{
		case ShaderType_Vertex:
		{
			IDirect3DVertexShader9* pVS = nullptr;
			if (FAILED(pD3DDevice->CreateVertexShader((const DWORD*)ShaderBinary->GetConstPtr(), &pVS))) return nullptr;
			Shader = n_new(CD3D9Shader(pVS, Params));
			break;
		}
		case ShaderType_Pixel:
		{
			IDirect3DPixelShader9* pPS = nullptr;
			if (FAILED(pD3DDevice->CreatePixelShader((const DWORD*)ShaderBinary->GetConstPtr(), &pPS))) return nullptr;
			Shader = n_new(CD3D9Shader(pPS, Params));
			break;
		}
		default: return nullptr;
	};

	if (!Shader->IsValid()) return nullptr;

	return Shader.Get();
}
//---------------------------------------------------------------------

static inline U32 GetBytesPerRegister(ESM30RegisterSet RegisterSet)
{
	switch (RegisterSet)
	{
		case Reg_Float4: return sizeof(float) * 4;
		case Reg_Int4:   return sizeof(I32) * 4;
		case Reg_Bool:   return sizeof(BOOL);
		default:         return 0;
	};
}
//---------------------------------------------------------------------

PShaderParamTable CD3D9GPUDriver::LoadShaderParamTable(uint32_t ShaderFormatCode, IO::IStream& Stream)
{
	if (!SupportsShaderFormat(ShaderFormatCode)) return nullptr;

	IO::CBinaryReader R(Stream);

	U32 Count;

	if (!R.Read(Count)) return nullptr;
	std::vector<PConstantBufferParam> Buffers(Count);
	for (auto& BufferPtr : Buffers)
	{
		BufferPtr = n_new(CSM30ConstantBufferParam);
		auto& Buffer = static_cast<CSM30ConstantBufferParam&>(*BufferPtr);

		if (!R.Read(Buffer.Name)) return nullptr;
		if (!R.Read(Buffer.SlotIndex)) return nullptr;

		Buffer.Float4.resize(R.Read<U32>());
		for (auto& Range : Buffer.Float4)
		{
			if (!R.Read<U32>(Range.first)) return nullptr;
			if (!R.Read<U32>(Range.second)) return nullptr;
		}

		Buffer.Int4.resize(R.Read<U32>());
		for (auto& Range : Buffer.Int4)
		{
			if (!R.Read<U32>(Range.first)) return nullptr;
			if (!R.Read<U32>(Range.second)) return nullptr;
		}

		Buffer.Bool.resize(R.Read<U32>());
		for (auto& Range : Buffer.Bool)
		{
			if (!R.Read<U32>(Range.first)) return nullptr;
			if (!R.Read<U32>(Range.second)) return nullptr;
		}
	}

	if (!R.Read(Count)) return nullptr;
	std::vector<PShaderStructureInfo> Structs(Count);

	// Precreate for valid referencing (see StructIndex)
	for (auto& StructPtr : Structs)
		StructPtr = n_new(CShaderStructureInfo());

	for (auto& StructPtr : Structs)
	{
		auto& Struct = *StructPtr;

		ESM30RegisterSet RegisterSet = static_cast<ESM30RegisterSet>(R.Read<U8>());
		if (RegisterSet != Reg_Float4 && RegisterSet != Reg_Int4 && RegisterSet != Reg_Bool) return nullptr;
		const auto BytesPerRegister = GetBytesPerRegister(RegisterSet);

		std::vector<PShaderConstantInfo> Members(R.Read<U32>());
		for (auto& MemberPtr : Members)
		{
			MemberPtr = n_new(CSM30ConstantInfo());
			auto& Member = *static_cast<CSM30ConstantInfo*>(MemberPtr.Get());

			if (!R.Read(Member.Name)) return nullptr;

			U32 StructIndex;
			if (!R.Read(StructIndex)) return nullptr;
			if (StructIndex != static_cast<U32>(-1))
				Member.Struct = Structs[StructIndex];

			Member.RegisterSet = RegisterSet;

			U32 RegisterStart, ElementRegisterCount;
			if (!R.Read(RegisterStart)) return nullptr;
			if (!R.Read(ElementRegisterCount)) return nullptr;
			if (!R.Read(Member.ElementCount)) return nullptr;
			if (!R.Read(Member.Columns)) return nullptr;
			if (!R.Read(Member.Rows)) return nullptr;
			if (!R.Read(Member.Flags)) return nullptr;

			Member.LocalOffset = RegisterStart * BytesPerRegister;
			Member.ElementStride = ElementRegisterCount * BytesPerRegister;
			Member.CalculateCachedValues();
		}

		Struct.SetMembers(std::move(Members));
	}

	if (!R.Read(Count)) return nullptr;
	std::vector<CShaderConstantParam> Consts(Count);
	for (auto& Const : Consts)
	{
		U8 ShaderTypeMask;
		if (!R.Read(ShaderTypeMask)) return nullptr;

		PSM30ConstantInfo Info = n_new(CSM30ConstantInfo());

		if (!R.Read(Info->Name)) return nullptr;

		U32 BufferIndex; // Stored as 32-bit in a file, but size_t in memory
		if (!R.Read(BufferIndex)) return nullptr;
		Info->BufferIndex = BufferIndex;
		if (Info->BufferIndex >= Buffers.size()) return nullptr;

		U32 StructIndex;
		if (!R.Read(StructIndex)) return nullptr;
		if (StructIndex != static_cast<U32>(-1))
			Info->Struct = Structs[StructIndex];

		Info->RegisterSet = static_cast<ESM30RegisterSet>(R.Read<U8>());
		if (Info->RegisterSet != Reg_Float4 && Info->RegisterSet != Reg_Int4 && Info->RegisterSet != Reg_Bool) return nullptr;

		U32 RegisterStart, ElementRegisterCount;
		if (!R.Read(RegisterStart)) return nullptr;
		if (!R.Read(ElementRegisterCount)) return nullptr;
		if (!R.Read(Info->ElementCount)) return nullptr;
		if (!R.Read(Info->Columns)) return nullptr;
		if (!R.Read(Info->Rows)) return nullptr;
		if (!R.Read(Info->Flags)) return nullptr;

		auto pBuffer = static_cast<CSM30ConstantBufferParam*>(Buffers[Info->BufferIndex].Get());
		pBuffer->ShaderTypeMask |= ShaderTypeMask;

		// TODO: move into cf-hlsl?

		CSM30ConstantBufferParam::CRanges* pRanges;
		switch (Info->RegisterSet)
		{
			case Reg_Float4: pRanges = &pBuffer->Float4; break;
			case Reg_Int4:   pRanges = &pBuffer->Int4; break;
			case Reg_Bool:   pRanges = &pBuffer->Bool; break;
		};

		Info->LocalOffset = 0;
		bool RangeFound = false;

		for (const auto& Range : *pRanges)
		{
			// Ranges are sorted ascending, so that means that the buffer has no required range
			if (Range.first > RegisterStart) break;

			if (Range.first + Range.second > RegisterStart)
			{
				// Found range
				n_assert_dbg(Range.first + Range.second >= RegisterStart + ElementRegisterCount * Info->ElementCount);
				Info->LocalOffset += RegisterStart - Range.first;
				RangeFound = true;
				break;
			}

			Info->LocalOffset += Range.second;
		}

		if (!RangeFound)
		{
			::Sys::Error("CD3D9GPUDriver::LoadShaderParamTable() > provided buffer doesn't contain the constant");
			return nullptr;
		}

		const auto BytesPerRegister = GetBytesPerRegister(Info->RegisterSet);

		Info->LocalOffset *= BytesPerRegister;
		Info->ElementStride = ElementRegisterCount * BytesPerRegister;
		Info->CalculateCachedValues();

		Const = CShaderConstantParam(Info);
	}

	if (!R.Read(Count)) return nullptr;
	std::vector<PResourceParam> Resources(Count);
	for (auto& ResourcePtr : Resources)
	{
		auto ShaderTypeMask = R.Read<U8>();
		auto Name = R.Read<CStrID>();
		auto Register = R.Read<U32>();
		ResourcePtr = n_new(CSM30ResourceParam(Name, ShaderTypeMask, Register));
	}

	if (!R.Read(Count)) return nullptr;
	std::vector<PSamplerParam> Samplers(Count);
	for (auto& SamplerPtr : Samplers)
	{
		auto ShaderTypeMask = R.Read<U8>();
		auto Name = R.Read<CStrID>();
		auto Type = static_cast<ESM30SamplerType>(R.Read<U8>());
		auto RegisterStart = R.Read<U32>();
		auto RegisterCount = R.Read<U32>();
		SamplerPtr = n_new(CSM30SamplerParam(Name, ShaderTypeMask, Type, RegisterStart, RegisterCount));
	}

	return n_new(CShaderParamTable(std::move(Consts), std::move(Buffers), std::move(Resources), std::move(Samplers)));
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::MapResource(void** ppOutData, const CVertexBuffer& Resource, EResourceMapMode Mode)
{
	n_assert_dbg(Resource.IsA<CD3D9VertexBuffer>());
	if (!ppOutData) FAIL;

	IDirect3DVertexBuffer9* pVB = ((const CD3D9VertexBuffer&)Resource).GetD3DBuffer();
	if (!pVB) FAIL;

	//???increment internal lock count of resource?
	//???assert or check CPU access?! or Resource.CanMap()?

	return SUCCEEDED(pVB->Lock(0, 0, ppOutData, GetD3DLockFlags(Mode)));
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::MapResource(void** ppOutData, const CIndexBuffer& Resource, EResourceMapMode Mode)
{
	n_assert_dbg(Resource.IsA<CD3D9IndexBuffer>());
	if (!ppOutData) FAIL;

	IDirect3DIndexBuffer9* pIB = ((const CD3D9IndexBuffer&)Resource).GetD3DBuffer();
	if (!pIB) FAIL;

	//???increment internal lock count of resource?
	//???assert or check CPU access?! or Resource.CanMap()?

	return SUCCEEDED(pIB->Lock(0, 0, ppOutData, GetD3DLockFlags(Mode)));
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::MapResource(CImageData& OutData, const CTexture& Resource, EResourceMapMode Mode, UPTR ArraySlice, UPTR MipLevel)
{
	n_assert_dbg(Resource.IsA<CD3D9Texture>());
	IDirect3DBaseTexture9* pD3DBaseTex = ((const CD3D9Texture&)Resource).GetD3DBaseTexture();
	if (!pD3DBaseTex) FAIL;

	//???increment internal lock count of resource?
	//???assert or check CPU access?! or Resource.CanMap()?

	switch (Resource.GetDesc().Type)
	{
		case Texture_1D:
		case Texture_2D:
		{
			IDirect3DTexture9* pD3DTex = (IDirect3DTexture9*)pD3DBaseTex;
			D3DLOCKED_RECT D3DRect;
			if (FAILED(pD3DTex->LockRect(MipLevel, &D3DRect, nullptr, GetD3DLockFlags(Mode)))) FAIL;

			OutData.pData = (char*)D3DRect.pBits;
			OutData.RowPitch = (UPTR)D3DRect.Pitch;
			OutData.SlicePitch = 0;

			OK;
		}

		case Texture_3D:
		{
			IDirect3DVolumeTexture9* pD3DTex = (IDirect3DVolumeTexture9*)pD3DBaseTex;
			D3DLOCKED_BOX D3DBox;
			if (FAILED(pD3DTex->LockBox(MipLevel, &D3DBox, nullptr, GetD3DLockFlags(Mode)))) FAIL;

			OutData.pData = (char*)D3DBox.pBits;
			OutData.RowPitch = (UPTR)D3DBox.RowPitch;
			OutData.SlicePitch = (UPTR)D3DBox.SlicePitch;

			OK;
		}

		case Texture_Cube:
		{
			IDirect3DCubeTexture9* pD3DTex = (IDirect3DCubeTexture9*)pD3DBaseTex;
			D3DLOCKED_RECT D3DRect;
			if (FAILED(pD3DTex->LockRect(GetD3DCubeMapFace((ECubeMapFace)ArraySlice), MipLevel, &D3DRect, nullptr, GetD3DLockFlags(Mode)))) FAIL;

			OutData.pData = (char*)D3DRect.pBits;
			OutData.RowPitch = (UPTR)D3DRect.Pitch;
			OutData.SlicePitch = 0;

			OK;
		}
	}

	FAIL;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::UnmapResource(const CVertexBuffer& Resource)
{
	n_assert_dbg(Resource.IsA<CD3D9VertexBuffer>());
	//???!!!return are outstanding locks or resource was unlocked?!
	IDirect3DVertexBuffer9* pVB = ((const CD3D9VertexBuffer&)Resource).GetD3DBuffer();
	if (!pVB) FAIL;
	return SUCCEEDED(pVB->Unlock());
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::UnmapResource(const CIndexBuffer& Resource)
{
	n_assert_dbg(Resource.IsA<CD3D9IndexBuffer>());
	//???!!!return are outstanding locks or resource was unlocked?!
	IDirect3DIndexBuffer9* pIB = ((const CD3D9IndexBuffer&)Resource).GetD3DBuffer();
	if (!pIB) FAIL;
	return SUCCEEDED(pIB->Unlock());
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::UnmapResource(const CTexture& Resource, UPTR ArraySlice, UPTR MipLevel)
{
	n_assert_dbg(Resource.IsA<CD3D9Texture>());
	IDirect3DBaseTexture9* pD3DBaseTex = ((const CD3D9Texture&)Resource).GetD3DBaseTexture();
	if (!pD3DBaseTex) FAIL;

	//???!!!return are outstanding locks or resource was unlocked?!
	switch (Resource.GetDesc().Type)
	{
		case Texture_1D:
		case Texture_2D:
			return SUCCEEDED(((IDirect3DTexture9*)pD3DBaseTex)->UnlockRect(MipLevel));

		case Texture_3D:
			return SUCCEEDED(((IDirect3DVolumeTexture9*)pD3DBaseTex)->UnlockBox(MipLevel));

		case Texture_Cube:
			return SUCCEEDED(((IDirect3DCubeTexture9*)pD3DBaseTex)->UnlockRect(GetD3DCubeMapFace((ECubeMapFace)ArraySlice), MipLevel));
	}

	FAIL;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::ReadFromResource(void* pDest, const CVertexBuffer& Resource, UPTR Size, UPTR Offset)
{
	n_assert_dbg(Resource.IsA<CD3D9VertexBuffer>());
	const CD3D9VertexBuffer& VB9 = (const CD3D9VertexBuffer&)Resource;
	IDirect3DVertexBuffer9* pBuf = VB9.GetD3DBuffer();
	if (!pBuf || !pDest) FAIL;

	UPTR BufferSize = VB9.GetSizeInBytes();
	UPTR RequestedSize = Size ? Size : BufferSize;
	UPTR SizeToCopy = std::min(RequestedSize, BufferSize - Offset);
	if (!SizeToCopy) OK;

	char* pSrc = nullptr;
	if (FAILED(pBuf->Lock(Offset, SizeToCopy, (void**)&pSrc, D3DLOCK_READONLY))) FAIL;
	std::memcpy(pDest, pSrc, SizeToCopy);
	if (FAILED(pBuf->Unlock())) FAIL;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::ReadFromResource(void* pDest, const CIndexBuffer& Resource, UPTR Size, UPTR Offset)
{
	n_assert_dbg(Resource.IsA<CD3D9IndexBuffer>());
	const CD3D9IndexBuffer& IB9 = (const CD3D9IndexBuffer&)Resource;
	IDirect3DIndexBuffer9* pBuf = IB9.GetD3DBuffer();
	if (!pBuf || !pDest) FAIL;

	UPTR BufferSize = IB9.GetSizeInBytes();
	UPTR RequestedSize = Size ? Size : BufferSize;
	UPTR SizeToCopy = std::min(RequestedSize, BufferSize - Offset);
	if (!SizeToCopy) OK;

	char* pSrc = nullptr;
	if (FAILED(pBuf->Lock(Offset, SizeToCopy, (void**)&pSrc, D3DLOCK_READONLY))) FAIL;
	std::memcpy(pDest, pSrc, SizeToCopy);
	if (FAILED(pBuf->Unlock())) FAIL;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::ReadFromResource(const CImageData& Dest, const CTexture& Resource, UPTR ArraySlice, UPTR MipLevel, const Data::CBox* pRegion)
{
	n_assert_dbg(Resource.IsA<CD3D9Texture>());

	const CTextureDesc& Desc = Resource.GetDesc();
	UPTR Dims = Resource.GetDimensionCount();
	if (!Dest.pData || !Dims || MipLevel >= Desc.MipLevels || (Desc.Type == Texture_Cube && ArraySlice > 5)) FAIL;

	UINT Usage = ((const CD3D9Texture&)Resource).GetD3DUsage();
	const bool IsNonMappable = (((const CD3D9Texture&)Resource).GetD3DPool() == D3DPOOL_DEFAULT);
	if (IsNonMappable && !(Usage & D3DUSAGE_RENDERTARGET)) FAIL;

	D3DFORMAT D3DFormat = CD3D9DriverFactory::PixelFormatToD3DFormat(Desc.Format);

	// No format conversion for now, src & dest texel formats must match
	UPTR BPP = CD3D9DriverFactory::D3DFormatBitsPerPixel(D3DFormat);
	if (!BPP) FAIL;

	UPTR TotalSizeX = std::max<UPTR>(Desc.Width >> MipLevel, 1);
	UPTR TotalSizeY = std::max<UPTR>(Desc.Height >> MipLevel, 1);
	UPTR TotalSizeZ = std::max<UPTR>(Desc.Depth >> MipLevel, 1);

	CCopyImageParams Params;
	Params.BitsPerPixel = BPP;

	if (!CalcValidImageRegion(pRegion, Dims, TotalSizeX, TotalSizeY, TotalSizeZ,
							  Params.Offset[0], Params.Offset[1], Params.Offset[2],
							  Params.CopySize[0], Params.CopySize[1], Params.CopySize[2]))
	{
		OK;
	}

	CImageData SrcData;
	IDirect3DSurface9* pOffscreenSurf = nullptr;
	if (IsNonMappable)
	{
		IDirect3DSurface9* pSrcSurf = nullptr;
		if (Desc.Type == Texture_1D || Desc.Type == Texture_2D)
		{
			IDirect3DTexture9* pTex = ((const CD3D9Texture&)Resource).GetD3DTexture();
			if (FAILED(pTex->GetSurfaceLevel(MipLevel, &pSrcSurf)))  FAIL;
		}
		else if (Desc.Type == Texture_Cube)
		{
			IDirect3DCubeTexture9* pTex = ((const CD3D9Texture&)Resource).GetD3DCubeTexture();
			if (FAILED(pTex->GetCubeMapSurface(GetD3DCubeMapFace((ECubeMapFace)ArraySlice), MipLevel, &pSrcSurf))) FAIL;
		}
		else Sys::Error("CD3D9GPUDriver::ReadFromResource() > Unsupported non-mappable texture type\n");

		if (FAILED(pD3DDevice->CreateOffscreenPlainSurface(TotalSizeX, TotalSizeY, D3DFormat, D3DPOOL_SYSTEMMEM, &pOffscreenSurf, nullptr)))
		{
			pSrcSurf->Release();
			FAIL;
		}

		const bool Result = SUCCEEDED(pD3DDevice->GetRenderTargetData(pSrcSurf, pOffscreenSurf));
			
		pSrcSurf->Release();
			
		if (!Result)
		{
			pOffscreenSurf->Release();
			FAIL;
		}

		D3DLOCKED_RECT D3DRect;
		if (FAILED(pOffscreenSurf->LockRect(&D3DRect, nullptr, 0)))
		{
			pOffscreenSurf->Release();
			FAIL;
		}
		SrcData.pData = (char*)D3DRect.pBits;
		SrcData.RowPitch = D3DRect.Pitch;
		SrcData.SlicePitch = 0;
	}
	else
	{
		if (!MapResource(SrcData, Resource, Map_Read, ArraySlice, MipLevel)) FAIL;
	}

	Params.TotalSize[0] = TotalSizeX;
	Params.TotalSize[1] = TotalSizeY;

	UPTR ImageCopyFlags = CopyImage_AdjustSrc;
	if (CD3D9DriverFactory::D3DFormatBlockSize(D3DFormat) > 1)
		ImageCopyFlags |= CopyImage_BlockCompressed;
	if (Desc.Type == Texture_3D) ImageCopyFlags |= CopyImage_3DImage;

	CopyImage(SrcData, Dest, ImageCopyFlags, Params);

	bool Result;
	if (IsNonMappable)
	{
		Result = SUCCEEDED(pOffscreenSurf->UnlockRect());
		pOffscreenSurf->Release();
	}
	else
	{
		Result = UnmapResource(Resource, ArraySlice, MipLevel);
	}

	return Result;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::ReadFromResource(PTexture& Dest, const CRenderTarget& Resource, const Data::CRect* pRegion)
{
	// CreateOffscreenPlainSurface, GetRenderTargetData, see right above
	NOT_IMPLEMENTED;
	return false;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::WriteToResource(CVertexBuffer& Resource, const void* pData, UPTR Size, UPTR Offset)
{
	n_assert_dbg(Resource.IsA<CD3D9VertexBuffer>());
	const CD3D9VertexBuffer& VB9 = (const CD3D9VertexBuffer&)Resource;
	IDirect3DVertexBuffer9* pBuf = VB9.GetD3DBuffer();
	if (!pBuf || !pData) FAIL;

	UPTR BufferSize = VB9.GetSizeInBytes();
	UPTR RequestedSize = Size ? Size : BufferSize;
	UPTR SizeToCopy = std::min(RequestedSize, BufferSize - Offset);
	if (!SizeToCopy) OK;

	const int UpdateWhole = (!Offset && SizeToCopy == BufferSize);

	//???check both pointers to be align-16?
	UINT LockFlags = ((VB9.GetD3DUsage() & D3DUSAGE_DYNAMIC) && UpdateWhole) ? D3DLOCK_DISCARD : 0;
	char* pDest = nullptr;
	if (FAILED(pBuf->Lock(Offset, SizeToCopy, (void**)&pDest, LockFlags))) FAIL;
	std::memcpy(pDest, pData, SizeToCopy);
	if (FAILED(pBuf->Unlock())) FAIL;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::WriteToResource(CIndexBuffer& Resource, const void* pData, UPTR Size, UPTR Offset)
{
	n_assert_dbg(Resource.IsA<CD3D9IndexBuffer>());
	const CD3D9IndexBuffer& IB9 = (const CD3D9IndexBuffer&)Resource;

	IDirect3DIndexBuffer9* pBuf = IB9.GetD3DBuffer();
	if (!pBuf || !pData) FAIL;

	UPTR BufferSize = IB9.GetSizeInBytes();
	UPTR RequestedSize = Size ? Size : BufferSize;
	UPTR SizeToCopy = std::min(RequestedSize, BufferSize - Offset);
	if (!SizeToCopy) OK;

	const int UpdateWhole = (!Offset && SizeToCopy == BufferSize);

	//???check both pointers to be align-16?
	UINT LockFlags = ((IB9.GetD3DUsage() & D3DUSAGE_DYNAMIC) && UpdateWhole) ? D3DLOCK_DISCARD : 0;
	char* pDest = nullptr;
	if (FAILED(pBuf->Lock(Offset, SizeToCopy, (void**)&pDest, LockFlags))) FAIL;
	std::memcpy(pDest, pData, SizeToCopy);
	if (FAILED(pBuf->Unlock())) FAIL;

	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::WriteToResource(CTexture& Resource, const CImageData& SrcData, UPTR ArraySlice, UPTR MipLevel, const Data::CBox* pRegion)
{
	n_assert_dbg(Resource.IsA<CD3D9Texture>());

	const CTextureDesc& Desc = Resource.GetDesc();
	UPTR Dims = Resource.GetDimensionCount();
	if (!SrcData.pData || !Dims || MipLevel >= Desc.MipLevels || (Desc.Type == Texture_Cube && ArraySlice > 5)) FAIL;

	D3DFORMAT D3DFormat = CD3D9DriverFactory::PixelFormatToD3DFormat(Desc.Format);

	// No format conversion for now, src & dest texel formats must match
	UPTR BPP = CD3D9DriverFactory::D3DFormatBitsPerPixel(D3DFormat);
	if (!BPP) FAIL;

	UPTR TotalSizeX = std::max<UPTR>(Desc.Width >> MipLevel, 1);
	UPTR TotalSizeY = std::max<UPTR>(Desc.Height >> MipLevel, 1);
	UPTR TotalSizeZ = std::max<UPTR>(Desc.Depth >> MipLevel, 1);

	CCopyImageParams Params;
	Params.BitsPerPixel = BPP;

	UPTR OffsetX, OffsetY, SizeX, SizeY;
	if (!CalcValidImageRegion(pRegion, Dims, TotalSizeX, TotalSizeY, TotalSizeZ,
							  OffsetX, OffsetY, Params.Offset[2], SizeX, SizeY, Params.CopySize[2]))
	{
		OK;
	}

	CImageData DestData;

	const auto& D3D9Rsrc = static_cast<const CD3D9Texture&>(Resource);

	IDirect3DTexture9* pSrcTex = nullptr;
	IDirect3DSurface9* pSrcSurf = nullptr;
	IDirect3DSurface9* pDestSurf = nullptr;
	UINT Usage = D3D9Rsrc.GetD3DUsage();
	const bool IsNonMappable = (D3D9Rsrc.GetD3DPool() == D3DPOOL_DEFAULT && Usage != D3DUSAGE_DYNAMIC);
	if (IsNonMappable)
	{
		if (Desc.Type == Texture_1D || Desc.Type == Texture_2D)
		{
			IDirect3DTexture9* pTex = D3D9Rsrc.GetD3DTexture();
			if (FAILED(pTex->GetSurfaceLevel(MipLevel, &pDestSurf)))  FAIL;
		}
		else if (Desc.Type == Texture_Cube)
		{
			IDirect3DCubeTexture9* pTex = D3D9Rsrc.GetD3DCubeTexture();
			if (FAILED(pTex->GetCubeMapSurface(GetD3DCubeMapFace((ECubeMapFace)ArraySlice), MipLevel, &pDestSurf))) FAIL;
		}
		else Sys::Error("CD3D9GPUDriver::WriteToResource() > Unsupported non-mappable texture type\n");

		if (Usage & D3DUSAGE_RENDERTARGET)
		{
			if (FAILED(pD3DDevice->CreateOffscreenPlainSurface(TotalSizeX, TotalSizeY, D3DFormat, D3DPOOL_SYSTEMMEM, &pSrcSurf, nullptr)))
			{
				pDestSurf->Release();
				FAIL;
			}
		}
		else
		{
			if (FAILED(pD3DDevice->CreateTexture(TotalSizeX, TotalSizeY, 1, 0, D3DFormat, D3DPOOL_SYSTEMMEM, &pSrcTex, nullptr)))
			{
				pDestSurf->Release();
				FAIL;
			}
			if (FAILED(pSrcTex->GetSurfaceLevel(0, &pSrcSurf)))
			{
				pSrcTex->Release();
				pDestSurf->Release();
				FAIL;
			}
		}

		D3DLOCKED_RECT D3DRect;
		if (FAILED(pSrcSurf->LockRect(&D3DRect, nullptr, 0)))
		{
			pSrcSurf->Release();
			if (pSrcTex) pSrcTex->Release();
			pDestSurf->Release();
			FAIL;
		}
		DestData.pData = (char*)D3DRect.pBits;
		DestData.RowPitch = D3DRect.Pitch;
		DestData.SlicePitch = 0;
	}
	else
	{
		EResourceMapMode Mode;
		if (Usage & D3DUSAGE_DYNAMIC)
		{
			const bool UpdateWhole =
				!pRegion || (SizeX == TotalSizeX && (Dims < 2 || SizeY == TotalSizeY && (Dims < 3 || Params.CopySize[2] == TotalSizeZ)));
			Mode = UpdateWhole ? Map_WriteDiscard : Map_Write;
		}
		else Mode = Map_Write;

		if (!MapResource(DestData, Resource, Mode, ArraySlice, MipLevel)) FAIL;
	}

	Params.Offset[0] = OffsetX;
	Params.Offset[1] = OffsetY;
	Params.CopySize[0] = SizeX;
	Params.CopySize[1] = SizeY;
	Params.TotalSize[0] = TotalSizeX;
	Params.TotalSize[1] = TotalSizeY;

	UPTR ImageCopyFlags = CopyImage_AdjustDest;
	if (CD3D9DriverFactory::D3DFormatBlockSize(D3DFormat) > 1)
		ImageCopyFlags |= CopyImage_BlockCompressed;
	if (Desc.Type == Texture_3D)
		ImageCopyFlags |= CopyImage_3DImage;

	CopyImage(SrcData, DestData, ImageCopyFlags, Params);

	bool Result;
	if (IsNonMappable)
	{
		if (SUCCEEDED(pSrcSurf->UnlockRect()))
		{
			RECT r =
			{
				static_cast<LONG>(OffsetX),
				static_cast<LONG>(OffsetY),
				static_cast<LONG>(OffsetX + SizeX),
				static_cast<LONG>(OffsetY + SizeY)
			};
			POINT p = { static_cast<LONG>(OffsetX), static_cast<LONG>(OffsetY) };
			Result = SUCCEEDED(pD3DDevice->UpdateSurface(pSrcSurf, &r, pDestSurf, &p));
		}
		else Result = false;

		pDestSurf->Release();
		pSrcSurf->Release();
		if (pSrcTex) pSrcTex->Release();
	}
	else
	{
		Result = UnmapResource(Resource, ArraySlice, MipLevel);
	}

	return Result;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::BeginShaderConstants(CConstantBuffer& Buffer)
{
	n_assert_dbg(Buffer.IsA<CD3D9ConstantBuffer>());
	CD3D9ConstantBuffer& CB9 = static_cast<CD3D9ConstantBuffer&>(Buffer);
	CB9.OnBegin();
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::CommitShaderConstants(CConstantBuffer& Buffer)
{
	n_assert_dbg(Buffer.IsA<CD3D9ConstantBuffer>());
	CD3D9ConstantBuffer& CB9 = static_cast<CD3D9ConstantBuffer&>(Buffer);

	if (CB9.IsDirty())
	{
		// For now, the same CB can't be bound to different shader stages
		for (UPTR i = 0; i < CurrCB.size(); ++i)
		{
			CCBRec& Rec = CurrCB[i];
			CD3D9ConstantBuffer* pCurrCB = Rec.CB.Get();
			if (pCurrCB == &CB9)
			{
				if (CB9.IsDirtyFloat4()) Rec.ApplyFlags.Set(CB_ApplyFloat4);
				if (CB9.IsDirtyInt4()) Rec.ApplyFlags.Set(CB_ApplyInt4);
				if (CB9.IsDirtyBool()) Rec.ApplyFlags.Set(CB_ApplyBool);
				break;
			}
		}
	}

	CB9.OnCommit();
	OK;
}
//---------------------------------------------------------------------

PGPUFence CD3D9GPUDriver::CreateFence()
{
	NOT_IMPLEMENTED;
	return nullptr;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::SignalFence(IGPUFence& /*Fence*/)
{
	NOT_IMPLEMENTED;
	return false;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::IsRunningUnderGraphicsDebugger() const
{
	return D3DPERF_GetStatus() != 0;
}
//---------------------------------------------------------------------

int CD3D9GPUDriver::DebugBeginEvent(const wchar_t* pName) const
{
	return D3DPERF_BeginEvent(0xffffffff, pName);
}
//---------------------------------------------------------------------

int CD3D9GPUDriver::DebugEndEvent() const
{
	return D3DPERF_EndEvent();
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::DebugMarker(const wchar_t* pName) const
{
	D3DPERF_SetMarker(0xffffffff, pName);
}
//---------------------------------------------------------------------

D3DDEVTYPE CD3D9GPUDriver::GetD3DDriverType(EGPUDriverType DriverType)
{
	switch (DriverType)
	{
		case GPU_AutoSelect:	Sys::Error("CD3D9GPUDriver::GetD3DDriverType() > GPU_AutoSelect isn't an actual GPU driver type"); return D3DDEVTYPE_HAL;
		case GPU_Hardware:		return D3DDEVTYPE_HAL;
		case GPU_Reference:		return D3DDEVTYPE_REF;
		case GPU_Software:		return D3DDEVTYPE_SW;
		case GPU_Null:			return D3DDEVTYPE_NULLREF;
		default:				Sys::Error("CD3D9GPUDriver::GetD3DDriverType() > invalid GPU driver type"); return D3DDEVTYPE_HAL;
	};
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::GetUsagePool(UPTR InAccessFlags, DWORD& OutUsage, D3DPOOL& OutPool)
{
	Data::CFlags AccessFlags(InAccessFlags);
	if (AccessFlags.IsNot(Access_CPU_Write | Access_CPU_Read))
	{
		// No CPU access needed, use GPU memory
		// TODO: can use D3DPOOL_DEFAULT if DEM will manage reloading and updating
		//???does D3DPOOL_MANAGED provide full CPU and GPU access to the resource?
		OutPool = D3DPOOL_MANAGED;
		OutUsage = 0;
	}
	else if (InAccessFlags == (Access_GPU_Read | Access_CPU_Write))
	{
		// Special case - dynamic resources, frequently updateable from CPU side
		OutPool = D3DPOOL_DEFAULT;
		OutUsage = D3DUSAGE_DYNAMIC;
	}
	else if (AccessFlags.IsNot(Access_GPU_Write | Access_GPU_Read))
	{
		// No GPU access needed, system RAM resource
		OutPool = D3DPOOL_SYSTEMMEM;
		OutUsage = 0;
	}
	else FAIL; // Unsupported combination of access capabilities

	OK;
}
//---------------------------------------------------------------------

UINT CD3D9GPUDriver::GetD3DLockFlags(EResourceMapMode MapMode)
{
	switch (MapMode)
	{
		case Map_Read:				return D3DLOCK_READONLY;
		case Map_Write:				return 0;
		case Map_ReadWrite:			return 0;
		case Map_WriteDiscard:		return D3DLOCK_DISCARD;
		case Map_WriteNoOverwrite:	return D3DLOCK_NOOVERWRITE;
		default: Sys::Error("CD3D9GPUDriver::GetD3DLockFlags() > Invalid map mode\n"); return 0;
	}
}
//---------------------------------------------------------------------

D3DCUBEMAP_FACES CD3D9GPUDriver::GetD3DCubeMapFace(ECubeMapFace Face)
{
	switch (Face)
	{
		case CubeFace_PosX:	return D3DCUBEMAP_FACE_POSITIVE_X;
		case CubeFace_NegX:	return D3DCUBEMAP_FACE_NEGATIVE_X;
		case CubeFace_PosY:	return D3DCUBEMAP_FACE_POSITIVE_Y;
		case CubeFace_NegY:	return D3DCUBEMAP_FACE_NEGATIVE_Y;
		case CubeFace_PosZ:	return D3DCUBEMAP_FACE_POSITIVE_Z;
		case CubeFace_NegZ:	return D3DCUBEMAP_FACE_NEGATIVE_Z;
		default: Sys::Error("CD3D9GPUDriver::GetD3DCubeMapFace() > Invalid cubemap face\n"); return D3DCUBEMAP_FACE_FORCE_DWORD;
	}
}
//---------------------------------------------------------------------

D3DCMPFUNC CD3D9GPUDriver::GetD3DCmpFunc(ECmpFunc Func)
{
	switch (Func)
	{
		case Cmp_Never:			return D3DCMP_NEVER;
		case Cmp_Less:			return D3DCMP_LESS;
		case Cmp_LessEqual:		return D3DCMP_LESSEQUAL;
		case Cmp_Greater:		return D3DCMP_GREATER;
		case Cmp_GreaterEqual:	return D3DCMP_GREATEREQUAL;
		case Cmp_Equal:			return D3DCMP_EQUAL;
		case Cmp_NotEqual:		return D3DCMP_NOTEQUAL;
		case Cmp_Always:		return D3DCMP_ALWAYS;
		default: Sys::Error("CD3D9GPUDriver::GetD3DCmpFunc() > invalid function"); return D3DCMP_NEVER;
	}
}
//---------------------------------------------------------------------

D3DSTENCILOP CD3D9GPUDriver::GetD3DStencilOp(EStencilOp Operation)
{
	switch (Operation)
	{
		case StencilOp_Keep:	return D3DSTENCILOP_KEEP;
		case StencilOp_Zero:	return D3DSTENCILOP_ZERO;
		case StencilOp_Replace:	return D3DSTENCILOP_REPLACE;
		case StencilOp_Inc:		return D3DSTENCILOP_INCR;
		case StencilOp_IncSat:	return D3DSTENCILOP_INCRSAT;
		case StencilOp_Dec:		return D3DSTENCILOP_DECR;
		case StencilOp_DecSat:	return D3DSTENCILOP_DECRSAT;
		case StencilOp_Invert:	return D3DSTENCILOP_INVERT;
		default: Sys::Error("CD3D9GPUDriver::GetD3DStencilOp() > invalid operation"); return D3DSTENCILOP_KEEP;
	}
}
//---------------------------------------------------------------------

D3DBLEND CD3D9GPUDriver::GetD3DBlendArg(EBlendArg Arg)
{
	switch (Arg)
	{
		case BlendArg_Zero:				return D3DBLEND_ZERO;
		case BlendArg_One:				return D3DBLEND_ONE;
		case BlendArg_SrcColor:			return D3DBLEND_SRCCOLOR;
		case BlendArg_InvSrcColor:		return D3DBLEND_INVSRCCOLOR;
		//case BlendArg_Src1Color:		return D3D11_BLEND_SRC1_COLOR;
		//case BlendArg_InvSrc1Color:		return D3D11_BLEND_INV_SRC1_COLOR;
		case BlendArg_SrcAlpha:			return D3DBLEND_SRCALPHA;
		case BlendArg_SrcAlphaSat:		return D3DBLEND_SRCALPHASAT;
		case BlendArg_InvSrcAlpha:		return D3DBLEND_INVSRCALPHA;
		case BlendArg_Src1Alpha:		return D3DBLEND_BOTHSRCALPHA;
		case BlendArg_InvSrc1Alpha:		return D3DBLEND_BOTHINVSRCALPHA;
		case BlendArg_DestColor:		return D3DBLEND_DESTCOLOR;
		case BlendArg_InvDestColor:		return D3DBLEND_INVDESTCOLOR;
		case BlendArg_DestAlpha:		return D3DBLEND_DESTALPHA;
		case BlendArg_InvDestAlpha:		return D3DBLEND_INVDESTALPHA;
		case BlendArg_BlendFactor:		return D3DBLEND_BLENDFACTOR;
		case BlendArg_InvBlendFactor:	return D3DBLEND_INVBLENDFACTOR;
		default: Sys::Error("CD3D9GPUDriver::GetD3DStencilOp() > invalid argument"); return D3DBLEND_ZERO;
	}
}
//---------------------------------------------------------------------

D3DBLENDOP CD3D9GPUDriver::GetD3DBlendOp(EBlendOp Operation)
{
	switch (Operation)
	{
		case BlendOp_Add:		return D3DBLENDOP_ADD;
		case BlendOp_Sub:		return D3DBLENDOP_SUBTRACT;
		case BlendOp_RevSub:	return D3DBLENDOP_REVSUBTRACT;
		case BlendOp_Min:		return D3DBLENDOP_MIN;
		case BlendOp_Max:		return D3DBLENDOP_MAX;
		default: Sys::Error("CD3D9GPUDriver::GetD3DBlendOp() > invalid operation"); return D3DBLENDOP_ADD;
	}
}
//---------------------------------------------------------------------

D3DTEXTUREADDRESS CD3D9GPUDriver::GetD3DTexAddressMode(ETexAddressMode Mode)
{
	switch (Mode)
	{
		case TexAddr_Wrap:			return D3DTADDRESS_WRAP;
		case TexAddr_Mirror:		return D3DTADDRESS_MIRROR;
		case TexAddr_Clamp:			return D3DTADDRESS_CLAMP;
		case TexAddr_Border:		return D3DTADDRESS_BORDER;
		case TexAddr_MirrorOnce:	return D3DTADDRESS_MIRRORONCE;
		default: Sys::Error("CD3D9GPUDriver::GetD3DTexAddressMode() > invalid mode"); return D3DTADDRESS_WRAP;
	}
}
//---------------------------------------------------------------------

void CD3D9GPUDriver::GetD3DTexFilter(ETexFilter Filter, D3DTEXTUREFILTERTYPE& OutMin, D3DTEXTUREFILTERTYPE& OutMag, D3DTEXTUREFILTERTYPE& OutMip)
{
	switch (Filter)
	{
		case TexFilter_MinMagMip_Point:
			OutMin = D3DTEXF_POINT;
			OutMag = D3DTEXF_POINT;
			OutMip = D3DTEXF_POINT;
			return;
		case TexFilter_MinMag_Point_Mip_Linear:
			OutMin = D3DTEXF_POINT;
			OutMag = D3DTEXF_POINT;
			OutMip = D3DTEXF_LINEAR;
			return;
		case TexFilter_Min_Point_Mag_Linear_Mip_Point:
			OutMin = D3DTEXF_POINT;
			OutMag = D3DTEXF_LINEAR;
			OutMip = D3DTEXF_POINT;
			return;
		case TexFilter_Min_Point_MagMip_Linear:
			OutMin = D3DTEXF_POINT;
			OutMag = D3DTEXF_LINEAR;
			OutMip = D3DTEXF_LINEAR;
			return;
		case TexFilter_Min_Linear_MagMip_Point:
			OutMin = D3DTEXF_LINEAR;
			OutMag = D3DTEXF_POINT;
			OutMip = D3DTEXF_POINT;
			return;
		case TexFilter_Min_Linear_Mag_Point_Mip_Linear:
			OutMin = D3DTEXF_LINEAR;
			OutMag = D3DTEXF_POINT;
			OutMip = D3DTEXF_LINEAR;
			return;
		case TexFilter_MinMag_Linear_Mip_Point:
			OutMin = D3DTEXF_LINEAR;
			OutMag = D3DTEXF_LINEAR;
			OutMip = D3DTEXF_POINT;
			return;
		case TexFilter_MinMagMip_Linear:
			OutMin = D3DTEXF_LINEAR;
			OutMag = D3DTEXF_LINEAR;
			OutMip = D3DTEXF_LINEAR;
			return;
		case TexFilter_Anisotropic:
			OutMin = D3DTEXF_ANISOTROPIC;
			OutMag = D3DTEXF_ANISOTROPIC;
			OutMip = D3DTEXF_ANISOTROPIC;
			return;
		default: Sys::Error("CD3D9GPUDriver::GetD3DTexFilter() > invalid mode"); return;
	}
}
//---------------------------------------------------------------------

//???bool Windowed as parameter and re-check available MSAA on fullscreen transitions?
bool CD3D9GPUDriver::GetD3DMSAAParams(EMSAAQuality MSAA, D3DFORMAT Format, D3DMULTISAMPLE_TYPE& OutType, DWORD& OutQuality) const
{
#if DEM_RENDER_DEBUG
	OutType = D3DMULTISAMPLE_NONE;
	OutQuality = 0;
	OK;
#else
	switch (MSAA)
	{
		case MSAA_None:	OutType = D3DMULTISAMPLE_NONE; break;
		case MSAA_2x:	OutType = D3DMULTISAMPLE_2_SAMPLES; break;
		case MSAA_4x:	OutType = D3DMULTISAMPLE_4_SAMPLES; break;
		case MSAA_8x:	OutType = D3DMULTISAMPLE_8_SAMPLES; break;
	};

	DWORD QualLevels = 0;
	HRESULT hr = _DriverFactory->GetDirect3D9()->CheckDeviceMultiSampleType(AdapterID,
																			GetD3DDriverType(Type),
																			Format,
																			FALSE, // Windowed
																			OutType,
																			&QualLevels);
	if (hr == D3DERR_NOTAVAILABLE)
	{
		OutType = D3DMULTISAMPLE_NONE;
		OutQuality = 0;
		FAIL;
	}
	n_assert(SUCCEEDED(hr));

	OutQuality = QualLevels ? QualLevels - 1 : 0;

	OK;
#endif
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::OnOSWindowClosing(Events::CEventDispatcher* pDispatcher, const Events::CEventBase& Event)
{
	DEM::Sys::COSWindow* pWnd = (DEM::Sys::COSWindow*)pDispatcher;
	for (UPTR i = 0; i < SwapChains.size(); ++i)
	{
		CD3D9SwapChain& SC = SwapChains[i];
		if (SC.TargetWindow.Get() == pWnd)
		{
			DestroySwapChain(i);
			OK; // Only one swap chain is allowed for each window
		}
	}
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::OnOSWindowToggleFullscreen(Events::CEventDispatcher* pDispatcher, const Events::CEventBase& Event)
{
	DEM::Sys::COSWindow* pWnd = (DEM::Sys::COSWindow*)pDispatcher;
	for (UPTR i = 0; i < SwapChains.size(); ++i)
	{
		CD3D9SwapChain& SC = SwapChains[i];
		if (SC.TargetWindow.Get() == pWnd)
		{
			if (SC.IsFullscreen()) n_verify(SwitchToWindowed(i));
			else n_verify(SwitchToFullscreen(i));
			OK;
		}
	}
	OK;
}
//---------------------------------------------------------------------

bool CD3D9GPUDriver::OnOSWindowPaint(Events::CEventDispatcher* pDispatcher, const Events::CEventBase& Event)
{
#ifdef _DEBUG // Check that it is fullscreen and SC is implicit
	DEM::Sys::COSWindow* pWnd = (DEM::Sys::COSWindow*)pDispatcher;
	Sys::DbgOut("CD3D9GPUDriver::OnOSWindowPaint() from {}\n"_format(pWnd->GetTitle()));
	for (UPTR i = 0; i < SwapChains.size(); ++i)
	{
		CD3D9SwapChain& SC = SwapChains[i];
		if (SC.TargetWindow.Get() == pWnd)
		{
			n_assert(SC.IsFullscreen() && !SC.pSwapChain);
			break;
		}
	}
#endif

	n_assert_dbg(pD3DDevice);
	pD3DDevice->Present(nullptr, nullptr, nullptr, nullptr);
	OK;
}
//---------------------------------------------------------------------

}
