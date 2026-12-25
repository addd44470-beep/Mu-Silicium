/*
 * lapis_vkd3d_backend.cpp -- Zero-DXGI vkd3d-proton backend DLL for lapis_umd12.dll.
 *
 * Calls vkd3d_create_instance() + vkd3d_create_device() directly with a dummy
 * IDXGIAdapter1 parent stub so this DLL has ZERO imports of dxgi.dll or d3d12.dll.
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <dxgi1_4.h>
#include <d3d12.h>
#include <cstdio>
#include <cstring>
#include <mutex>

extern "C" {
#include "vkd3d.h"
}
#include "lapis_vkd3d_backend.h"

namespace {

static std::mutex g_initMutex;
static struct vkd3d_instance *g_vkd3dInstance = nullptr;
static char g_adapterDesc[128] = "Lenovo TB520FU Adreno 750";

class LapisDummyAdapter final : public IDXGIAdapter1 {
public:
    LapisDummyAdapter() {
        std::memset(&m_desc, 0, sizeof(m_desc));
        wcscpy_s(m_desc.Description, L"Lenovo TB520FU Adreno 750");
        m_desc.VendorId = 0x5143u;
        m_desc.DeviceId = 0x0750u;
        m_desc.DedicatedVideoMemory = 4ull * 1024ull * 1024ull * 1024ull;
        m_desc.SharedSystemMemory   = 4ull * 1024ull * 1024ull * 1024ull;
        m_desc.AdapterLuid.LowPart  = 0x0750u;
        m_desc.AdapterLuid.HighPart = 0;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (IsEqualGUID(riid, IID_IUnknown) ||
            IsEqualGUID(riid, IID_IDXGIObject) ||
            IsEqualGUID(riid, IID_IDXGIAdapter) ||
            IsEqualGUID(riid, IID_IDXGIAdapter1)) {
            *ppv = static_cast<IDXGIAdapter1 *>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override  { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT *, void *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID, void **ppParent) override {
        if (ppParent) *ppParent = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE EnumOutputs(UINT, IDXGIOutput **ppOutput) override {
        if (ppOutput) *ppOutput = nullptr;
        return DXGI_ERROR_NOT_FOUND;
    }

    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_ADAPTER_DESC *pDesc) override {
        if (!pDesc) return E_INVALIDARG;
        std::memcpy(pDesc, &m_desc, sizeof(*pDesc));
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE CheckInterfaceSupport(REFGUID, LARGE_INTEGER *pUMDVersion) override {
        if (pUMDVersion) pUMDVersion->QuadPart = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_ADAPTER_DESC1 *pDesc) override {
        if (!pDesc) return E_INVALIDARG;
        *pDesc = m_desc;
        return S_OK;
    }

private:
    DXGI_ADAPTER_DESC1 m_desc;
};

static LapisDummyAdapter g_dummyAdapter;

static HRESULT EnsureInstanceLocked()
{
    if (g_vkd3dInstance) return S_OK;

    struct vkd3d_instance_create_info info;
    std::memset(&info, 0, sizeof(info));
    info.type = VKD3D_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pfn_signal_event = [](HANDLE ev) -> HRESULT {
        return SetEvent(ev) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    };
    info.wchar_size = sizeof(wchar_t);

    return vkd3d_create_instance(&info, &g_vkd3dInstance);
}

static inline ID3D12Device *AsDev(LapisVkd3dDevice *p)               { return reinterpret_cast<ID3D12Device *>(p); }
static inline ID3D12CommandQueue *AsQ(LapisVkd3dQueue *p)            { return reinterpret_cast<ID3D12CommandQueue *>(p); }
static inline ID3D12CommandAllocator *AsAlloc(LapisVkd3dAllocator *p){ return reinterpret_cast<ID3D12CommandAllocator *>(p); }
static inline ID3D12GraphicsCommandList *AsCL(LapisVkd3dCmdList *p)  { return reinterpret_cast<ID3D12GraphicsCommandList *>(p); }
static inline ID3D12Fence *AsFence(LapisVkd3dFence *p)               { return reinterpret_cast<ID3D12Fence *>(p); }
static inline ID3D12Heap *AsHeap(LapisVkd3dHeap *p)                  { return reinterpret_cast<ID3D12Heap *>(p); }
static inline ID3D12Resource *AsRes(LapisVkd3dResource *p)           { return reinterpret_cast<ID3D12Resource *>(p); }
static inline ID3D12DescriptorHeap *AsDH(LapisVkd3dDescHeap *p)      { return reinterpret_cast<ID3D12DescriptorHeap *>(p); }
static inline ID3D12RootSignature *AsRS(LapisVkd3dRootSig *p)        { return reinterpret_cast<ID3D12RootSignature *>(p); }
static inline ID3D12PipelineState *AsPSO(LapisVkd3dPso *p)           { return reinterpret_cast<ID3D12PipelineState *>(p); }

static inline D3D12_CPU_DESCRIPTOR_HANDLE CpuH(uint64_t ptr) {
    D3D12_CPU_DESCRIPTOR_HANDLE h;
    h.ptr = static_cast<SIZE_T>(ptr);
    return h;
}
static inline D3D12_GPU_DESCRIPTOR_HANDLE GpuH(uint64_t ptr) {
    D3D12_GPU_DESCRIPTOR_HANDLE h;
    h.ptr = static_cast<UINT64>(ptr);
    return h;
}

} // namespace

extern "C" {

HRESULT LapisVkd3d_CreateDevice(LapisVkd3dDevice **outDev)
{
    if (!outDev) return E_INVALIDARG;
    *outDev = nullptr;

    std::lock_guard<std::mutex> lock(g_initMutex);
    HRESULT hr = EnsureInstanceLocked();
    if (FAILED(hr)) return hr;

    struct vkd3d_device_create_info devInfo;
    std::memset(&devInfo, 0, sizeof(devInfo));
    devInfo.type = VKD3D_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    devInfo.minimum_feature_level = D3D_FEATURE_LEVEL_12_0;
    devInfo.instance = g_vkd3dInstance;
    devInfo.parent = static_cast<IUnknown *>(&g_dummyAdapter);

    ID3D12Device *dev = nullptr;
    hr = vkd3d_create_device(&devInfo, IID_ID3D12Device, reinterpret_cast<void **>(&dev));
    if (FAILED(hr) || !dev) return FAILED(hr) ? hr : E_FAIL;

    *outDev = reinterpret_cast<LapisVkd3dDevice *>(dev);
    return S_OK;
}

void LapisVkd3d_DestroyDevice(LapisVkd3dDevice *dev)
{
    if (dev) AsDev(dev)->Release();
}

HRESULT LapisVkd3d_GetDeviceInfo(LapisVkd3dDevice *dev, char *descUtf8, uint32_t descCap)
{
    if (!dev || !descUtf8 || descCap == 0) return E_INVALIDARG;
    std::snprintf(descUtf8, descCap, "%s (vkd3d-proton Turnip)", g_adapterDesc);
    return S_OK;
}

/* Queue */
HRESULT LapisVkd3d_CreateCommandQueue(LapisVkd3dDevice *dev, const void *d3d12QueueDesc, LapisVkd3dQueue **outQ)
{
    if (!dev || !d3d12QueueDesc || !outQ) return E_INVALIDARG;
    ID3D12CommandQueue *q = nullptr;
    HRESULT hr = AsDev(dev)->CreateCommandQueue(
        reinterpret_cast<const D3D12_COMMAND_QUEUE_DESC *>(d3d12QueueDesc),
        IID_ID3D12CommandQueue, reinterpret_cast<void **>(&q));
    if (SUCCEEDED(hr)) *outQ = reinterpret_cast<LapisVkd3dQueue *>(q);
    return hr;
}

