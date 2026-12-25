#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "lapis_vkd3d_backend.h"

typedef HRESULT (*PFN_CreateDevice)(LapisVkd3dDevice **);
typedef void    (*PFN_DestroyDevice)(LapisVkd3dDevice *);
typedef HRESULT (*PFN_GetDeviceInfo)(LapisVkd3dDevice *, char *, uint32_t);
typedef HRESULT (*PFN_SelfTestClearReadback)(LapisVkd3dDevice *, uint32_t *);

int main()
{
    printf("=== Lapis vkd3d-proton Zero-DXGI Backend Smoke Test ===\n");
    HMODULE mod = LoadLibraryA("C:\\Windows\\System32\\lapis_vkd3d_backend.dll");
    if (!mod) {
        mod = LoadLibraryA("lapis_vkd3d_backend.dll");
    }
    if (!mod) {
        printf("FAIL: LoadLibrary lapis_vkd3d_backend.dll err=%lu\n", GetLastError());
        return 1;
    }
    printf("Loaded lapis_vkd3d_backend.dll at %p\n", mod);

    auto pCreate = (PFN_CreateDevice)GetProcAddress(mod, "LapisVkd3d_CreateDevice");
    auto pDestroy = (PFN_DestroyDevice)GetProcAddress(mod, "LapisVkd3d_DestroyDevice");
    auto pInfo = (PFN_GetDeviceInfo)GetProcAddress(mod, "LapisVkd3d_GetDeviceInfo");
    auto pSelfTest = (PFN_SelfTestClearReadback)GetProcAddress(mod, "LapisVkd3d_SelfTestClearReadback");
    if (!pCreate || !pDestroy || !pInfo || !pSelfTest) {
        printf("FAIL: missing exports (%p %p %p %p)\n", pCreate, pDestroy, pInfo, pSelfTest);
        return 2;
    }

    LapisVkd3dDevice *dev = nullptr;
    HRESULT hr = pCreate(&dev);
    printf("LapisVkd3d_CreateDevice hr=0x%08lX dev=%p\n", (unsigned long)hr, dev);
    if (FAILED(hr) || !dev) return 3;

    char info[256] = {};
    if (SUCCEEDED(pInfo(dev, info, sizeof(info)))) {
        printf("DeviceInfo: %s\n", info);
    }

    uint32_t px = 0;
    hr = pSelfTest(dev, &px);
    printf("LapisVkd3d_SelfTestClearReadback hr=0x%08lX pixel=0x%08X (R=0x%02X G=0x%02X B=0x%02X A=0x%02X)\n",
           (unsigned long)hr, px,
           px & 0xFFu, (px >> 8) & 0xFFu, (px >> 16) & 0xFFu, (px >> 24) & 0xFFu);

    pDestroy(dev);

    /* Expected: (0.25, 0.5, 0.75, 1.0) -> R=0x40 G=0x80 B=0xBF A=0xFF */
    int r = (int)(px & 0xFFu);
    int g = (int)((px >> 8) & 0xFFu);
    int b = (int)((px >> 16) & 0xFFu);
    int a = (int)((px >> 24) & 0xFFu);
    bool ok = SUCCEEDED(hr) &&
              abs(r - 0x40) <= 2 && abs(g - 0x80) <= 2 &&
              abs(b - 0xBF) <= 2 && a == 0xFF;
    printf("=== RESULT: %s ===\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 4;
}
