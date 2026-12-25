#pragma once
/*
 * lapis_vkd3d_backend.h -- Pure C ABI bridge to zero-DXGI vkd3d-proton backend.
 *
 * Opaque handles ARE directly the underlying vkd3d-proton COM pointers
 * (ID3D12Device*, ID3D12Resource*, etc.) so callers can pass D3D12 structs
 * containing resource pointers without translation.
 */
#include <stdint.h>
#include <stddef.h>
#ifndef _WINDEF_
typedef long HRESULT;
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LapisVkd3dDevice    LapisVkd3dDevice;
typedef struct LapisVkd3dQueue     LapisVkd3dQueue;
typedef struct LapisVkd3dAllocator LapisVkd3dAllocator;
typedef struct LapisVkd3dCmdList   LapisVkd3dCmdList;
typedef struct LapisVkd3dFence     LapisVkd3dFence;
typedef struct LapisVkd3dHeap      LapisVkd3dHeap;
typedef struct LapisVkd3dResource  LapisVkd3dResource;
typedef struct LapisVkd3dDescHeap  LapisVkd3dDescHeap;
typedef struct LapisVkd3dRootSig   LapisVkd3dRootSig;
typedef struct LapisVkd3dPso       LapisVkd3dPso;

/* Device */
HRESULT LapisVkd3d_CreateDevice(LapisVkd3dDevice **outDev);
void    LapisVkd3d_DestroyDevice(LapisVkd3dDevice *dev);
HRESULT LapisVkd3d_GetDeviceInfo(LapisVkd3dDevice *dev, char *descUtf8, uint32_t descCap);

/* Queue */
HRESULT LapisVkd3d_CreateCommandQueue(LapisVkd3dDevice *dev, const void *d3d12QueueDesc, LapisVkd3dQueue **outQ);
void    LapisVkd3d_DestroyCommandQueue(LapisVkd3dQueue *q);
void    LapisVkd3d_ExecuteCommandLists(LapisVkd3dQueue *q, uint32_t count, LapisVkd3dCmdList *const *lists);
HRESULT LapisVkd3d_QueueSignal(LapisVkd3dQueue *q, LapisVkd3dFence *fence, uint64_t value);
HRESULT LapisVkd3d_QueueWait(LapisVkd3dQueue *q, LapisVkd3dFence *fence, uint64_t value);

/* Fence */
HRESULT  LapisVkd3d_CreateFence(LapisVkd3dDevice *dev, uint64_t initialValue, uint32_t flags, LapisVkd3dFence **outFence);
void     LapisVkd3d_DestroyFence(LapisVkd3dFence *fence);
uint64_t LapisVkd3d_GetFenceCompletedValue(LapisVkd3dFence *fence);
HRESULT  LapisVkd3d_SetFenceEventOnCompletion(LapisVkd3dFence *fence, uint64_t value, void *hEvent);
HRESULT  LapisVkd3d_SignalFence(LapisVkd3dFence *fence, uint64_t value);

/* Allocator & CommandList */
HRESULT LapisVkd3d_CreateCommandAllocator(LapisVkd3dDevice *dev, uint32_t listType, LapisVkd3dAllocator **outAlloc);
void    LapisVkd3d_DestroyCommandAllocator(LapisVkd3dAllocator *alloc);
HRESULT LapisVkd3d_ResetCommandAllocator(LapisVkd3dAllocator *alloc);
HRESULT LapisVkd3d_CreateCommandList(LapisVkd3dDevice *dev, uint32_t nodeMask, uint32_t listType, LapisVkd3dAllocator *alloc, LapisVkd3dPso *initPso, LapisVkd3dCmdList **outList);
void    LapisVkd3d_DestroyCommandList(LapisVkd3dCmdList *list);
HRESULT LapisVkd3d_ResetCommandList(LapisVkd3dCmdList *list, LapisVkd3dAllocator *alloc, LapisVkd3dPso *initPso);
HRESULT LapisVkd3d_CloseCommandList(LapisVkd3dCmdList *list);