void LapisVkd3d_DestroyCommandQueue(LapisVkd3dQueue *q)
{
    if (q) AsQ(q)->Release();
}

void LapisVkd3d_ExecuteCommandLists(LapisVkd3dQueue *q, uint32_t count, LapisVkd3dCmdList *const *lists)
{
    if (!q || !lists || count == 0) return;
    AsQ(q)->ExecuteCommandLists(count, reinterpret_cast<ID3D12CommandList *const *>(lists));
}

HRESULT LapisVkd3d_QueueSignal(LapisVkd3dQueue *q, LapisVkd3dFence *fence, uint64_t value)
{
    if (!q || !fence) return E_INVALIDARG;
    return AsQ(q)->Signal(AsFence(fence), value);
}

HRESULT LapisVkd3d_QueueWait(LapisVkd3dQueue *q, LapisVkd3dFence *fence, uint64_t value)
{
    if (!q || !fence) return E_INVALIDARG;
    return AsQ(q)->Wait(AsFence(fence), value);
}

/* Fence */
HRESULT LapisVkd3d_CreateFence(LapisVkd3dDevice *dev, uint64_t initialValue, uint32_t flags, LapisVkd3dFence **outFence)
{
    if (!dev || !outFence) return E_INVALIDARG;
    ID3D12Fence *f = nullptr;
    HRESULT hr = AsDev(dev)->CreateFence(initialValue, static_cast<D3D12_FENCE_FLAGS>(flags),
                                         IID_ID3D12Fence, reinterpret_cast<void **>(&f));
    if (SUCCEEDED(hr)) *outFence = reinterpret_cast<LapisVkd3dFence *>(f);
    return hr;
}

