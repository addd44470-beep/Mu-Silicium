#!/usr/bin/env python3
"""Apply Lapis Iris VPU33 H.264 D3D11VA patch to DXVK v2.5.3 source tree."""
import os
import re
import shutil
import sys


def replace_once(text: str, old: str, new: str, label: str) -> str:
    if old not in text:
        raise RuntimeError(f"Patch anchor not found for {label}")
    if text.count(old) != 1:
        raise RuntimeError(f"Patch anchor matched {text.count(old)} times for {label}")
    return text.replace(old, new, 1)


def replace_regex_once(text: str, pattern: str, repl: str, label: str) -> str:
    matches = list(re.finditer(pattern, text, re.MULTILINE | re.DOTALL))
    if len(matches) != 1:
        raise RuntimeError(f"Regex anchor matched {len(matches)} times for {label}")
    m = matches[0]
    return text[:m.start()] + repl + text[m.end():]


def main() -> None:
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <dxvk_src_dir>", file=sys.stderr)
        sys.exit(1)

    dxvk_src = os.path.abspath(sys.argv[1])
    patch_dir = os.path.dirname(os.path.abspath(__file__))
    d3d11_dir = os.path.join(dxvk_src, "src", "d3d11")

    if not os.path.isdir(d3d11_dir):
        raise RuntimeError(f"Not a DXVK source tree: {d3d11_dir}")

    # 1. Copy Lapis D3D11VA sources into src/d3d11/
    for fname in [
        "lapis_vpu_ioctl.h",
        "lapis_h264_annexb.h",
        "lapis_h264_annexb.cpp",
        "lapis_hevc_annexb.h",
        "lapis_hevc_annexb.cpp",
        "lapis_av1_obu.h",
        "lapis_av1_obu.cpp",
        "lapis_d3d11_video_decoder.h",
        "lapis_d3d11_video_decoder.cpp",
    ]:
        src = os.path.join(patch_dir, fname)
        dst = os.path.join(d3d11_dir, fname)
        shutil.copy2(src, dst)
        print(f"Copied {fname} -> {dst}")

    # 2. Patch src/d3d11/meson.build
    meson_path = os.path.join(d3d11_dir, "meson.build")
    with open(meson_path, "r", encoding="utf-8") as f:
        meson = f.read()
    meson = replace_once(
        meson,
        "  'd3d11_video.cpp',\n",
        "  'd3d11_video.cpp',\n"
        "  'lapis_h264_annexb.cpp',\n"
        "  'lapis_hevc_annexb.cpp',\n"
        "  'lapis_av1_obu.cpp',\n"
        "  'lapis_d3d11_video_decoder.cpp',\n",
        "meson.build d3d11_src",
    )
    with open(meson_path, "w", encoding="utf-8") as f:
        f.write(meson)
    print("Patched src/d3d11/meson.build")

    # 3. Patch src/d3d11/d3d11_context_imm.h (allow D3D11VideoDecoder to call EmitCs)
    imm_h_path = os.path.join(d3d11_dir, "d3d11_context_imm.h")
    with open(imm_h_path, "r", encoding="utf-8") as f:
        imm_h = f.read()
    imm_h = replace_once(
        imm_h,
        "    friend class D3D11VideoContext;\n",
        "    friend class D3D11VideoContext;\n    friend class D3D11VideoDecoder;\n",
        "d3d11_context_imm.h friend",
    )
    with open(imm_h_path, "w", encoding="utf-8") as f:
        f.write(imm_h)
    print("Patched src/d3d11/d3d11_context_imm.h")

    # 4. Patch src/d3d11/d3d11_texture.cpp (add transfer usage for D3D11_BIND_DECODER)
    tex_path = os.path.join(d3d11_dir, "d3d11_texture.cpp")
    with open(tex_path, "r", encoding="utf-8") as f:
        tex = f.read()
    tex = replace_once(
        tex,
        "    // Multi-plane formats need views to be created with color formats, and\n",
        "    if (m_desc.BindFlags & D3D11_BIND_DECODER) {\n"
        "      imageInfo.usage  |= VK_IMAGE_USAGE_TRANSFER_DST_BIT\n"
        "                       |  VK_IMAGE_USAGE_TRANSFER_SRC_BIT;\n"
        "      imageInfo.stages |= VK_PIPELINE_STAGE_TRANSFER_BIT;\n"
        "      imageInfo.access |= VK_ACCESS_TRANSFER_WRITE_BIT\n"
        "                       |  VK_ACCESS_TRANSFER_READ_BIT;\n"
        "    }\n\n"
        "    // Multi-plane formats need views to be created with color formats, and\n",
        "d3d11_texture.cpp D3D11_BIND_DECODER",
    )
    with open(tex_path, "w", encoding="utf-8") as f:
        f.write(tex)
    print("Patched src/d3d11/d3d11_texture.cpp")

    # 5. Patch src/d3d11/d3d11_device.cpp
    dev_path = os.path.join(d3d11_dir, "d3d11_device.cpp")
    with open(dev_path, "r", encoding="utf-8") as f:
        dev = f.read()

    dev = replace_once(
        dev,
        '#include "d3d11_video.h"\n',
        '#include "d3d11_video.h"\n#include "lapis_d3d11_video_decoder.h"\n',
        "d3d11_device.cpp include",
    )

    dev = replace_once(
        dev,
        "    // Mark everyting as CPU lockable\n"
        "    if (flags1 | flags2)\n"
        "      flags1 |= D3D11_FORMAT_SUPPORT_CPU_LOCKABLE;\n",
        "    // Expose NV12 as a D3D11VA hardware decoder output format\n"
        "    if (Format == DXGI_FORMAT_NV12) {\n"
        "      flags1 |= D3D11_FORMAT_SUPPORT_TEXTURE2D\n"
        "             |  D3D11_FORMAT_SUPPORT_DECODER_OUTPUT;\n"
        "    }\n\n"
        "    // Mark everyting as CPU lockable\n"
        "    if (flags1 | flags2)\n"
        "      flags1 |= D3D11_FORMAT_SUPPORT_CPU_LOCKABLE;\n",
        "d3d11_device.cpp GetFormatSupportFlags NV12",
    )

    dev = replace_regex_once(
        dev,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::CreateVideoDecoder\(\s*"
        r"const D3D11_VIDEO_DECODER_DESC\*\s+pVideoDesc,\s*"
        r"const D3D11_VIDEO_DECODER_CONFIG\*\s+pConfig,\s*"
        r"ID3D11VideoDecoder\*\*\s+ppDecoder\) \{\s*"
        r"Logger::err\(\"D3D11VideoDevice::CreateVideoDecoder: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::CreateVideoDecoder(\n"
        "    const D3D11_VIDEO_DECODER_DESC*                     pVideoDesc,\n"
        "    const D3D11_VIDEO_DECODER_CONFIG*                   pConfig,\n"
        "          ID3D11VideoDecoder**                          ppDecoder) {\n"
        "    if (!pVideoDesc || !pConfig || !ppDecoder)\n"
        "      return E_INVALIDARG;\n"
        "    *ppDecoder = nullptr;\n"
        "    try {\n"
        "      *ppDecoder = ref(new D3D11VideoDecoder(m_device, pVideoDesc, pConfig));\n"
        "      return S_OK;\n"
        "    } catch (const DxvkError& e) {\n"
        "      Logger::err(e.message());\n"
        "      return E_FAIL;\n"
        "    }\n"
        "  }",
        "CreateVideoDecoder",
    )

    dev = replace_regex_once(
        dev,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::CreateVideoDecoderOutputView\(\s*"
        r"ID3D11Resource\*\s+pResource,\s*"
        r"const D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC\*\s+pDesc,\s*"
        r"ID3D11VideoDecoderOutputView\*\*\s+ppVDOVView\) \{\s*"
        r"Logger::err\(\"D3D11VideoDevice::CreateVideoDecoderOutputView: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::CreateVideoDecoderOutputView(\n"
        "          ID3D11Resource*                               pResource,\n"
        "    const D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC*         pDesc,\n"
        "          ID3D11VideoDecoderOutputView**                ppVDOVView) {\n"
        "    if (!pResource || !pDesc || !ppVDOVView)\n"
        "      return E_INVALIDARG;\n"
        "    *ppVDOVView = nullptr;\n"
        "    try {\n"
        "      *ppVDOVView = ref(new D3D11VideoDecoderOutputView(m_device, pResource, *pDesc));\n"
        "      return S_OK;\n"
        "    } catch (const DxvkError& e) {\n"
        "      Logger::err(e.message());\n"
        "      return E_FAIL;\n"
        "    }\n"
        "  }",
        "CreateVideoDecoderOutputView",
    )

    dev = replace_regex_once(
        dev,
        r"  UINT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderProfileCount\(\) \{\s*"
        r"Logger::err\(\"D3D11VideoDevice::GetVideoDecoderProfileCount: Stub\"\);\s*"
        r"return 0;\s*\}",
        "  UINT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderProfileCount() {\n"
        "    return 4;\n"
        "  }",
        "GetVideoDecoderProfileCount",
    )

    dev = replace_regex_once(
        dev,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderProfile\(\s*"
        r"UINT\s+Index,\s*"
        r"GUID\*\s+pDecoderProfile\) \{\s*"
        r"Logger::err\(\"D3D11VideoDevice::GetVideoDecoderProfile: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderProfile(\n"
        "          UINT                                          Index,\n"
        "          GUID*                                         pDecoderProfile) {\n"
        "    if (!pDecoderProfile)\n"
        "      return E_INVALIDARG;\n"
        "    if (Index == 0) {\n"
        "      *pDecoderProfile = LAPIS_DXVA2_ModeH264_VLD_NoFGT;\n"
        "      return S_OK;\n"
        "    }\n"
        "    if (Index == 1) {\n"
        "      *pDecoderProfile = LAPIS_DXVA2_ModeHEVC_VLD_Main;\n"
        "      return S_OK;\n"
        "    }\n"
        "    if (Index == 2) {\n"
        "      *pDecoderProfile = LAPIS_DXVA2_ModeVP9_VLD_Profile0;\n"
        "      return S_OK;\n"
        "    }\n"
        "    if (Index == 3) {\n"
        "      *pDecoderProfile = LAPIS_DXVA2_ModeAV1_VLD_Profile0;\n"
        "      return S_OK;\n"
        "    }\n"
        "    return E_INVALIDARG;\n"
        "  }",
        "GetVideoDecoderProfile",
    )

    dev = replace_regex_once(
        dev,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::CheckVideoDecoderFormat\(\s*"
        r"const GUID\*\s+pDecoderProfile,\s*"
        r"DXGI_FORMAT\s+Format,\s*"
        r"BOOL\*\s+pSupported\) \{\s*"
        r"Logger::err\(\"D3D11VideoDevice::CheckVideoDecoderFormat: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::CheckVideoDecoderFormat(\n"
        "    const GUID*                                         pDecoderProfile,\n"
        "          DXGI_FORMAT                                   Format,\n"
        "          BOOL*                                         pSupported) {\n"
        "    if (!pDecoderProfile || !pSupported)\n"
        "      return E_INVALIDARG;\n"
        "    *pSupported = ((*pDecoderProfile == LAPIS_DXVA2_ModeH264_VLD_NoFGT\n"
        "                   || *pDecoderProfile == LAPIS_DXVA2_ModeHEVC_VLD_Main\n"
        "                   || *pDecoderProfile == LAPIS_DXVA2_ModeVP9_VLD_Profile0\n"
        "                   || *pDecoderProfile == LAPIS_DXVA2_ModeAV1_VLD_Profile0)\n"
        "                   && Format == DXGI_FORMAT_NV12) ? TRUE : FALSE;\n"
        "    return S_OK;\n"
        "  }",
        "CheckVideoDecoderFormat",
    )

    dev = replace_regex_once(
        dev,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderConfigCount\(\s*"
        r"const D3D11_VIDEO_DECODER_DESC\*\s+pDesc,\s*"
        r"UINT\*\s+pCount\) \{\s*"
        r"Logger::err\(\"D3D11VideoDevice::GetVideoDecoderConfigCount: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderConfigCount(\n"
        "    const D3D11_VIDEO_DECODER_DESC*                     pDesc,\n"
        "          UINT*                                         pCount) {\n"
        "    if (!pDesc || !pCount)\n"
        "      return E_INVALIDARG;\n"
        "    if ((pDesc->Guid == LAPIS_DXVA2_ModeH264_VLD_NoFGT\n"
        "      || pDesc->Guid == LAPIS_DXVA2_ModeHEVC_VLD_Main\n"
        "      || pDesc->Guid == LAPIS_DXVA2_ModeVP9_VLD_Profile0\n"
        "      || pDesc->Guid == LAPIS_DXVA2_ModeAV1_VLD_Profile0)\n"
        "     && pDesc->OutputFormat == DXGI_FORMAT_NV12) {\n"
        "      *pCount = 1;\n"
        "    } else {\n"
        "      *pCount = 0;\n"
        "    }\n"
        "    return S_OK;\n"
        "  }",
        "GetVideoDecoderConfigCount",
    )

    dev = replace_regex_once(
        dev,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderConfig\(\s*"
        r"const D3D11_VIDEO_DECODER_DESC\*\s+pDesc,\s*"
        r"UINT\s+Index,\s*"
        r"D3D11_VIDEO_DECODER_CONFIG\*\s+pConfig\) \{\s*"
        r"Logger::err\(\"D3D11VideoDevice::GetVideoDecoderConfig: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoDevice::GetVideoDecoderConfig(\n"
        "    const D3D11_VIDEO_DECODER_DESC*                     pDesc,\n"
        "          UINT                                          Index,\n"
        "          D3D11_VIDEO_DECODER_CONFIG*                   pConfig) {\n"
        "    if (!pDesc || !pConfig)\n"
        "      return E_INVALIDARG;\n"
        "    if (Index != 0\n"
        "     || (pDesc->Guid != LAPIS_DXVA2_ModeH264_VLD_NoFGT\n"
        "      && pDesc->Guid != LAPIS_DXVA2_ModeHEVC_VLD_Main\n"
        "      && pDesc->Guid != LAPIS_DXVA2_ModeVP9_VLD_Profile0\n"
        "      && pDesc->Guid != LAPIS_DXVA2_ModeAV1_VLD_Profile0)\n"
        "     || pDesc->OutputFormat != DXGI_FORMAT_NV12)\n"
        "      return E_INVALIDARG;\n"
        "    std::memset(pConfig, 0, sizeof(*pConfig));\n"
        "    pConfig->guidConfigBitstreamEncryption = LAPIS_DXVA_NoEncrypt;\n"
        "    pConfig->ConfigBitstreamRaw            = (pDesc->Guid == LAPIS_DXVA2_ModeH264_VLD_NoFGT) ? 2 : 1;\n"
        "    pConfig->ConfigMBcontrolRasterOrder    = 1;\n"
        "    pConfig->ConfigResidDiffAccelerator    = 1;\n"
        "    return S_OK;\n"
        "  }",
        "GetVideoDecoderConfig",
    )

    with open(dev_path, "w", encoding="utf-8") as f:
        f.write(dev)
    print("Patched src/d3d11/d3d11_device.cpp")

    # 6. Patch src/d3d11/d3d11_video.cpp
    vid_path = os.path.join(d3d11_dir, "d3d11_video.cpp")
    with open(vid_path, "r", encoding="utf-8") as f:
        vid = f.read()

    vid = replace_once(
        vid,
        "      case D3D11_VPIV_DIMENSION_TEXTURE2D:\n"
        "        viewInfo.viewType   = VK_IMAGE_VIEW_TYPE_2D;\n"
        "        viewInfo.mipIndex   = m_desc.Texture2D.MipSlice;\n"
        "        viewInfo.mipCount   = 1;\n"
        "        viewInfo.layerIndex = 0;\n"
        "        viewInfo.layerCount = 1;\n"
        "        break;\n",
        "      case D3D11_VPIV_DIMENSION_TEXTURE2D:\n"
        "        viewInfo.viewType   = VK_IMAGE_VIEW_TYPE_2D;\n"
        "        viewInfo.mipIndex   = m_desc.Texture2D.MipSlice;\n"
        "        viewInfo.mipCount   = 1;\n"
        "        viewInfo.layerIndex = m_desc.Texture2D.ArraySlice;\n"
        "        viewInfo.layerCount = 1;\n"
        "        break;\n",
        "D3D11VideoProcessorInputView ArraySlice",
    )

    vid = replace_once(
        vid,
        '#include "d3d11_video.h"\n',
        '#include "d3d11_video.h"\n#include "lapis_d3d11_video_decoder.h"\n',
        "d3d11_video.cpp include",
    )

    vid = replace_regex_once(
        vid,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoContext::GetDecoderBuffer\(\s*"
        r"ID3D11VideoDecoder\*\s+pDecoder,\s*"
        r"D3D11_VIDEO_DECODER_BUFFER_TYPE\s+Type,\s*"
        r"UINT\*\s+BufferSize,\s*"
        r"void\*\*\s+ppBuffer\) \{\s*"
        r"Logger::err\(\"D3D11VideoContext::GetDecoderBuffer: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoContext::GetDecoderBuffer(\n"
        "          ID3D11VideoDecoder*             pDecoder,\n"
        "          D3D11_VIDEO_DECODER_BUFFER_TYPE Type,\n"
        "          UINT*                           BufferSize,\n"
        "          void**                          ppBuffer) {\n"
        "    if (!pDecoder)\n"
        "      return E_INVALIDARG;\n"
        "    return static_cast<D3D11VideoDecoder*>(pDecoder)->GetBuffer(Type, BufferSize, ppBuffer);\n"
        "  }",
        "GetDecoderBuffer",
    )

    vid = replace_regex_once(
        vid,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoContext::ReleaseDecoderBuffer\(\s*"
        r"ID3D11VideoDecoder\*\s+pDecoder,\s*"
        r"D3D11_VIDEO_DECODER_BUFFER_TYPE\s+Type\) \{\s*"
        r"Logger::err\(\"D3D11VideoContext::ReleaseDecoderBuffer: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoContext::ReleaseDecoderBuffer(\n"
        "          ID3D11VideoDecoder*             pDecoder,\n"
        "          D3D11_VIDEO_DECODER_BUFFER_TYPE Type) {\n"
        "    if (!pDecoder)\n"
        "      return E_INVALIDARG;\n"
        "    return static_cast<D3D11VideoDecoder*>(pDecoder)->ReleaseBuffer(Type);\n"
        "  }",
        "ReleaseDecoderBuffer",
    )

    vid = replace_regex_once(
        vid,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoContext::DecoderBeginFrame\(\s*"
        r"ID3D11VideoDecoder\*\s+pDecoder,\s*"
        r"ID3D11VideoDecoderOutputView\*\s+pView,\s*"
        r"UINT\s+KeySize,\s*"
        r"const void\*\s+pKey\) \{\s*"
        r"Logger::err\(\"D3D11VideoContext::DecoderBeginFrame: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoContext::DecoderBeginFrame(\n"
        "          ID3D11VideoDecoder*             pDecoder,\n"
        "          ID3D11VideoDecoderOutputView*   pView,\n"
        "          UINT                            KeySize,\n"
        "    const void*                           pKey) {\n"
        "    (void)KeySize;\n"
        "    (void)pKey;\n"
        "    if (!pDecoder)\n"
        "      return E_INVALIDARG;\n"
        "    D3D10DeviceLock lock = m_ctx->LockContext();\n"
        "    return static_cast<D3D11VideoDecoder*>(pDecoder)->BeginFrame(m_ctx, pView);\n"
        "  }",
        "DecoderBeginFrame",
    )

    vid = replace_regex_once(
        vid,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoContext::DecoderEndFrame\(\s*"
        r"ID3D11VideoDecoder\*\s+pDecoder\) \{\s*"
        r"Logger::err\(\"D3D11VideoContext::DecoderEndFrame: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoContext::DecoderEndFrame(\n"
        "          ID3D11VideoDecoder*             pDecoder) {\n"
        "    if (!pDecoder)\n"
        "      return E_INVALIDARG;\n"
        "    D3D10DeviceLock lock = m_ctx->LockContext();\n"
        "    return static_cast<D3D11VideoDecoder*>(pDecoder)->EndFrame(m_ctx);\n"
        "  }",
        "DecoderEndFrame",
    )

    vid = replace_once(
        vid,
        "      BlitStream(streamState, &pStreams[i]);\n",
        "      if (pStreams[i].pInputSurface) {\n"
        "        Com<ID3D11Resource> inRes;\n"
        "        pStreams[i].pInputSurface->GetResource(&inRes);\n"
        "        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inDesc = { };\n"
        "        pStreams[i].pInputSurface->GetDesc(&inDesc);\n"
        "        if (inRes != nullptr && inDesc.ViewDimension == D3D11_VPIV_DIMENSION_TEXTURE2D)\n"
        "          LapisSyncVideoDecoderSlice(m_ctx, inRes.ptr(), inDesc.Texture2D.ArraySlice);\n"
        "      }\n\n"
        "      BlitStream(streamState, &pStreams[i]);\n",
        "VideoProcessorBlt SyncSlice",
    )

    vid = replace_regex_once(
        vid,
        r"  HRESULT STDMETHODCALLTYPE D3D11VideoContext::SubmitDecoderBuffers\(\s*"
        r"ID3D11VideoDecoder\*\s+pDecoder,\s*"
        r"UINT\s+BufferCount,\s*"
        r"const D3D11_VIDEO_DECODER_BUFFER_DESC\*\s+pBufferDescs\) \{\s*"
        r"Logger::err\(\"D3D11VideoContext::SubmitDecoderBuffers: Stub\"\);\s*"
        r"return E_NOTIMPL;\s*\}",
        "  HRESULT STDMETHODCALLTYPE D3D11VideoContext::SubmitDecoderBuffers(\n"
        "          ID3D11VideoDecoder*             pDecoder,\n"
        "          UINT                            BufferCount,\n"
        "    const D3D11_VIDEO_DECODER_BUFFER_DESC* pBufferDescs) {\n"
        "    if (!pDecoder)\n"
        "      return E_INVALIDARG;\n"
        "    return static_cast<D3D11VideoDecoder*>(pDecoder)->SubmitBuffers(BufferCount, pBufferDescs);\n"
        "  }",
        "SubmitDecoderBuffers",
    )

    with open(vid_path, "w", encoding="utf-8") as f:
        f.write(vid)
    print("Patched src/d3d11/d3d11_video.cpp")

    # 7. Patch src/dxvk/dxvk_memory.cpp (force dedicated allocation for NV12 Texture2DArray decoder pools)
    mem_path = os.path.join(dxvk_src, "src", "dxvk", "dxvk_memory.cpp")
    with open(mem_path, "r", encoding="utf-8") as f:
        mem = f.read()
    mem = replace_once(
        mem,
        "    // For shared resources, we always require a dedicated allocation\n"
        "    if (next) {\n"
        "      dedicatedRequirements.requiresDedicatedAllocation = VK_TRUE;\n"
        "      dedicatedRequirements.prefersDedicatedAllocation = VK_TRUE;\n"
        "    }\n",
        "    // For shared resources, we always require a dedicated allocation\n"
        "    if (next) {\n"
        "      dedicatedRequirements.requiresDedicatedAllocation = VK_TRUE;\n"
        "      dedicatedRequirements.prefersDedicatedAllocation = VK_TRUE;\n"
        "    }\n\n"
        "    // Force dedicated >=36 MiB allocation for multi-plane NV12 image arrays (D3D11VA decoder pools)\n"
        "    if (createInfo.format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM && createInfo.arrayLayers > 1) {\n"
        "      dedicatedRequirements.requiresDedicatedAllocation = VK_TRUE;\n"
        "      dedicatedRequirements.prefersDedicatedAllocation = VK_TRUE;\n"
        "      if (requirements.memoryRequirements.size < (36ull << 20))\n"
        "        requirements.memoryRequirements.size = (36ull << 20);\n"
        "    }\n",
        "dxvk_memory.cpp NV12 array dedicated allocation",
    )
    with open(mem_path, "w", encoding="utf-8") as f:
        f.write(mem)
    print("Patched src/dxvk/dxvk_memory.cpp")

    # 8. Patch src/d3d11/d3d11_context.cpp (sync pending VPU slice before CopySubresourceRegion reads it)
    ctx_path = os.path.join(d3d11_dir, "d3d11_context.cpp")
    with open(ctx_path, "r", encoding="utf-8") as f:
        ctx = f.read()
    ctx = replace_once(
        ctx,
        '#include "d3d11_context.h"\n',
        '#include "d3d11_context.h"\n#include "lapis_d3d11_video_decoder.h"\n',
        "d3d11_context.cpp include",
    )
    ctx = replace_once(
        ctx,
        "      CopyImage(\n"
        "        dstTexture, &dstLayers, dstOffset,\n"
        "        srcTexture, &srcLayers, srcOffset,\n"
        "        srcExtent);\n",
        "      if (srcTexture->Desc()->BindFlags & D3D11_BIND_DECODER)\n"
        "        LapisSyncVideoDecoderSlice(static_cast<ContextType*>(this), pSrcResource, srcLayers.baseArrayLayer);\n\n"
        "      CopyImage(\n"
        "        dstTexture, &dstLayers, dstOffset,\n"
        "        srcTexture, &srcLayers, srcOffset,\n"
        "        srcExtent);\n",
        "d3d11_context.cpp CopySubresourceRegionBase sync",
    )
    ctx = replace_once(
        ctx,
        "      // The subresource count must match as well\n"
        "      if (dstDesc->ArraySize != srcDesc->ArraySize\n"
        "       || dstDesc->MipLevels != srcDesc->MipLevels)\n"
        "        return;\n",
        "      // The subresource count must match as well\n"
        "      if (dstDesc->ArraySize != srcDesc->ArraySize\n"
        "       || dstDesc->MipLevels != srcDesc->MipLevels)\n"
        "        return;\n\n"
        "      if (srcDesc->BindFlags & D3D11_BIND_DECODER) {\n"
        "        for (uint32_t s = 0; s < srcDesc->ArraySize; s++)\n"
        "          LapisSyncVideoDecoderSlice(static_cast<ContextType*>(this), pSrcResource, s);\n"
        "      }\n",
        "d3d11_context.cpp CopyResource sync",
    )
    ctx = replace_once(
        ctx,
        "    SetShaderResources<DxbcProgramType::PixelShader>(\n"
        "      StartSlot, NumViews, ppShaderResourceViews);\n",
        "    if (ppShaderResourceViews && LapisHasActiveVideoDecoders()) {\n"
        "      for (UINT i = 0; i < NumViews; i++) {\n"
        "        if (ppShaderResourceViews[i]) {\n"
        "          Com<ID3D11Resource> res;\n"
        "          ppShaderResourceViews[i]->GetResource(&res);\n"
        "          auto tex = res != nullptr ? GetCommonTexture(res.ptr()) : nullptr;\n"
        "          if (tex && (tex->Desc()->BindFlags & D3D11_BIND_DECODER)) {\n"
        "            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = { };\n"
        "            ppShaderResourceViews[i]->GetDesc(&srvDesc);\n"
        "            UINT slice = (srvDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY)\n"
        "              ? srvDesc.Texture2DArray.FirstArraySlice : 0u;\n"
        "            LapisSyncVideoDecoderSlice(static_cast<ContextType*>(this), res.ptr(), slice);\n"
        "          }\n"
        "        }\n"
        "      }\n"
        "    }\n\n"
        "    SetShaderResources<DxbcProgramType::PixelShader>(\n"
        "      StartSlot, NumViews, ppShaderResourceViews);\n",
        "d3d11_context.cpp PSSetShaderResources sync",
    )
    with open(ctx_path, "w", encoding="utf-8") as f:
        f.write(ctx)
    print("Patched src/d3d11/d3d11_context.cpp")

    print("SUCCESS: DXVK D3D11VA patch applied cleanly.")


if __name__ == "__main__":
    main()
