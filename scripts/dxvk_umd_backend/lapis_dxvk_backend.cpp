/*
 * lapis_dxvk_backend.cpp -- DXVK v2.5.3 standalone ARM64 backend for lapis_umd11.dll
 *
 * Replaces src/d3d11/d3d11_main.cpp and removes lib_dxgi link dependency so this DLL
 * has ZERO imports of dxgi.dll or d3d11.dll.
 */
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "../dxvk/dxvk_instance.h"
#include "d3d11_device.h"
#include "lapis_dxvk_backend.h"

namespace dxvk {
  Logger Logger::s_instance("lapis_dxvk_backend.log");
}

namespace {

  std::mutex  g_adapterMutex;
  std::string g_adapterName = "Qualcomm Adreno (TM) 750";

  class LapisStubAdapter final : public IDXGIAdapter1 {
  public:
    LapisStubAdapter() {
      std::memset(&m_desc, 0, sizeof(m_desc));
      wcscpy_s(m_desc.Description, L"Qualcomm Adreno (TM) 750");
      m_desc.VendorId              = 0x5143u;
      m_desc.DeviceId              = 0x0750u;
      m_desc.DedicatedVideoMemory  = 4ull * 1024ull * 1024ull * 1024ull;
      m_desc.SharedSystemMemory    = 4ull * 1024ull * 1024ull * 1024ull;
    }

    void UpdateFromVk(const VkPhysicalDeviceProperties& props) {
      std::memset(&m_desc, 0, sizeof(m_desc));
      size_t len = std::strlen(props.deviceName);
      if (len > 127) len = 127;
      for (size_t i = 0; i < len; ++i)
        m_desc.Description[i] = static_cast<WCHAR>(static_cast<unsigned char>(props.deviceName[i]));
      m_desc.Description[len]      = L'\0';
      m_desc.VendorId              = props.vendorID ? props.vendorID : 0x5143u;
      m_desc.DeviceId              = props.deviceID ? props.deviceID : 0x0750u;
      m_desc.DedicatedVideoMemory  = 4ull * 1024ull * 1024ull * 1024ull;
      m_desc.SharedSystemMemory    = 4ull * 1024ull * 1024ull * 1024ull;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
      if (!ppv) return E_POINTER;
      *ppv = nullptr;
      if (riid == __uuidof(IUnknown) ||
          riid == __uuidof(IDXGIObject) ||
          riid == __uuidof(IDXGIAdapter) ||
          riid == __uuidof(IDXGIAdapter1)) {
        *ppv = static_cast<IDXGIAdapter1*>(this);
        AddRef();
        return S_OK;
      }
      return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override  { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID, void** ppParent) override {
      if (ppParent) *ppParent = nullptr;
      return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE EnumOutputs(UINT, IDXGIOutput** ppOutput) override {
      if (ppOutput) *ppOutput = nullptr;
      return DXGI_ERROR_NOT_FOUND;
    }

    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_ADAPTER_DESC* pDesc) override {
      if (!pDesc) return E_INVALIDARG;
      std::memcpy(pDesc, &m_desc, sizeof(*pDesc));
      return S_OK;
    }

    HRESULT STDMETHODCALLTYPE CheckInterfaceSupport(REFGUID, LARGE_INTEGER* pUMDVersion) override {
      if (pUMDVersion) pUMDVersion->QuadPart = 0;
      return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_ADAPTER_DESC1* pDesc) override {
      if (!pDesc) return E_INVALIDARG;
      *pDesc = m_desc;
      return S_OK;
    }

  private:
    DXGI_ADAPTER_DESC1 m_desc;
  };

  LapisStubAdapter g_stubAdapter;

  template<typename T>
  void WriteLe(std::vector<uint8_t>& dst, size_t offset, T value) {
    for (size_t i = 0; i < sizeof(T); ++i)
      dst[offset + i] = static_cast<uint8_t>((value >> (8u * i)) & 0xFFu);
  }

  void Put32(std::vector<uint8_t>& dst, uint32_t v) {
    dst.push_back(static_cast<uint8_t>(v));
    dst.push_back(static_cast<uint8_t>(v >> 8));
    dst.push_back(static_cast<uint8_t>(v >> 16));
    dst.push_back(static_cast<uint8_t>(v >> 24));
  }