void LapisVkd3d_DestroyFence(LapisVkd3dFence *fence)
{
    if (fence) AsFence(fence)->Release();
}

uint64_t LapisVkd3d_GetFenceCompletedValue(LapisVkd3dFence *fence)
{
    return fence ? AsFence(fence)->GetCompletedValue() : 0ull;
}

HRESULT LapisVkd3d_SetFenceEventOnCompletion(LapisVkd3dFence *fence, uint64_t value, void *hEvent)
{
    if (!fence) return E_INVALIDARG;
    return AsFence(fence)->SetEventOnCompletion(value, static_cast<HANDLE>(hEvent));
}

HRESULT LapisVkd3d_SignalFence(LapisVkd3dFence *fence, uint64_t value)
{
    if (!fence) return E_INVALIDARG;
    return AsFence(fence)->Signal(value);
}

/* Allocator & CommandList */
HRESULT LapisVkd3d_CreateCommandAllocator(LapisVkd3dDevice *dev, uint32_t listType, LapisVkd3dAllocator **outAlloc)
{
    if (!dev || !outAlloc) return E_INVALIDARG;
    ID3D12CommandAllocator *a = nullptr;
    HRESULT hr = AsDev(dev)->CreateCommandAllocator(
        static_cast<D3D12_COMMAND_LIST_TYPE>(listType),
        IID_ID3D12CommandAllocator, reinterpret_cast<void **>(&a));
    if (SUCCEEDED(hr)) *outAlloc = reinterpret_cast<LapisVkd3dAllocator *>(a);
    return hr;
}

void LapisVkd3d_DestroyCommandAllocator(LapisVkd3dAllocator *alloc)
{
    if (alloc) AsAlloc(alloc)->Release();
}

HRESULT LapisVkd3d_ResetCommandAllocator(LapisVkd3dAllocator *alloc)
{
    return alloc ? AsAlloc(alloc)->Reset() : E_INVALIDARG;
}

HRESULT LapisVkd3d_CreateCommandList(LapisVkd3dDevice *dev, uint32_t nodeMask, uint32_t listType, LapisVkd3dAllocator *alloc, LapisVkd3dPso *initPso, LapisVkd3dCmdList **outList)
{
    if (!dev || !alloc || !outList) return E_INVALIDARG;
    ID3D12GraphicsCommandList *cl = nullptr;
    HRESULT hr = AsDev(dev)->CreateCommandList(
        nodeMask, static_cast<D3D12_COMMAND_LIST_TYPE>(listType),
        AsAlloc(alloc), AsPSO(initPso),
        IID_ID3D12GraphicsCommandList, reinterpret_cast<void **>(&cl));
    if (SUCCEEDED(hr)) *outList = reinterpret_cast<LapisVkd3dCmdList *>(cl);
    return hr;
}

void LapisVkd3d_DestroyCommandList(LapisVkd3dCmdList *list)
{
    if (list) AsCL(list)->Release();
}

HRESULT LapisVkd3d_ResetCommandList(LapisVkd3dCmdList *list, LapisVkd3dAllocator *alloc, LapisVkd3dPso *initPso)
{
    if (!list || !alloc) return E_INVALIDARG;
    return AsCL(list)->Reset(AsAlloc(alloc), AsPSO(initPso));
}

HRESULT LapisVkd3d_CloseCommandList(LapisVkd3dCmdList *list)
{
    return list ? AsCL(list)->Close() : E_INVALIDARG;
}

/* Heap & Resource */
HRESULT LapisVkd3d_CreateHeap(LapisVkd3dDevice *dev, const void *d3d12HeapDesc, LapisVkd3dHeap **outHeap)
{
    if (!dev || !d3d12HeapDesc || !outHeap) return E_INVALIDARG;
    ID3D12Heap *h = nullptr;
    HRESULT hr = AsDev(dev)->CreateHeap(
        reinterpret_cast<const D3D12_HEAP_DESC *>(d3d12HeapDesc),
        IID_ID3D12Heap, reinterpret_cast<void **>(&h));
    if (SUCCEEDED(hr)) *outHeap = reinterpret_cast<LapisVkd3dHeap *>(h);
    return hr;
}

void LapisVkd3d_DestroyHeap(LapisVkd3dHeap *heap)
{
    if (heap) AsHeap(heap)->Release();
}