/* Heap & Resource */
HRESULT  LapisVkd3d_CreateHeap(LapisVkd3dDevice *dev, const void *d3d12HeapDesc, LapisVkd3dHeap **outHeap);
void     LapisVkd3d_DestroyHeap(LapisVkd3dHeap *heap);
HRESULT  LapisVkd3d_CreateCommittedResource(LapisVkd3dDevice *dev, const void *heapProps, uint32_t heapFlags, const void *resDesc, uint32_t initState, const void *clearVal, LapisVkd3dResource **outRes);
HRESULT  LapisVkd3d_CreatePlacedResource(LapisVkd3dDevice *dev, LapisVkd3dHeap *heap, uint64_t heapOffset, const void *resDesc, uint32_t initState, const void *clearVal, LapisVkd3dResource **outRes);
void     LapisVkd3d_DestroyResource(LapisVkd3dResource *res);
HRESULT  LapisVkd3d_MapResource(LapisVkd3dResource *res, uint32_t subresource, const void *readRange, void **outPtr);
void     LapisVkd3d_UnmapResource(LapisVkd3dResource *res, uint32_t subresource, const void *writtenRange);
uint64_t LapisVkd3d_GetResourceGPUVA(LapisVkd3dResource *res);

/* DescriptorHeap & Views */
HRESULT  LapisVkd3d_CreateDescriptorHeap(LapisVkd3dDevice *dev, const void *desc, LapisVkd3dDescHeap **outHeap);
void     LapisVkd3d_DestroyDescriptorHeap(LapisVkd3dDescHeap *heap);
uint32_t LapisVkd3d_GetDescriptorIncrementSize(LapisVkd3dDevice *dev, uint32_t type);
uint64_t LapisVkd3d_GetCPUDescriptorHandleForHeapStart(LapisVkd3dDescHeap *heap);
uint64_t LapisVkd3d_GetGPUDescriptorHandleForHeapStart(LapisVkd3dDescHeap *heap);
void     LapisVkd3d_CreateRTV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, const void *rtvDesc, uint64_t cpuHandle);
void     LapisVkd3d_CreateDSV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, const void *dsvDesc, uint64_t cpuHandle);
void     LapisVkd3d_CreateSRV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, const void *srvDesc, uint64_t cpuHandle);
void     LapisVkd3d_CreateUAV(LapisVkd3dDevice *dev, LapisVkd3dResource *res, LapisVkd3dResource *counter, const void *uavDesc, uint64_t cpuHandle);
void     LapisVkd3d_CreateCBV(LapisVkd3dDevice *dev, const void *cbvDesc, uint64_t cpuHandle);
void     LapisVkd3d_CreateSampler(LapisVkd3dDevice *dev, const void *samplerDesc, uint64_t cpuHandle);
void     LapisVkd3d_CopyDescriptorsSimple(LapisVkd3dDevice *dev, uint32_t num, uint64_t dstStart, uint64_t srcStart, uint32_t type);

/* RootSignature & PSO */
HRESULT LapisVkd3d_CreateRootSignature(LapisVkd3dDevice *dev, uint32_t nodeMask, const void *blob, size_t blobBytes, LapisVkd3dRootSig **outSig);
void    LapisVkd3d_DestroyRootSignature(LapisVkd3dRootSig *sig);
HRESULT LapisVkd3d_CreateGraphicsPSO(LapisVkd3dDevice *dev, const void *psoDesc, LapisVkd3dPso **outPso);
HRESULT LapisVkd3d_CreateComputePSO(LapisVkd3dDevice *dev, const void *psoDesc, LapisVkd3dPso **outPso);
void    LapisVkd3d_DestroyPSO(LapisVkd3dPso *pso);

