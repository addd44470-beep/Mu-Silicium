/*
 * lapis_dxvk_backend.h -- Zero-DXGI Turnip-backed DXVK D3D11 backend ABI
 *
 * Loaded dynamically by lapis_umd11.dll from C:\Windows\System32\lapis_dxvk_backend.dll.
 * Compiled with llvm-mingw ARM64 from DXVK v2.5.3 with zero dxgi.dll / d3d11.dll imports
 * to avoid Windows PE basename collision with System32\d3d11.dll and dxgi.dll.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LapisSigEntry {
    uint32_t sysVal;
    uint32_t reg;
    uint32_t mask;
    uint32_t compType;
    uint32_t stream;
} LapisSigEntry;

typedef struct LapisInputElemSig {
    uint32_t inputReg;
    uint32_t compType; /* 1=UINT, 2=SINT, 3=FLOAT */
} LapisInputElemSig;

/*
 * Creates a DXVK ID3D11Device (and optionally immediate ID3D11DeviceContext)
 * backed by Turnip Adreno 750 Vulkan 1.3.
 * Returns standard Windows COM pointers compatible across llvm-mingw & MSVC ARM64.
 */
HRESULT WINAPI LapisDxvkCreateDevice(
    UINT featureLevel,
    UINT flags,
    void **ppDevice,
    void **ppContext);

/*
 * Wraps a raw SM4/SM5 WDDM shader token stream (with stage IO signatures)
 * into a DXBC container suitable for ID3D11Device::Create*Shader.
 * Caller must release *ppOut via LapisDxvkFreeBlob.
 */
HRESULT WINAPI LapisDxvkWrapShader(
    const uint32_t *pCode,
    uint32_t codeDwords,
    const LapisSigEntry *pIn,
    uint32_t nIn,
    const LapisSigEntry *pOut,
    uint32_t nOut,
    const LapisSigEntry *pPatch,
    uint32_t nPatch,
    uint8_t **ppOut,
    size_t *pOutLen);

/*
 * Synthesizes a minimal vs_5_0 DXBC carrying an ISGN matching WDDM
 * CreateElementLayout's (InputRegister, ComponentType) list.
 * Caller must release *ppOut via LapisDxvkFreeBlob.
 */
HRESULT WINAPI LapisDxvkBuildDummyInputLayoutVs(
    const LapisInputElemSig *pElems,
    uint32_t nElems,
    uint8_t **ppOut,
    size_t *pOutLen);

void WINAPI LapisDxvkFreeBlob(void *p);

HRESULT WINAPI LapisDxvkGetAdapterName(char *buf, uint32_t bufLen);

#ifdef __cplusplus
}
#endif