HRESULT LapisVkd3d_CreateCommittedResource(LapisVkd3dDevice *dev, const void *heapProps, uint32_t heapFlags, const void *resDesc, uint32_t initState, const void *clearVal, LapisVkd3dResource **outRes)
{
    if (!dev || !heapProps || !resDesc || !outRes) return E_INVALIDARG;
    ID3D12Resource *r = nullptr;
    HRESULT hr = AsDev(dev)->CreateCommittedResource(
        reinterpret_cast<const D3D12_HEAP_PROPERTIES *>(heapProps),
        static_cast<D3D12_HEAP_FLAGS>(heapFlags),
        reinterpret_cast<const D3D12_RESOURCE_DESC *>(resDesc),
        static_cast<D3D12_RESOURCE_STATES>(initState),
        reinterpret_cast<const D3D12_CLEAR_VALUE *>(clearVal),
        IID_ID3D12Resource, reinterpret_cast<void **>(&r));
    if (SUCCEEDED(hr)) *outRes = reinterpret_cast<LapisVkd3dResource *>(r);
    return hr;
}

HRESULT LapisVkd3d_CreatePlacedResource(LapisVkd3dDevice *dev, LapisVkd3dHeap *heap, uint64_t heapOffset, const void *resDesc, uint32_t initState, const void *clearVal, LapisVkd3dResource **outRes)
{
    if (!dev || !heap || !resDesc || !outRes) return E_INVALIDARG;
    ID3D12Resource *r = nullptr;
    HRESULT hr = AsDev(dev)->CreatePlacedResource(
        AsHeap(heap), heapOffset,
        reinterpret_cast<const D3D12_RESOURCE_DESC *>(resDesc),
        static_cast<D3D12_RESOURCE_STATES>(initState),
        reinterpret_cast<const D3D12_CLEAR_VALUE *>(clearVal),
        IID_ID3D12Resource, reinterpret_cast<void **>(&r));
    if (SUCCEEDED(hr)) *outRes = reinterpret_cast<LapisVkd3dResource *>(r);
    return hr;
}

void LapisVkd3d_DestroyResource(LapisVkd3dResource *res)
{
    if (res) AsRes(res)->Release();
}

HRESULT LapisVkd3d_MapResource(LapisVkd3dResource *res, uint32_t subresource, const void *readRange, void **outPtr)
{
    if (!res) return E_INVALIDARG;
    return AsRes(res)->Map(subresource, reinterpret_cast<const D3D12_RANGE *>(readRange), outPtr);
}

void LapisVkd3d_UnmapResource(LapisVkd3dResource *res, uint32_t subresource, const void *writtenRange)
{
    if (res) AsRes(res)->Unmap(subresource, reinterpret_cast<const D3D12_RANGE *>(writtenRange));
}

uint64_t LapisVkd3d_GetResourceGPUVA(LapisVkd3dResource *res)
{
    return res ? AsRes(res)->GetGPUVirtualAddress() : 0ull;
}

/* DescriptorHeap & Views */
HRESULT LapisVkd3d_CreateDescriptorHeap(LapisVkd3dDevice *dev, const void *desc, LapisVkd3dDescHeap **outHeap)
{
    if (!dev || !desc || !outHeap) return E_INVALIDARG;
    ID3D12DescriptorHeap *dh = nullptr;
    HRESULT hr = AsDev(dev)->CreateDescriptorHeap(
        reinterpret_cast<const D3D12_DESCRIPTOR_HEAP_DESC *>(desc),
        IID_ID3D12DescriptorHeap, reinterpret_cast<void **>(&dh));
    if (SUCCEEDED(hr)) *outHeap = reinterpret_cast<LapisVkd3dDescHeap *>(dh);
    return hr;
}

void LapisVkd3d_DestroyDescriptorHeap(LapisVkd3dDescHeap *heap)
{
    if (heap) AsDH(heap)->Release();
}

uint32_t LapisVkd3d_GetDescriptorIncrementSize(LapisVkd3dDevice *dev, uint32_t type)
{
    return dev ? AsDev(dev)->GetDescriptorHandleIncrementSize(static_cast<D3D12_DESCRIPTOR_HEAP_TYPE>(type)) : 0u;
}

uint64_t LapisVkd3d_GetCPUDescriptorHandleForHeapStart(LapisVkd3dDescHeap *heap)
{
    if (!heap) return 0ull;
    D3D12_CPU_DESCRIPTOR_HANDLE h;
    h.ptr = 0;
    AsDH(heap)->GetCPUDescriptorHandleForHeapStart(&h);
    return static_cast<uint64_t>(h.ptr);
}

uint64_t LapisVkd3d_GetGPUDescriptorHandleForHeapStart(LapisVkd3dDescHeap *heap)
{
    if (!heap) return 0ull;
    D3D12_GPU_DESCRIPTOR_HANDLE h;
    h.ptr = 0;
    AsDH(heap)->GetGPUDescriptorHandleForHeapStart(&h);
    return static_cast<uint64_t>(h.ptr);
}