  bool IsPatchChunk(const char tag[4]) {
    return std::memcmp(tag, "PCSG", 4) == 0 || std::memcmp(tag, "PSG1", 4) == 0;
  }

  struct EncodedSig {
    const char* name;
    uint32_t    semIndex;
    uint32_t    sysVal;
  };

  EncodedSig EncodeSigEntry(const char tag[4], uint32_t sysVal, uint32_t reg) {
    EncodedSig out = { "TEXCOORD", reg, sysVal };
    if (!IsPatchChunk(tag))
      return out;
    switch (sysVal) {
      case 11: out = { "SV_TessFactor",       0u, 11u }; break;
      case 12: out = { "SV_TessFactor",       1u, 11u }; break;
      case 13: out = { "SV_TessFactor",       2u, 11u }; break;
      case 14: out = { "SV_TessFactor",       3u, 11u }; break;
      case 15: out = { "SV_InsideTessFactor", 0u, 12u }; break;
      case 16: out = { "SV_InsideTessFactor", 1u, 12u }; break;
      case 17: out = { "SV_TessFactor",       0u, 13u }; break;
      case 18: out = { "SV_TessFactor",       1u, 13u }; break;
      case 19: out = { "SV_TessFactor",       2u, 13u }; break;
      case 20: out = { "SV_InsideTessFactor", 0u, 14u }; break;
      case 21: out = { "SV_TessFactor",       0u, 15u }; break;
      case 22: out = { "SV_InsideTessFactor", 0u, 16u }; break;
      default: break;
    }
    return out;
  }

  void AppendSigChunk(std::vector<uint8_t>& blob,
                      const char tag[4],
                      const LapisSigEntry* entries,
                      uint32_t count) {
    if (count > 512u) count = 0u;
    const uint32_t entriesSize = count * 24u;
    const uint32_t nameBase = 8u + entriesSize;

    std::vector<EncodedSig> enc;
    std::vector<uint32_t> nameOff;
    enc.reserve(count);
    nameOff.reserve(count);

    uint32_t namesSize = 0u;
    for (uint32_t i = 0; i < count; ++i) {
      EncodedSig e = EncodeSigEntry(tag, entries[i].sysVal, entries[i].reg);
      enc.push_back(e);
      nameOff.push_back(nameBase + namesSize);
      namesSize += static_cast<uint32_t>(std::strlen(e.name) + 1u);
    }

    uint32_t dataLen = (nameBase + namesSize + 3u) & ~3u;
    blob.insert(blob.end(), tag, tag + 4);
    Put32(blob, dataLen);
    const size_t dataStart = blob.size();
    Put32(blob, count);
    Put32(blob, 8u);

    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t mask = entries[i].mask & 0xFu;
      const uint32_t compType = entries[i].compType ? entries[i].compType : 3u;
      Put32(blob, nameOff[i]);
      Put32(blob, enc[i].semIndex);
      Put32(blob, enc[i].sysVal);
      Put32(blob, compType);
      Put32(blob, entries[i].reg);
      Put32(blob, mask | (mask << 8));
    }
    for (const auto& e : enc) {
      const size_t n = std::strlen(e.name) + 1u;
      blob.insert(blob.end(), e.name, e.name + n);
    }
    while ((blob.size() - dataStart) < dataLen)
      blob.push_back(0);
  }

  struct SigChunkSpec {
    const char*          tag;
    const LapisSigEntry* entries;
    uint32_t             count;
  };

