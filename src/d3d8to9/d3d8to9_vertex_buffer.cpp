/**
 * Copyright (C) 2015 Patrick Mours. All rights reserved.
 * License: https://github.com/crosire/d3d8to9#license
 */

#include "d3d8to9.hpp"
#include "d3d8to9_scale.hpp" // windowsloader

Direct3DVertexBuffer8::Direct3DVertexBuffer8(Direct3DDevice8 *Device, IDirect3DVertexBuffer9 *ProxyInterface) :
	Device(Device), ProxyInterface(ProxyInterface)
{
	Device->ProxyAddressLookupTable->SaveAddress(this, ProxyInterface);
}
Direct3DVertexBuffer8::~Direct3DVertexBuffer8()
{
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::QueryInterface(REFIID riid, void **ppvObj)
{
	if (ppvObj == nullptr)
		return E_POINTER;

	if (riid == __uuidof(IDirect3DVertexBuffer8) ||
		riid == __uuidof(IUnknown) ||
		riid == __uuidof(IDirect3DResource8))
	{
		AddRef();
		*ppvObj = static_cast<IDirect3DVertexBuffer8 *>(this);

		return S_OK;
	}

	const HRESULT hr = ProxyInterface->QueryInterface(ConvertREFIID(riid), ppvObj);
	if (SUCCEEDED(hr))
		GenericQueryInterface(riid, ppvObj, Device);

	return hr;
}
ULONG STDMETHODCALLTYPE Direct3DVertexBuffer8::AddRef()
{
	return ProxyInterface->AddRef();
}
ULONG STDMETHODCALLTYPE Direct3DVertexBuffer8::Release()
{
	return ProxyInterface->Release();
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::GetDevice(IDirect3DDevice8 **ppDevice)
{
	if (ppDevice == nullptr)
		return D3DERR_INVALIDCALL;

	Device->AddRef();
	*ppDevice = Device;

	return D3D_OK;
}
HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::SetPrivateData(REFGUID refguid, const void *pData, DWORD SizeOfData, DWORD Flags)
{
	return ProxyInterface->SetPrivateData(refguid, pData, SizeOfData, Flags);
}
HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::GetPrivateData(REFGUID refguid, void *pData, DWORD *pSizeOfData)
{
	return ProxyInterface->GetPrivateData(refguid, pData, pSizeOfData);
}
HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::FreePrivateData(REFGUID refguid)
{
	return ProxyInterface->FreePrivateData(refguid);
}
DWORD STDMETHODCALLTYPE Direct3DVertexBuffer8::SetPriority(DWORD PriorityNew)
{
	return ProxyInterface->SetPriority(PriorityNew);
}
DWORD STDMETHODCALLTYPE Direct3DVertexBuffer8::GetPriority()
{
	return ProxyInterface->GetPriority();
}
void STDMETHODCALLTYPE Direct3DVertexBuffer8::PreLoad()
{
	ProxyInterface->PreLoad();
}
D3DRESOURCETYPE STDMETHODCALLTYPE Direct3DVertexBuffer8::GetType()
{
	return D3DRTYPE_VERTEXBUFFER;
}

HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::Lock(UINT OffsetToLock, UINT SizeToLock, BYTE **ppbData, DWORD Flags)
{
	if ((Flags & D3DLOCK_DISCARD) != 0)
	{
		D3DVERTEXBUFFER_DESC desc;
		ProxyInterface->GetDesc(&desc);

		if ((desc.Usage & D3DUSAGE_DYNAMIC) == 0 ||
			(desc.Usage & D3DUSAGE_WRITEONLY) == 0)
		{
			Flags ^= D3DLOCK_DISCARD;
		}
	}

	// windowsloader: in wide screen, a write only dynamic buffer written through a copy of it, the
	// buffer locked whole (its locks inside another counted), the part written copied to it at the
	// last Unlock; the copy read at its draws (wl_rs_draw_begin)
	D3DVERTEXBUFFER_DESC Desc;
	if (wl_rs_wide() && ppbData != nullptr && (LockDepth > 0 || ((Flags & D3DLOCK_READONLY) == 0 && SUCCEEDED(ProxyInterface->GetDesc(&Desc)) &&
		(Desc.Usage & (D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY)) == (D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY))))
	{
		const UINT Size = LockDepth > 0 ? (UINT)Shadow.size() : Desc.Size;
		if (OffsetToLock >= Size)
			return D3DERR_INVALIDCALL;
		if (SizeToLock == 0 || OffsetToLock + SizeToLock > Size)
			SizeToLock = Size - OffsetToLock;
		if (LockDepth == 0)
		{
			void *Data = nullptr;
			const HRESULT hr = ProxyInterface->Lock(0, 0, &Data, Flags);
			if (FAILED(hr))
				return hr;
			if (Shadow.size() != Size)
				Shadow.assign(Size, 0);
			Locked = static_cast<BYTE *>(Data);
			DirtyBegin = OffsetToLock, DirtyEnd = OffsetToLock + SizeToLock;
		}
		else
		{
			DirtyBegin = OffsetToLock < DirtyBegin ? OffsetToLock : DirtyBegin;
			DirtyEnd = OffsetToLock + SizeToLock > DirtyEnd ? OffsetToLock + SizeToLock : DirtyEnd;
		}
		LockDepth++;
		*ppbData = Shadow.data() + OffsetToLock;
		return D3D_OK;
	}

	return ProxyInterface->Lock(OffsetToLock, SizeToLock, reinterpret_cast<void **>(ppbData), Flags);
}
HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::Unlock()
{
	if (LockDepth > 0) // windowsloader
	{
		if (--LockDepth > 0)
			return D3D_OK;
		memcpy(Locked + DirtyBegin, Shadow.data() + DirtyBegin, DirtyEnd - DirtyBegin);
		Locked = nullptr;
	}
	return ProxyInterface->Unlock();
}
HRESULT STDMETHODCALLTYPE Direct3DVertexBuffer8::GetDesc(D3DVERTEXBUFFER_DESC *pDesc)
{
	return ProxyInterface->GetDesc(pDesc);
}