void LapisVkd3d_CreateRTV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, const void *rtvDesc, uint64_t cpuHandle)
{
    if (!dev) return;
    AsDev(dev)->CreateRenderTargetView(AsRes(res), reinterpret_cast<const D3D12_RENDER_TARGET_VIEW_DESC *>(rtvDesc), CpuH(cpuHandle));
}

void LapisVkd3d_CreateDSV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, const void *dsvDesc, uint64_t cpuHandle)
{
    if (!dev) return;
    AsDev(dev)->CreateDepthStencilView(AsRes(res), reinterpret_cast<const D3D12_DEPTH_STENCIL_VIEW_DESC *>(dsvDesc), CpuH(cpuHandle));
}

void LapisVkd3d_CreateSRV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, const void *srvDesc, uint64_t cpuHandle)
{
    if (!dev) return;
    AsDev(dev)->CreateShaderResourceView(AsRes(res), reinterpret_cast<const D3D12_SHADER_RESOURCE_VIEW_DESC *>(srvDesc), CpuH(cpuHandle));
}

void LapisVkd3d_CreateUAV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, LapisVkd3dResource *counter, const void *uavDesc, uint64_t cpuHandle)
{
    if (!dev) return;
    AsDev(dev)->CreateUnorderedAccessView(AsRes(res), AsRes(counter), reinterpret_cast<const D3D12_UNORDERED_ACCESS_VIEW_DESC *>(uavDesc), CpuH(cpuHandle));
}

void LapisVkd3d_CreateCBV(LapisVkd3dDevice *dev, const void *cbvDesc, uint64_t cpuHandle)
{
    if (!dev) return;
    AsDev(dev)->CreateConstantBufferView(reinterpret_cast<const D3D12_CONSTANT_BUFFER_VIEW_DESC *>(cbvDesc), CpuH(cpuHandle));
}

void LapisVkd3d_CreateSampler(LapisVkd3dDevice *dev, const void *samplerDesc, uint64_t cpuHandle)
{
    if (!dev || !samplerDesc) return;
    AsDev(dev)->CreateSampler(reinterpret_cast<const D3D12_SAMPLER_DESC *>(samplerDesc), CpuH(cpuHandle));
}

void LapisVkd3d_CopyDescriptorsSimple(LapisVkd3dDevice *dev, uint32_t num, uint64_t dstStart, uint64_t srcStart, uint32_t type)
{
    if (!dev) return;
    AsDev(dev)->CopyDescriptorsSimple(num, CpuH(dstStart), CpuH(srcStart), static_cast<D3D12_DESCRIPTOR_HEAP_TYPE>(type));
}

/* RootSignature & PSO */
HRESULT LapisVkd3d_CreateRootSignature(LapisVkd3dDevice *dev, uint32_t nodeMask, const void *blob, size_t blobBytes, LapisVkd3dRootSig **outSig)
{
    if (!dev || !blob || !outSig) return E_INVALIDARG;
    ID3D12RootSignature *rs = nullptr;
    HRESULT hr = AsDev(dev)->CreateRootSignature(nodeMask, blob, blobBytes,
                                                 IID_ID3D12RootSignature, reinterpret_cast<void **>(&rs));
    if (SUCCEEDED(hr)) *outSig = reinterpret_cast<LapisVkd3dRootSig *>(rs);
    return hr;
}

void LapisVkd3d_DestroyRootSignature(LapisVkd3dRootSig *sig)
{
    if (sig) AsRS(sig)->Release();
}

HRESULT LapisVkd3d_CreateGraphicsPSO(LapisVkd3dDevice *dev, const void *psoDesc, LapisVkd3dPso **outPso)
{
    if (!dev || !psoDesc || !outPso) return E_INVALIDARG;
    ID3D12PipelineState *pso = nullptr;
    HRESULT hr = AsDev(dev)->CreateGraphicsPipelineState(
        reinterpret_cast<const D3D12_GRAPHICS_PIPELINE_STATE_DESC *>(psoDesc),
        IID_ID3D12PipelineState, reinterpret_cast<void **>(&pso));
    if (SUCCEEDED(hr)) *outPso = reinterpret_cast<LapisVkd3dPso *>(pso);
    return hr;
}