  HRESULT BuildDxbcMalloc(const uint8_t* code,
                          size_t codeBytes,
                          const char* codeTag,
                          const SigChunkSpec* sigs,
                          uint32_t nSigs,
                          uint8_t** ppOut,
                          size_t* pOutLen) {
    if (!ppOut || !pOutLen || !code || codeBytes < 8)
      return E_INVALIDARG;
    *ppOut = nullptr;
    *pOutLen = 0;

    std::vector<uint8_t> chunks;
    std::vector<uint32_t> offsets;
    offsets.reserve(nSigs + 1u);

    for (uint32_t i = 0; i < nSigs; ++i) {
      offsets.push_back(static_cast<uint32_t>(chunks.size()));
      AppendSigChunk(chunks, sigs[i].tag, sigs[i].entries, sigs[i].count);
    }

    offsets.push_back(static_cast<uint32_t>(chunks.size()));
    chunks.insert(chunks.end(), codeTag, codeTag + 4);
    Put32(chunks, static_cast<uint32_t>(codeBytes));
    chunks.insert(chunks.end(), code, code + codeBytes);

    const uint32_t chunkCount = static_cast<uint32_t>(offsets.size());
    const uint32_t fileHeaderSize = 32u;
    const uint32_t offsetTableSize = chunkCount * 4u;
    const uint32_t chunkBase = fileHeaderSize + offsetTableSize;
    const uint32_t fileSize = chunkBase + static_cast<uint32_t>(chunks.size());

    std::vector<uint8_t> out(fileSize, 0);
    std::memcpy(&out[0], "DXBC", 4);
    // DXVK DxbcHeader skips the 16-byte checksum at offset 4..19.
    WriteLe<uint32_t>(out, 20u, 1u);
    WriteLe<uint32_t>(out, 24u, fileSize);
    WriteLe<uint32_t>(out, 28u, chunkCount);
    for (uint32_t i = 0; i < chunkCount; ++i)
      WriteLe<uint32_t>(out, 32u + 4u * i, chunkBase + offsets[i]);
    std::memcpy(&out[chunkBase], chunks.data(), chunks.size());

    void* mem = std::malloc(out.size());
    if (!mem)
      return E_OUTOFMEMORY;
    std::memcpy(mem, out.data(), out.size());
    *ppOut = static_cast<uint8_t*>(mem);
    *pOutLen = out.size();
    return S_OK;
  }

} // namespace