/* CommandList Recording */
void LapisVkd3d_CmdResourceBarrier(LapisVkd3dCmdList *list, uint32_t count, const void *barriers);
void LapisVkd3d_CmdClearRTV(LapisVkd3dCmdList *list, uint64_t rtvHandle, const float rgba[4], uint32_t numRects, const void *rects);
void LapisVkd3d_CmdClearDSV(LapisVkd3dCmdList *list, uint64_t dsvHandle, uint32_t clearFlags, float depth, uint8_t stencil, uint32_t numRects, const void *rects);
void LapisVkd3d_CmdOMSetRenderTargets(LapisVkd3dCmdList *list, uint32_t numRtvs, const uint64_t *rtvHandles, int rtsSingleRange, const uint64_t *dsvHandle);
void LapisVkd3d_CmdRSSetViewports(LapisVkd3dCmdList *list, uint32_t num, const void *viewports);
void LapisVkd3d_CmdRSSetScissorRects(LapisVkd3dCmdList *list, uint32_t num, const void *rects);
void LapisVkd3d_CmdIASetPrimitiveTopology(LapisVkd3dCmdList *list, uint32_t topo);
void LapisVkd3d_CmdIASetVertexBuffers(LapisVkd3dCmdList *list, uint32_t startSlot, uint32_t numViews, const void *views);
void LapisVkd3d_CmdIASetIndexBuffer(LapisVkd3dCmdList *list, const void *view);
void LapisVkd3d_CmdSetPipelineState(LapisVkd3dCmdList *list, LapisVkd3dPso *pso);
void LapisVkd3d_CmdSetGraphicsRootSignature(LapisVkd3dCmdList *list, LapisVkd3dRootSig *sig);
void LapisVkd3d_CmdSetComputeRootSignature(LapisVkd3dCmdList *list, LapisVkd3dRootSig *sig);
void LapisVkd3d_CmdSetDescriptorHeaps(LapisVkd3dCmdList *list, uint32_t num, LapisVkd3dDescHeap *const *heaps);
void LapisVkd3d_CmdSetGraphicsRootDescriptorTable(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t baseGpuHandle);
void LapisVkd3d_CmdSetComputeRootDescriptorTable(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t baseGpuHandle);
void LapisVkd3d_CmdSetGraphicsRoot32BitConstants(LapisVkd3dCmdList *list, uint32_t paramIdx, uint32_t num32BitVals, const void *srcData, uint32_t destOffset);
void LapisVkd3d_CmdSetComputeRoot32BitConstants(LapisVkd3dCmdList *list, uint32_t paramIdx, uint32_t num32BitVals, const void *srcData, uint32_t destOffset);
void LapisVkd3d_CmdSetGraphicsRootCBV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA);
void LapisVkd3d_CmdSetComputeRootCBV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA);
void LapisVkd3d_CmdSetGraphicsRootSRV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA);
void LapisVkd3d_CmdSetComputeRootSRV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA);
void LapisVkd3d_CmdSetGraphicsRootUAV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA);
void LapisVkd3d_CmdSetComputeRootUAV(LapisVkd3dCmdList *list, uint32_t paramIdx, uint64_t gpuVA);
void LapisVkd3d_CmdOMSetBlendFactor(LapisVkd3dCmdList *list, const float factor[4]);
void LapisVkd3d_CmdOMSetStencilRef(LapisVkd3dCmdList *list, uint32_t stencilRef);
void LapisVkd3d_CmdDrawInstanced(LapisVkd3dCmdList *list, uint32_t vertCount, uint32_t instCount, uint32_t startVert, uint32_t startInst);
void LapisVkd3d_CmdDrawIndexedInstanced(LapisVkd3dCmdList *list, uint32_t idxCount, uint32_t instCount, uint32_t startIdx, int32_t baseVert, uint32_t startInst);
void LapisVkd3d_CmdDispatch(LapisVkd3dCmdList *list, uint32_t x, uint32_t y, uint32_t z);
void LapisVkd3d_CmdCopyResource(LapisVkd3dCmdList *list, LapisVkd3dResource *dst, LapisVkd3dResource *src);
void LapisVkd3d_CmdCopyBufferRegion(LapisVkd3dCmdList *list, LapisVkd3dResource *dst, uint64_t dstOff, LapisVkd3dResource *src, uint64_t srcOff, uint64_t numBytes);
void LapisVkd3d_CmdCopyTextureRegion(LapisVkd3dCmdList *list, const void *dstLoc, uint32_t dstX, uint32_t dstY, uint32_t dstZ, const void *srcLoc, const void *srcBox);

/* Built-in Smoke Test (Clear 64x64 RGBA8 to (0.25, 0.5, 0.75, 1.0) -> readback pixel [0,0]) */
HRESULT LapisVkd3d_SelfTestClearReadback(LapisVkd3dDevice *dev, uint32_t *outPixelRGBA);

#ifdef __cplusplus
}
#endif