HRESULT LapisVkd3d_CreateComputePSO(LapisVkd3dDevice *dev, const void *psoDesc, LapisVkd3dPso **outPso)
{
    if (!dev || !psoDesc || !outPso) return E_INVALIDARG;
    ID3D12PipelineState *pso = nullptr;
    HRESULT hr = AsDev(dev)->CreateComputePipelineState(
        reinterpret_cast<const D3D12_COMPUTE_PIPELINE_STATE_DESC *>(psoDesc),
        IID_ID3D12PipelineState, reinterpret_cast<void **>(&pso));
    if (SUCCEEDED(hr)) *outPso = reinterpret_cast<LapisVkd3dPso *>(pso);
    return hr;
}

void LapisVkd3d_DestroyPSO(LapisVkd3dPso *pso)
{
    if (pso) AsPSO(pso)->Release();
}

/* CommandList Recording */
void LapisVkd3d_CmdResourceBarrier(LapisVkd3dCmdList *list, uint32_t count, const void *barriers)
{
    if (list && barriers && count)
        AsCL(list)->ResourceBarrier(count, reinterpret_cast<const D3D12_RESOURCE_BARRIER *>(barriers));
}

void LapisVkd3d_CmdClearRTV(LapisVkd3dCmdList *list, uint64_t rtvHandle, const float rgba[4], uint32_t numRects, const void *rects)
{
    if (list && rgba)
        AsCL(list)->ClearRenderTargetView(CpuH(rtvHandle), rgba, numRects, reinterpret_cast<const D3D12_RECT *>(rects));
}

void LapisVkd3d_CmdClearDSV(LapisVkd3dCmdList *list, uint64_t dsvHandle, uint32_t clearFlags, float depth, uint8_t stencil, uint32_t numRects, const void *rects)
{
    if (list)
        AsCL(list)->ClearDepthStencilView(CpuH(dsvHandle), static_cast<D3D12_CLEAR_FLAGS>(clearFlags), depth, stencil, numRects, reinterpret_cast<const D3D12_RECT *>(rects));
}

void LapisVkd3d_CmdOMSetRenderTargets(LapisVkd3dCmdList *list, uint32_t numRtvs, const uint64_t *rtvHandles, int rtsSingleRange, const uint64_t *dsvHandle)
{
    if (!list) return;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvs[8];
    if (numRtvs > 8) numRtvs = 8;
    for (uint32_t i = 0; i < numRtvs; ++i) rtvs[i] = CpuH(rtvHandles ? rtvHandles[i] : 0ull);
    D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHandle ? CpuH(*dsvHandle) : CpuH(0ull);
    AsCL(list)->OMSetRenderTargets(numRtvs, numRtvs ? rtvs : nullptr, rtsSingleRange ? TRUE : FALSE, dsvHandle ? &dsv : nullptr);
}

void LapisVkd3d_CmdRSSetViewports(LapisVkd3dCmdList *list, uint32_t num, const void *viewports)
{
    if (list && viewports && num)
        AsCL(list)->RSSetViewports(num, reinterpret_cast<const D3D12_VIEWPORT *>(viewports));
}

void LapisVkd3d_CmdRSSetScissorRects(LapisVkd3dCmdList *list, uint32_t num, const void *rects)
{
    if (list && rects && num)
        AsCL(list)->RSSetScissorRects(num, reinterpret_cast<const D3D12_RECT *>(rects));
}

void LapisVkd3d_CmdIASetPrimitiveTopology(LapisVkd3dCmdList *list, uint32_t topo)
{
    if (list) AsCL(list)->IASetPrimitiveTopology(static_cast<D3D12_PRIMITIVE_TOPOLOGY>(topo));
}

void LapisVkd3d_CmdIASetVertexBuffers(LapisVkd3dCmdList *list, uint32_t startSlot, uint32_t numViews, const void *views)
{
    if (list && views && numViews)
        AsCL(list)->IASetVertexBuffers(startSlot, numViews, reinterpret_cast<const D3D12_VERTEX_BUFFER_VIEW *>(views));
}

void LapisVkd3d_CmdIASetIndexBuffer(LapisVkd3dCmdList *list, const void *view)
{
    if (list) AsCL(list)->IASetIndexBuffer(reinterpret_cast<const D3D12_INDEX_BUFFER_VIEW *>(view));
}

void LapisVkd3d_CmdSetPipelineState(LapisVkd3dCmdList *list, LapisVkd3dPso *pso)
{
    if (list) AsCL(list)->SetPipelineState(AsPSO(pso));
}

void LapisVkd3d_CmdSetGraphicsRootSignature(LapisVkd3dCmdList *list, LapisVkd3dRootSig *sig)
{
    if (list) AsCL(list)->SetGraphicsRootSignature(AsRS(sig));
}

void LapisVkd3d_CmdSetComputeRootSignature(LapisVkd3dCmdList *list, LapisVkd3dRootSig *sig)
{
    if (list) AsCL(list)->SetComputeRootSignature(AsRS(sig));
}