extern "C" {

  HRESULT WINAPI LapisDxvkCreateDevice(
      UINT featureLevel,
      UINT flags,
      void** ppDevice,
      void** ppContext) {
    using namespace dxvk;
    if (!ppDevice)
      return E_INVALIDARG;
    *ppDevice = nullptr;
    if (ppContext)
      *ppContext = nullptr;

    try {
      Rc<DxvkInstance> dxvkInstance = new DxvkInstance(0);
      Rc<DxvkAdapter>  dxvkAdapter;

      for (uint32_t i = 0; ; ++i) {
        Rc<DxvkAdapter> a = dxvkInstance->enumAdapters(i);
        if (a == nullptr)
          break;
        if (dxvkAdapter == nullptr)
          dxvkAdapter = a;
        if (a->deviceProperties().vendorID == 0x5143u) {
          dxvkAdapter = a;
          break;
        }
      }

      if (dxvkAdapter == nullptr) {
        Logger::err("LapisDxvkCreateDevice: no Vulkan adapter found");
        return E_FAIL;
      }

      {
        std::lock_guard<std::mutex> lock(g_adapterMutex);
        const auto& props = dxvkAdapter->deviceProperties();
        g_stubAdapter.UpdateFromVk(props);
        if (props.deviceName[0])
          g_adapterName = props.deviceName;
      }

      D3D_FEATURE_LEVEL maxFl = D3D11Device::GetMaxFeatureLevel(dxvkInstance, dxvkAdapter);
      D3D_FEATURE_LEVEL devFl = maxFl;
      if (featureLevel != 0 && static_cast<D3D_FEATURE_LEVEL>(featureLevel) <= maxFl)
        devFl = static_cast<D3D_FEATURE_LEVEL>(featureLevel);

      Logger::info(str::format("LapisDxvkCreateDevice: adapter=", g_adapterName,
                               " maxFl=0x", std::hex, maxFl, " devFl=0x", devFl, std::dec));

      DxvkDeviceFeatures deviceFeatures = D3D11Device::GetDeviceFeatures(dxvkAdapter);
      Rc<DxvkDevice> dxvkDevice = dxvkAdapter->createDevice(dxvkInstance, deviceFeatures);

      Com<D3D11DXGIDevice> dxgiDev = new D3D11DXGIDevice(
        static_cast<IDXGIAdapter*>(&g_stubAdapter), nullptr, nullptr,
        dxvkInstance, dxvkAdapter, dxvkDevice,
        devFl, flags);

      ID3D11Device* d3dDev = nullptr;
      HRESULT hr = dxgiDev->QueryInterface(__uuidof(ID3D11Device), reinterpret_cast<void**>(&d3dDev));
      if (FAILED(hr) || !d3dDev)
        return FAILED(hr) ? hr : E_FAIL;

      *ppDevice = d3dDev;
      if (ppContext) {
        ID3D11DeviceContext* ctx = nullptr;
        d3dDev->GetImmediateContext(&ctx);
        *ppContext = ctx;
      }
      return S_OK;
    } catch (const DxvkError& e) {
      Logger::err(str::format("LapisDxvkCreateDevice: DxvkError: ", e.message()));
      return E_FAIL;
    } catch (...) {
      Logger::err("LapisDxvkCreateDevice: unknown exception");
      return E_FAIL;
    }
  }

  HRESULT WINAPI LapisDxvkWrapShader(
      const uint32_t* pCode,
      uint32_t codeDwords,
      const LapisSigEntry* pIn,
      uint32_t nIn,
      const LapisSigEntry* pOut,
      uint32_t nOut,
      const LapisSigEntry* pPatch,
      uint32_t nPatch,
      uint8_t** ppOut,
      size_t* pOutLen) {
    if (!pCode || codeDwords < 2u || !ppOut || !pOutLen)
      return E_INVALIDARG;

    // Pass through if caller already handed us a DXBC container.
    if (pCode[0] == 0x43425844u /* 'DXBC' */) {
      const size_t bytes = static_cast<size_t>(codeDwords) * 4u;
      void* mem = std::malloc(bytes);
      if (!mem) return E_OUTOFMEMORY;
      std::memcpy(mem, pCode, bytes);
      *ppOut = static_cast<uint8_t*>(mem);
      *pOutLen = bytes;
      return S_OK;
    }

    const uint32_t actualDwords = (pCode[1] != 0u && pCode[1] <= codeDwords) ? pCode[1] : codeDwords;
    const size_t codeBytes = static_cast<size_t>(actualDwords) * 4u;
    const char* codeTag = (((pCode[0] >> 4u) & 0xFu) >= 5u) ? "SHEX" : "SHDR";

    if (pPatch && nPatch > 0u) {
      const SigChunkSpec sigs[3] = {
        { "ISGN", pIn,    nIn    },
        { "OSGN", pOut,   nOut   },
        { "PCSG", pPatch, nPatch },
      };
      return BuildDxbcMalloc(reinterpret_cast<const uint8_t*>(pCode), codeBytes, codeTag, sigs, 3u, ppOut, pOutLen);
    }

    const SigChunkSpec sigs[2] = {
      { "ISGN", pIn,  nIn  },
      { "OSGN", pOut, nOut },
    };
    return BuildDxbcMalloc(reinterpret_cast<const uint8_t*>(pCode), codeBytes, codeTag, sigs, 2u, ppOut, pOutLen);
  }

  HRESULT WINAPI LapisDxvkBuildDummyInputLayoutVs(
      const LapisInputElemSig* pElems,
      uint32_t nElems,
      uint8_t** ppOut,
      size_t* pOutLen) {
    if (!ppOut || !pOutLen)
      return E_INVALIDARG;

    std::vector<LapisSigEntry> inSigs;
    inSigs.reserve(nElems);
    for (uint32_t i = 0; i < nElems; ++i) {
      LapisSigEntry e = {};
      e.sysVal   = 0u;
      e.reg      = pElems[i].inputReg;
      e.mask     = 0xFu;
      e.compType = pElems[i].compType ? pElems[i].compType : 3u;
      e.stream   = 0u;
      inSigs.push_back(e);
    }

    // Minimal vs_5_0 token stream: version, length=3, ret opcode
    static const uint32_t kEmptyVs50[3] = { 0x00010050u, 3u, 0x0100003Eu };
    const SigChunkSpec sigs[2] = {
      { "ISGN", inSigs.empty() ? nullptr : inSigs.data(), static_cast<uint32_t>(inSigs.size()) },
      { "OSGN", nullptr, 0u },
    };
    return BuildDxbcMalloc(reinterpret_cast<const uint8_t*>(kEmptyVs50), sizeof(kEmptyVs50), "SHEX", sigs, 2u, ppOut, pOutLen);
  }

  void WINAPI LapisDxvkFreeBlob(void* p) {
    std::free(p);
  }

  HRESULT WINAPI LapisDxvkGetAdapterName(char* buf, uint32_t bufLen) {
    if (!buf || bufLen == 0)
      return E_INVALIDARG;
    std::lock_guard<std::mutex> lock(g_adapterMutex);
    std::snprintf(buf, bufLen, "%s", g_adapterName.c_str());
    return S_OK;
  }

} // extern "C"
