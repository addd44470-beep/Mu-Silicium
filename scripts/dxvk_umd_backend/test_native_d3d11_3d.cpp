/*
 * test_native_d3d11_3d.cpp -- Zero-injection native System32 D3D11 3D verification suite
 *
 * Links ONLY Windows inbox d3d11.dll + dxgi.dll (NO DXVK DLLs in cwd).
 * Tests:
 *   1. ClearRenderTargetView + Staging Readback
 *   2. VS + PS Triangle Rasterization + ConstantBuffer + InputLayout + Readback
 *   3. Compute Shader (cs_5_0) RWStructuredBuffer UAV Dispatch + Readback
 *   4. Windowed SwapChain Present(0, 0)
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

typedef HRESULT(WINAPI* PFN_D3DCompile)(
    LPCVOID pSrcData, SIZE_T SrcDataSize, LPCSTR pSourceName,
    const void* pDefines, void* pInclude, LPCSTR pEntrypoint,
    LPCSTR pTarget, UINT Flags1, UINT Flags2,
    ID3DBlob** ppCode, ID3DBlob** ppErrorMsgs);

static PFN_D3DCompile LoadD3DCompile() {
    HMODULE mod = LoadLibraryW(L"D3DCompiler_47.dll");
    if (!mod) return nullptr;
    return reinterpret_cast<PFN_D3DCompile>(GetProcAddress(mod, "D3DCompile"));
}

static bool CompileShader(PFN_D3DCompile fn, const char* src, const char* entry, const char* target, ID3DBlob** outBlob) {
    if (!fn) {
        std::printf("  [FAIL] D3DCompile not available\n");
        return false;
    }
    ID3DBlob* err = nullptr;
    HRESULT hr = fn(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, 0, 0, outBlob, &err);
    if (FAILED(hr)) {
        std::printf("  [FAIL] D3DCompile(%s, %s) hr=0x%08lX %s\n",
                    entry, target, static_cast<unsigned long>(hr),
                    err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    return true;
}

static bool TestClearReadback(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    std::printf("[Test 1] ClearRenderTargetView + Staging Readback...\n");
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = 256; td.Height = 256; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;

    ID3D11Texture2D* rt = nullptr;
    HRESULT hr = dev->CreateTexture2D(&td, nullptr, &rt);
    if (FAILED(hr)) { std::printf("  [FAIL] CreateTexture2D RT hr=0x%08lX\n", (unsigned long)hr); return false; }

    ID3D11RenderTargetView* rtv = nullptr;
    hr = dev->CreateRenderTargetView(rt, nullptr, &rtv);
    if (FAILED(hr)) { rt->Release(); std::printf("  [FAIL] CreateRTV hr=0x%08lX\n", (unsigned long)hr); return false; }

    const float clearCol[4] = { 0.25f, 0.50f, 0.75f, 1.0f };
    ctx->ClearRenderTargetView(rtv, clearCol);

    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* stg = nullptr;
    hr = dev->CreateTexture2D(&sd, nullptr, &stg);
    if (FAILED(hr)) { rtv->Release(); rt->Release(); std::printf("  [FAIL] CreateTexture2D staging hr=0x%08lX\n", (unsigned long)hr); return false; }

    ctx->CopyResource(stg, rt);
    D3D11_MAPPED_SUBRESOURCE map = {};
    hr = ctx->Map(stg, 0, D3D11_MAP_READ, 0, &map);
    bool ok = false;
    if (SUCCEEDED(hr) && map.pData) {
        const uint8_t* p = static_cast<const uint8_t*>(map.pData) + 128u * map.RowPitch + 128u * 4u;
        std::printf("  pixel(128,128) = (%u, %u, %u, %u) expected ~(64, 128, 191, 255)\n", p[0], p[1], p[2], p[3]);
        ok = (abs((int)p[0] - 64) <= 2 && abs((int)p[1] - 128) <= 2 && abs((int)p[2] - 191) <= 2 && p[3] == 255);
        ctx->Unmap(stg, 0);
    } else {
        std::printf("  [FAIL] Map hr=0x%08lX\n", (unsigned long)hr);
    }

    stg->Release(); rtv->Release(); rt->Release();
    std::printf("  -> %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

static bool TestTriangleDraw(ID3D11Device* dev, ID3D11DeviceContext* ctx, PFN_D3DCompile d3dCompile) {
    std::printf("[Test 2] VS + PS Triangle Rasterization + CB + InputLayout...\n");
    static const char* kVsSrc = R"(
        cbuffer TintCB : register(b0) { float4 tint; };
        struct VSIn { float2 pos : POSITION; float4 col : COLOR; };
        struct VSOut { float4 pos : SV_POSITION; float4 col : COLOR; };
        VSOut main(VSIn i) {
            VSOut o;
            o.pos = float4(i.pos, 0.0, 1.0);
            o.col = i.col * tint;
            return o;
        }
    )";
    static const char* kPsSrc = R"(
        struct PSIn { float4 pos : SV_POSITION; float4 col : COLOR; };
        float4 main(PSIn i) : SV_TARGET { return i.col; }
    )";

    ID3DBlob* vsb = nullptr; ID3DBlob* psb = nullptr;
    if (!CompileShader(d3dCompile, kVsSrc, "main", "vs_5_0", &vsb) ||
        !CompileShader(d3dCompile, kPsSrc, "main", "ps_5_0", &psb)) {
        if (vsb) vsb->Release();
        if (psb) psb->Release();
        return false;
    }

    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* il = nullptr;
    HRESULT hr = dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &vs);
    if (FAILED(hr)) { std::printf("  [FAIL] CreateVS hr=0x%08lX\n", (unsigned long)hr); return false; }
    hr = dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &ps);
    if (FAILED(hr)) { std::printf("  [FAIL] CreatePS hr=0x%08lX\n", (unsigned long)hr); return false; }

    D3D11_INPUT_ELEMENT_DESC elems[2] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    hr = dev->CreateInputLayout(elems, 2, vsb->GetBufferPointer(), vsb->GetBufferSize(), &il);
    vsb->Release(); psb->Release();
    if (FAILED(hr)) { std::printf("  [FAIL] CreateInputLayout hr=0x%08lX\n", (unsigned long)hr); return false; }

    struct Vert { float x, y, r, g, b, a; };
    const Vert verts[3] = {
        {  0.0f,  1.0f, 1.0f, 0.0f, 0.0f, 1.0f },
        {  1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
        { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f, 1.0f },
    };
    D3D11_BUFFER_DESC vbd = {};
    vbd.ByteWidth = sizeof(verts); vbd.Usage = D3D11_USAGE_DEFAULT; vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vinit = { verts, 0, 0 };
    ID3D11Buffer* vb = nullptr;
    hr = dev->CreateBuffer(&vbd, &vinit, &vb);
    if (FAILED(hr)) { std::printf("  [FAIL] CreateVB hr=0x%08lX\n", (unsigned long)hr); return false; }

    const float tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    D3D11_BUFFER_DESC cbd = {};
    cbd.ByteWidth = sizeof(tint); cbd.Usage = D3D11_USAGE_DEFAULT; cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SUBRESOURCE_DATA cinit = { tint, 0, 0 };
    ID3D11Buffer* cb = nullptr;
    hr = dev->CreateBuffer(&cbd, &cinit, &cb);
    if (FAILED(hr)) { std::printf("  [FAIL] CreateCB hr=0x%08lX\n", (unsigned long)hr); return false; }

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = 256; td.Height = 256; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* rt = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    dev->CreateTexture2D(&td, nullptr, &rt);
    dev->CreateRenderTargetView(rt, nullptr, &rtv);

    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* stg = nullptr;
    dev->CreateTexture2D(&sd, nullptr, &stg);

    const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    ctx->ClearRenderTargetView(rtv, bg);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, 256.0f, 256.0f, 0.0f, 1.0f };
    ctx->RSSetViewports(1, &vp);
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE;
    ID3D11RasterizerState* rs = nullptr;
    dev->CreateRasterizerState(&rd, &rs);
    ctx->RSSetState(rs);

    UINT stride = sizeof(Vert), offset = 0;
    ctx->IASetInputLayout(il);
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs, nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->Draw(3, 0);

    ctx->CopyResource(stg, rt);
    D3D11_MAPPED_SUBRESOURCE map = {};
    hr = ctx->Map(stg, 0, D3D11_MAP_READ, 0, &map);
    bool ok = false;
    if (SUCCEEDED(hr) && map.pData) {
        const uint8_t* corner = static_cast<const uint8_t*>(map.pData);
        const uint8_t* center = static_cast<const uint8_t*>(map.pData) + 128u * map.RowPitch + 128u * 4u;
        std::printf("  corner(0,0)=(%u,%u,%u,%u) center(128,128)=(%u,%u,%u,%u)\n",
                    corner[0], corner[1], corner[2], corner[3],
                    center[0], center[1], center[2], center[3]);
        // Center should be inside triangle (interpolated R,G,B all > 20), corner should be black (0,0,0,255)
        ok = (corner[0] == 0 && corner[1] == 0 && corner[2] == 0 &&
              center[0] > 40 && center[1] > 30 && center[2] > 30 && center[3] == 255);
        ctx->Unmap(stg, 0);
    }

    rs->Release(); stg->Release(); rtv->Release(); rt->Release();
    cb->Release(); vb->Release(); il->Release(); ps->Release(); vs->Release();
    std::printf("  -> %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

static bool TestComputeDispatch(ID3D11Device* dev, ID3D11DeviceContext* ctx, PFN_D3DCompile d3dCompile) {
    std::printf("[Test 3] Compute Shader (cs_5_0) RWStructuredBuffer Dispatch...\n");
    static const char* kCsSrc = R"(
        RWStructuredBuffer<uint> outBuf : register(u0);
        [numthreads(64, 1, 1)]
        void main(uint3 tid : SV_DispatchThreadID) {
            outBuf[tid.x] = tid.x * 3u + 7u;
        }
    )";
    ID3DBlob* csb = nullptr;
    if (!CompileShader(d3dCompile, kCsSrc, "main", "cs_5_0", &csb))
        return false;

    ID3D11ComputeShader* cs = nullptr;
    HRESULT hr = dev->CreateComputeShader(csb->GetBufferPointer(), csb->GetBufferSize(), nullptr, &cs);
    csb->Release();
    if (FAILED(hr)) { std::printf("  [FAIL] CreateCS hr=0x%08lX\n", (unsigned long)hr); return false; }

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = 64u * sizeof(uint32_t);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(uint32_t);
    ID3D11Buffer* buf = nullptr;
    hr = dev->CreateBuffer(&bd, nullptr, &buf);
    if (FAILED(hr)) { cs->Release(); std::printf("  [FAIL] CreateBuffer UAV hr=0x%08lX\n", (unsigned long)hr); return false; }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd = {};
    uavd.Format = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.NumElements = 64u;
    ID3D11UnorderedAccessView* uav = nullptr;
    hr = dev->CreateUnorderedAccessView(buf, &uavd, &uav);
    if (FAILED(hr)) { buf->Release(); cs->Release(); std::printf("  [FAIL] CreateUAV hr=0x%08lX\n", (unsigned long)hr); return false; }

    D3D11_BUFFER_DESC sd = {};
    sd.ByteWidth = bd.ByteWidth; sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Buffer* stg = nullptr;
    dev->CreateBuffer(&sd, nullptr, &stg);

    ctx->CSSetShader(cs, nullptr, 0);
    ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
    ctx->Dispatch(1, 1, 1);
    ID3D11UnorderedAccessView* nullUav = nullptr;
    ctx->CSSetUnorderedAccessViews(0, 1, &nullUav, nullptr);

    ctx->CopyResource(stg, buf);
    D3D11_MAPPED_SUBRESOURCE map = {};
    hr = ctx->Map(stg, 0, D3D11_MAP_READ, 0, &map);
    bool ok = false;
    if (SUCCEEDED(hr) && map.pData) {
        const uint32_t* vals = static_cast<const uint32_t*>(map.pData);
        ok = true;
        for (uint32_t i = 0; i < 64u; ++i) {
            if (vals[i] != i * 3u + 7u) {
                std::printf("  [FAIL] out[%u]=%u expected %u\n", i, vals[i], i * 3u + 7u);
                ok = false;
                break;
            }
        }
        if (ok) std::printf("  all 64 UAV elements matched (out[0]=%u, out[63]=%u)\n", vals[0], vals[63]);
        ctx->Unmap(stg, 0);
    }

    stg->Release(); uav->Release(); buf->Release(); cs->Release();
    std::printf("  -> %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

static bool TestSwapChainPresent(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    std::printf("[Test 4] Windowed SwapChain Present(0, 0)...\n");
    WNDCLASSA wc = {};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "LapisD3D11TestWnd";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA(wc.lpszClassName, "test", WS_OVERLAPPEDWINDOW, 0, 0, 256, 256, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { std::printf("  [FAIL] CreateWindowA\n"); return false; }

    IDXGIDevice* dxgiDev = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory = nullptr;
    HRESULT hr = dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDev);
    if (SUCCEEDED(hr)) hr = dxgiDev->GetAdapter(&adapter);
    if (SUCCEEDED(hr)) hr = adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);

    bool ok = false;
    if (SUCCEEDED(hr) && factory) {
        DXGI_SWAP_CHAIN_DESC1 scd = {};
        scd.Width = 256; scd.Height = 256;
        scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.SampleDesc.Count = 1;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = 2;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

        IDXGISwapChain1* sc = nullptr;
        hr = factory->CreateSwapChainForHwnd(dev, hwnd, &scd, nullptr, nullptr, &sc);
        if (FAILED(hr)) {
            std::printf("  FLIP_DISCARD hr=0x%08lX, trying DISCARD...\n", (unsigned long)hr);
            scd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            scd.BufferCount = 1;
            hr = factory->CreateSwapChainForHwnd(dev, hwnd, &scd, nullptr, nullptr, &sc);
        }
        if (SUCCEEDED(hr) && sc) {
            ID3D11Texture2D* bb = nullptr;
            hr = sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
            if (SUCCEEDED(hr) && bb) {
                ID3D11RenderTargetView* rtv = nullptr;
                hr = dev->CreateRenderTargetView(bb, nullptr, &rtv);
                if (SUCCEEDED(hr) && rtv) {
                    const float c[4] = { 0.1f, 0.8f, 0.2f, 1.0f };
                    ctx->ClearRenderTargetView(rtv, c);
                    hr = sc->Present(0, 0);
                    std::printf("  Present(0,0) hr=0x%08lX\n", (unsigned long)hr);
                    ok = SUCCEEDED(hr);
                    rtv->Release();
                }
                bb->Release();
            }
            sc->Release();
        } else {
            std::printf("  [FAIL] CreateSwapChainForHwnd hr=0x%08lX\n", (unsigned long)hr);
        }
    } else {
        std::printf("  [FAIL] DXGI Factory2 hr=0x%08lX\n", (unsigned long)hr);
    }

    if (factory) factory->Release();
    if (adapter) adapter->Release();
    if (dxgiDev) dxgiDev->Release();
    DestroyWindow(hwnd);
    std::printf("  -> %s\n", ok ? "PASS" : "FAIL");
    return ok;
}

int main() {
    std::printf("=== Lapis Native System32 D3D11 3D Test Suite ===\n");
    const D3D_FEATURE_LEVEL fls[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
    };
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                   fls, 4, D3D11_SDK_VERSION, &dev, &fl, &ctx);
    std::printf("D3D11CreateDevice hr=0x%08lX featureLevel=0x%X\n", (unsigned long)hr, (unsigned)fl);
    if (FAILED(hr) || !dev || !ctx)
        return 1;

    // Print adapter description
    IDXGIDevice* dd = nullptr;
    if (SUCCEEDED(dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dd))) {
        IDXGIAdapter* ad = nullptr;
        if (SUCCEEDED(dd->GetAdapter(&ad))) {
            DXGI_ADAPTER_DESC desc = {};
            if (SUCCEEDED(ad->GetDesc(&desc))) {
                std::wprintf(L"Adapter: %s (VID=0x%04X DID=0x%04X)\n",
                             desc.Description, desc.VendorId, desc.DeviceId);
            }
            ad->Release();
        }
        dd->Release();
    }

    PFN_D3DCompile d3dCompile = LoadD3DCompile();
    int passed = 0;
    if (TestClearReadback(dev, ctx)) ++passed;
    if (TestTriangleDraw(dev, ctx, d3dCompile)) ++passed;
    if (TestComputeDispatch(dev, ctx, d3dCompile)) ++passed;
    if (TestSwapChainPresent(dev, ctx)) ++passed;

    ctx->Release();
    dev->Release();
    std::printf("=== SUMMARY: %d / 4 PASSED ===\n", passed);
    return (passed == 4) ? 0 : 2;
}