void LapisVkd3d_CmdSetDescriptorHeaps(LapisVkd3dCmdList *list, uint32_t num, LapisVkd3dDescHeap *const *heaps)
{
    if (list && heaps && num)
        AsCL(list)->SetDescriptorHeaps(num, reinterpret_cast<ID3D12DescriptorHeap *const *>(heaps));
}

void LapisVkd3d_CmdSetGraphicsRootDescriptorTable(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t baseGpuHandle)
{
    if (list) AsCL(list)->SetGraphicsRootDescriptorTable(paramIdx, GpuH(baseGpuHandle));
}

void LapisVkd3d_CmdSetComputeRootDescriptorTable(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t baseGpuHandle)
{
    if (list) AsCL(list)->SetComputeRootDescriptorTable(paramIdx, GpuH(baseGpuHandle));
}

void LapisVkd3d_CmdSetGraphicsRoot32BitConstants(LapisVkd3dCmdList *list, uint32_t paramIdx, uint32_t num32BitVals, const void *srcData, uint32_t destOffset)
{
    if (list && srcData) AsCL(list)->SetGraphicsRoot32BitConstants(paramIdx, num32BitVals, srcData, destOffset);
}

void LapisVkd3d_CmdSetComputeRoot32BitConstants(LapisVkd3dCmdList *list, uint32_t paramIdx, uint32_t num32BitVals, const void *srcData, uint32_t destOffset)
{
    if (list && srcData) AsCL(list)->SetComputeRoot32BitConstants(paramIdx, num32BitVals, srcData, destOffset);
}

void LapisVkd3d_CmdSetGraphicsRootCBV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA)
{
    if (list) AsCL(list)->SetGraphicsRootConstantBufferView(paramIdx, gpuVA);
}

void LapisVkd3d_CmdSetComputeRootCBV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA)
{
    if (list) AsCL(list)->SetComputeRootConstantBufferView(paramIdx, gpuVA);
}

void LapisVkd3d_CmdDrawInstanced(LapisVkd3dCmdList *list, uint32_t vertCount, uint32_t instCount, uint32_t startVert, uint32_t startInst)
{
    if (list) AsCL(list)->DrawInstanced(vertCount, instCount, startVert, startInst);
}

void LapisVkd3d_CmdDrawIndexedInstanced(LapisVkd3dCmdList *list, uint32_t idxCount, uint32_t instCount, uint32_t startIdx, int32_t baseVert, uint32_t startInst)
{
    if (list) AsCL(list)->DrawIndexedInstanced(idxCount, instCount, startIdx, baseVert, startInst);
}

void LapisVkd3d_CmdDispatch(LapisVkd3dCmdList *list, uint32_t x, uint32_t y, uint32_t z)
{
    if (list) AsCL(list)->Dispatch(x, y, z);
}

void LapisVkd3d_CmdCopyResource(LapisVkd3dCmdList *list, LapisVkd3dResource *dst, LapisVkd3dResource *src)
{
    if (list && dst && src) AsCL(list)->CopyResource(AsRes(dst), AsRes(src));
}

void LapisVkd3d_CmdCopyBufferRegion(LapisVkd3dCmdList *list, LapisVkd3dResource *dst, uint64_t dstOff, LapisVkd3dResource *src, uint64_t srcOff, uint64_t numBytes)
{
    if (list && dst && src) AsCL(list)->CopyBufferRegion(AsRes(dst), dstOff, AsRes(src), srcOff, numBytes);
}

void LapisVkd3d_CmdCopyTextureRegion(LapisVkd3dCmdList *list, const void *dstLoc, uint32_t dstX, uint32_t dstY, uint32_t dstZ, const void *srcLoc, const void *srcBox)
{
    if (list && dstLoc && srcLoc)
        AsCL(list)->CopyTextureRegion(
            reinterpret_cast<const D3D12_TEXTURE_COPY_LOCATION *>(dstLoc), dstX, dstY, dstZ,
            reinterpret_cast<const D3D12_TEXTURE_COPY_LOCATION *>(srcLoc),
            reinterpret_cast<const D3D12_BOX *>(srcBox));
}

HRESULT LapisVkd3d_SelfTestClearReadback(LapisVkd3dDevice *dev, uint32_t *outPixelRGBA)
{
    if (!dev || !outPixelRGBA) return E_INVALIDARG;
    *outPixelRGBA = 0u;
    ID3D12Device *d = AsDev(dev);

    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue *q = nullptr;
    HRESULT hr = d->CreateCommandQueue(&qd, IID_ID3D12CommandQueue, reinterpret_cast<void **>(&q));
    if (FAILED(hr)) return hr;

    ID3D12CommandAllocator *alloc = nullptr;
    ID3D12GraphicsCommandList *cl = nullptr;
    ID3D12Fence *fence = nullptr;
    ID3D12DescriptorHeap *rtvHeap = nullptr;
    ID3D12Resource *rt = nullptr;
    ID3D12Resource *rb = nullptr;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    auto cleanup = [&]() {
        if (ev) CloseHandle(ev);
        if (rb) rb->Release();
        if (rt) rt->Release();
        if (rtvHeap) rtvHeap->Release();
        if (fence) fence->Release();
        if (cl) cl->Release();
        if (alloc) alloc->Release();
        if (q) q->Release();
    };

    hr = d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_ID3D12CommandAllocator, reinterpret_cast<void **>(&alloc));
    if (FAILED(hr)) { cleanup(); return hr; }

    hr = d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_ID3D12GraphicsCommandList, reinterpret_cast<void **>(&cl));
    if (FAILED(hr)) { cleanup(); return hr; }

    hr = d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, reinterpret_cast<void **>(&fence));
    if (FAILED(hr)) { cleanup(); return hr; }

    D3D12_DESCRIPTOR_HEAP_DESC hd = {};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 1;
    hr = d->CreateDescriptorHeap(&hd, IID_ID3D12DescriptorHeap, reinterpret_cast<void **>(&rtvHeap));
    if (FAILED(hr)) { cleanup(); return hr; }

    D3D12_HEAP_PROPERTIES defHeap = {};
    defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rtDesc = {};
    rtDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rtDesc.Width = 64;
    rtDesc.Height = 64;
    rtDesc.DepthOrArraySize = 1;
    rtDesc.MipLevels = 1;
    rtDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rtDesc.SampleDesc.Count = 1;
    rtDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    hr = d->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE, &rtDesc,
                                    D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr,
                                    IID_ID3D12Resource, reinterpret_cast<void **>(&rt));
    if (FAILED(hr)) { cleanup(); return hr; }

    D3D12_HEAP_PROPERTIES rbHeap = {};
    rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rbDesc = {};
    rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rbDesc.Width = 256ull * 64ull;
    rbDesc.Height = 1;
    rbDesc.DepthOrArraySize = 1;
    rbDesc.MipLevels = 1;
    rbDesc.Format = DXGI_FORMAT_UNKNOWN;
    rbDesc.SampleDesc.Count = 1;
    rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = d->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                    IID_ID3D12Resource, reinterpret_cast<void **>(&rb));
    if (FAILED(hr)) { cleanup(); return hr; }

    D3D12_CPU_DESCRIPTOR_HANDLE rtvH;
    rtvH.ptr = 0;
    rtvHeap->GetCPUDescriptorHandleForHeapStart(&rtvH);
    d->CreateRenderTargetView(rt, nullptr, rtvH);

    const float clearColor[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
    cl->ClearRenderTargetView(rtvH, clearColor, 0, nullptr);

    D3D12_RESOURCE_BARRIER bar = {};
    bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bar.Transition.pResource = rt;
    bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    bar.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    bar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    cl->ResourceBarrier(1, &bar);

    D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
    srcLoc.pResource = rt;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
    dstLoc.pResource = rb;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint.Offset = 0;
    dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dstLoc.PlacedFootprint.Footprint.Width = 64;
    dstLoc.PlacedFootprint.Footprint.Height = 64;
    dstLoc.PlacedFootprint.Footprint.Depth = 1;
    dstLoc.PlacedFootprint.Footprint.RowPitch = 256;

    cl->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
    hr = cl->Close();
    if (FAILED(hr)) { cleanup(); return hr; }

    ID3D12CommandList *lists[1] = { cl };
    q->ExecuteCommandLists(1, lists);
    hr = q->Signal(fence, 1);
    if (FAILED(hr)) { cleanup(); return hr; }

    if (fence->GetCompletedValue() < 1) {
        hr = fence->SetEventOnCompletion(1, ev);
        if (FAILED(hr)) { cleanup(); return hr; }
        WaitForSingleObject(ev, 5000);
    }

    D3D12_RANGE range = { 0, 256 };
    void *mapped = nullptr;
    hr = rb->Map(0, &range, &mapped);
    if (FAILED(hr) || !mapped) { cleanup(); return FAILED(hr) ? hr : E_FAIL; }

    std::memcpy(outPixelRGBA, mapped, sizeof(uint32_t));
    D3D12_RANGE empty = { 0, 0 };
    rb->Unmap(0, &empty);

    cleanup();
    return S_OK;
}

} // extern "C"
