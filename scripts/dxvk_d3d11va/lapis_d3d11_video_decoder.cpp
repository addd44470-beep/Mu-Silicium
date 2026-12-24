#include "lapis_d3d11_video_decoder.h"
#include "d3d11_context_imm.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>

namespace dxvk {

  namespace {

    static std::mutex g_decodersMutex;
    static std::vector<D3D11VideoDecoder*> g_decoders;
    static std::atomic<uint32_t> g_decoderCount{ 0 };

    static bool IsLapisD3d11vaDebugEnabled() {
      char env[16] = { };
      if (GetEnvironmentVariableA("LAPIS_D3D11VA_DEBUG", env, sizeof(env)) > 0 && env[0] == '1')
        return true;
      DWORD attr = GetFileAttributesA("C:\\lapis_vpu\\d3d11va.debug");
      return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
    }

    static void LapisVaLog(bool enabled, const char* fmt, ...) {
      if (!enabled)
        return;
      char msg[512];
      va_list ap;
      va_start(ap, fmt);
      vsnprintf(msg, sizeof(msg), fmt, ap);
      va_end(ap);
      Logger::info(msg);
      OutputDebugStringA(msg);
      OutputDebugStringA("\n");
    }

    static bool ParamsRequireSpsPps(
      const lapis_va::LapisDXVA_PicParams_H264& a,
      const lapis_va::LapisDXVA_PicParams_H264& b) {
      return a.wFrameWidthInMbsMinus1 != b.wFrameWidthInMbsMinus1
          || a.wFrameHeightInMbsMinus1 != b.wFrameHeightInMbsMinus1
          || a.num_ref_frames != b.num_ref_frames
          || a.chroma_format_idc != b.chroma_format_idc
          || a.bit_depth_luma_minus8 != b.bit_depth_luma_minus8
          || a.bit_depth_chroma_minus8 != b.bit_depth_chroma_minus8
          || a.frame_mbs_only_flag != b.frame_mbs_only_flag
          || a.MbaffFrameFlag != b.MbaffFrameFlag
          || a.transform_8x8_mode_flag != b.transform_8x8_mode_flag
          || a.weighted_pred_flag != b.weighted_pred_flag
          || a.weighted_bipred_idc != b.weighted_bipred_idc
          || a.constrained_intra_pred_flag != b.constrained_intra_pred_flag
          || a.pic_init_qp_minus26 != b.pic_init_qp_minus26
          || a.pic_init_qs_minus26 != b.pic_init_qs_minus26
          || a.chroma_qp_index_offset != b.chroma_qp_index_offset
          || a.second_chroma_qp_index_offset != b.second_chroma_qp_index_offset
          || a.num_ref_idx_l0_active_minus1 != b.num_ref_idx_l0_active_minus1
          || a.num_ref_idx_l1_active_minus1 != b.num_ref_idx_l1_active_minus1
          || a.log2_max_frame_num_minus4 != b.log2_max_frame_num_minus4
          || a.pic_order_cnt_type != b.pic_order_cnt_type
          || a.log2_max_pic_order_cnt_lsb_minus4 != b.log2_max_pic_order_cnt_lsb_minus4
          || a.direct_8x8_inference_flag != b.direct_8x8_inference_flag
          || a.entropy_coding_mode_flag != b.entropy_coding_mode_flag
          || a.pic_order_present_flag != b.pic_order_present_flag
          || a.deblocking_filter_control_present_flag != b.deblocking_filter_control_present_flag
          || a.redundant_pic_cnt_present_flag != b.redundant_pic_cnt_present_flag;
    }

    static bool HevcParamsRequireSets(
      const lapis_va::LapisDXVA_PicParams_HEVC& a,
      const lapis_va::LapisDXVA_PicParams_HEVC& b) {
      return a.PicWidthInMinCbsY != b.PicWidthInMinCbsY
          || a.PicHeightInMinCbsY != b.PicHeightInMinCbsY
          || a.wFormatAndSequenceInfoFlags != b.wFormatAndSequenceInfoFlags
          || a.sps_max_dec_pic_buffering_minus1 != b.sps_max_dec_pic_buffering_minus1
          || a.log2_min_luma_coding_block_size_minus3 != b.log2_min_luma_coding_block_size_minus3
          || a.log2_diff_max_min_luma_coding_block_size != b.log2_diff_max_min_luma_coding_block_size
          || a.log2_min_transform_block_size_minus2 != b.log2_min_transform_block_size_minus2
          || a.log2_diff_max_min_transform_block_size != b.log2_diff_max_min_transform_block_size
          || a.max_transform_hierarchy_depth_inter != b.max_transform_hierarchy_depth_inter
          || a.max_transform_hierarchy_depth_intra != b.max_transform_hierarchy_depth_intra
          || a.num_ref_idx_l0_default_active_minus1 != b.num_ref_idx_l0_default_active_minus1
          || a.num_ref_idx_l1_default_active_minus1 != b.num_ref_idx_l1_default_active_minus1
          || a.init_qp_minus26 != b.init_qp_minus26
          || a.dwCodingParamToolFlags != b.dwCodingParamToolFlags
          || a.pps_cb_qp_offset != b.pps_cb_qp_offset
          || a.pps_cr_qp_offset != b.pps_cr_qp_offset
          || a.num_tile_columns_minus1 != b.num_tile_columns_minus1
          || a.num_tile_rows_minus1 != b.num_tile_rows_minus1
          || a.pps_beta_offset_div2 != b.pps_beta_offset_div2
          || a.pps_tc_offset_div2 != b.pps_tc_offset_div2;
    }

    static bool Av1ParamsRequireSeqHdr(
      const lapis_va::LapisDXVA_PicParams_AV1& a,
      const lapis_va::LapisDXVA_PicParams_AV1& b) {
      return a.max_width != b.max_width
          || a.max_height != b.max_height
          || a.bitdepth != b.bitdepth
          || a.seq_profile != b.seq_profile
          || a.order_hint_bits != b.order_hint_bits
          || a.coding.use_128x128_superblock != b.coding.use_128x128_superblock
          || a.coding.cdef != b.coding.cdef
          || a.coding.restoration != b.coding.restoration
          || a.coding.superres != b.coding.superres
          || a.coding.film_grain != b.coding.film_grain
          || a.format.mono_chrome != b.format.mono_chrome;
    }

  } // namespace


  // ---- D3D11VideoDecoderOutputView ----

  D3D11VideoDecoderOutputView::D3D11VideoDecoderOutputView(
          D3D11Device*                                pDevice,
          ID3D11Resource*                             pResource,
    const D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC&       Desc)
  : D3D11DeviceChild<ID3D11VideoDecoderOutputView>(pDevice),
    m_resource(pResource),
    m_desc(Desc) {
    if (!pResource)
      throw DxvkError("D3D11VideoDecoderOutputView: null resource");
    if (Desc.ViewDimension != D3D11_VDOV_DIMENSION_TEXTURE2D)
      throw DxvkError("D3D11VideoDecoderOutputView: unsupported ViewDimension");

    D3D11CommonTexture* tex = GetCommonTexture();
    if (!tex || tex->Desc()->Format != DXGI_FORMAT_NV12)
      throw DxvkError("D3D11VideoDecoderOutputView: resource must be DXGI_FORMAT_NV12 texture2D");
  }


  D3D11VideoDecoderOutputView::~D3D11VideoDecoderOutputView() {

  }


  HRESULT STDMETHODCALLTYPE D3D11VideoDecoderOutputView::QueryInterface(
          REFIID                                      riid,
          void**                                      ppvObject) {
    if (!ppvObject)
      return E_POINTER;
    *ppvObject = nullptr;

    if (riid == __uuidof(IUnknown)
     || riid == __uuidof(ID3D11DeviceChild)
     || riid == __uuidof(ID3D11View)
     || riid == __uuidof(ID3D11VideoDecoderOutputView)) {
      *ppvObject = ref(this);
      return S_OK;
    }

    if (logQueryInterfaceError(__uuidof(ID3D11VideoDecoderOutputView), riid)) {
      Logger::warn("D3D11VideoDecoderOutputView::QueryInterface: Unknown interface query");
      Logger::warn(str::format(riid));
    }

    return E_NOINTERFACE;
  }


  void STDMETHODCALLTYPE D3D11VideoDecoderOutputView::GetResource(
          ID3D11Resource**                            ppResource) {
    *ppResource = m_resource.ref();
  }


  void STDMETHODCALLTYPE D3D11VideoDecoderOutputView::GetDesc(
          D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC*       pDesc) {
    *pDesc = m_desc;
  }


  // ---- D3D11VideoDecoder ----

  D3D11VideoDecoder::D3D11VideoDecoder(
          D3D11Device*                    pDevice,
    const D3D11_VIDEO_DECODER_DESC*       pVideoDesc,
    const D3D11_VIDEO_DECODER_CONFIG*     pConfig)
  : D3D11DeviceChild<ID3D11VideoDecoder>(pDevice),
    m_videoDesc(*pVideoDesc),
    m_config(*pConfig),
    m_debugLog(IsLapisD3d11vaDebugEnabled()) {
    if (m_videoDesc.Guid == LAPIS_DXVA2_ModeH264_VLD_NoFGT) {
      m_vpuCodec = 1; // AVC / H.264
    } else if (m_videoDesc.Guid == LAPIS_DXVA2_ModeHEVC_VLD_Main) {
      m_vpuCodec = 3; // HEVC Main
    } else if (m_videoDesc.Guid == LAPIS_DXVA2_ModeVP9_VLD_Profile0) {
      m_vpuCodec = 5; // VP9 Profile 0
    } else if (m_videoDesc.Guid == LAPIS_DXVA2_ModeAV1_VLD_Profile0) {
      m_vpuCodec = 7; // AV1 Profile 0
    } else {
      throw DxvkError("D3D11VideoDecoder: unsupported decode profile");
    }
    if (m_videoDesc.OutputFormat != DXGI_FORMAT_NV12)
      throw DxvkError("D3D11VideoDecoder: only DXGI_FORMAT_NV12 output is supported");
    if (m_videoDesc.SampleWidth == 0 || m_videoDesc.SampleHeight == 0)
      throw DxvkError("D3D11VideoDecoder: invalid dimensions");

    // Pre-allocate staging buffers
    size_t ppSize = std::max({
      sizeof(lapis_va::LapisDXVA_PicParams_H264),
      sizeof(lapis_va::LapisDXVA_PicParams_HEVC),
      sizeof(lapis_va::LapisDXVA_PicParams_AV1)
    });
    size_t slSize = std::max(
      sizeof(lapis_va::LapisDXVA_Slice_H264_Short),
      sizeof(lapis_va::LapisDXVA_Tile_AV1)) * 256u;
    m_picParamsBuf.resize(ppSize, 0);
    m_qmatrixBuf.resize(sizeof(lapis_va::LapisDXVA_Qmatrix_H264), 0);
    m_sliceCtrlBuf.resize(slSize, 0);
    m_bitstreamBuf.resize(4u * 1024u * 1024u, 0);

    UINT32 strideAligned = (m_videoDesc.SampleWidth + 255u) & ~255u;
    UINT32 scanAligned   = (m_videoDesc.SampleHeight + 63u) & ~63u;
    m_frameIoBuf.resize(sizeof(LAPIS_VPU_FRAME_HDR) + size_t(strideAligned) * scanAligned * 3u / 2u + 4096u, 0);

    OpenVpuSession();

    {
      std::lock_guard<std::mutex> regLock(g_decodersMutex);
      g_decoders.push_back(this);
      g_decoderCount.store(uint32_t(g_decoders.size()), std::memory_order_release);
    }
  }


  D3D11VideoDecoder::~D3D11VideoDecoder() {
    {
      std::lock_guard<std::mutex> regLock(g_decodersMutex);
      g_decoders.erase(std::remove(g_decoders.begin(), g_decoders.end(), this), g_decoders.end());
      g_decoderCount.store(uint32_t(g_decoders.size()), std::memory_order_release);
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    CloseVpuSession();
  }


  void D3D11VideoDecoder::OpenVpuSession() {
    m_vpuHandle = CreateFileW(
      LAPIS_VPU_USER_W,
      GENERIC_READ | GENERIC_WRITE,
      FILE_SHARE_READ | FILE_SHARE_WRITE,
      nullptr,
      OPEN_EXISTING,
      FILE_ATTRIBUTE_NORMAL,
      nullptr);

    if (m_vpuHandle == INVALID_HANDLE_VALUE) {
      DWORD err = GetLastError();
      throw DxvkError(str::format("LapisD3D11VA: CreateFileW(\\\\.\\LapisVpu) failed err=", err));
    }

    LAPIS_VPU_OPEN_REQ openReq = { };
    openReq.Codec       = m_vpuCodec;
    openReq.Width       = m_videoDesc.SampleWidth;
    openReq.Height      = m_videoDesc.SampleHeight;
    openReq.ColorFormat = 1; // NV12

    LAPIS_VPU_OPEN_RESP openResp = { };
    DWORD bytesRet = 0;
    if (!DeviceIoControl(
          m_vpuHandle,
          IOCTL_LAPIS_VPU_OPEN_SESSION,
          &openReq, sizeof(openReq),
          &openResp, sizeof(openResp),
          &bytesRet, nullptr)
        || openResp.Status != 0) {
      DWORD err = GetLastError();
      CloseHandle(m_vpuHandle);
      m_vpuHandle = INVALID_HANDLE_VALUE;
      throw DxvkError(str::format("LapisD3D11VA: OPEN_SESSION failed err=", err, " status=", openResp.Status));
    }

    m_sessionId = openResp.SessionId;

    LAPIS_VPU_SESSION_ID_REQ startReq = { m_sessionId };
    if (!DeviceIoControl(
          m_vpuHandle,
          IOCTL_LAPIS_VPU_START_STREAM,
          &startReq, sizeof(startReq),
          nullptr, 0,
          &bytesRet, nullptr)) {
      DWORD err = GetLastError();
      DeviceIoControl(m_vpuHandle, IOCTL_LAPIS_VPU_CLOSE_SESSION, &startReq, sizeof(startReq), nullptr, 0, &bytesRet, nullptr);
      CloseHandle(m_vpuHandle);
      m_vpuHandle = INVALID_HANDLE_VALUE;
      m_sessionId = 0;
      throw DxvkError(str::format("LapisD3D11VA: START_STREAM failed err=", err));
    }

    m_streamOn = true;
    LapisVaLog(m_debugLog,
      "[LapisD3D11VA] Opened codec=%u session=%u %ux%u stride=%u scan=%u minOut=%u",
      m_vpuCodec, m_sessionId, m_videoDesc.SampleWidth, m_videoDesc.SampleHeight,
      openResp.Stride, openResp.Scanlines, openResp.MinOutBuffers);
  }


  void D3D11VideoDecoder::CloseVpuSession() {
    std::memset(m_av1SlotTex, 0xFF, sizeof(m_av1SlotTex));
    std::memset(m_av1SlotSeq, 0, sizeof(m_av1SlotSeq));
    std::memset(m_av1RefOrderHints, 0, sizeof(m_av1RefOrderHints));
    m_av1Pending.valid = false;
    m_av1Pending.view = nullptr;
    m_av1Pending.tiles.clear();
    m_av1Pending.bitstream.clear();
    m_av1Seq = 0;
    m_pendingViews.clear();
    m_currentView = nullptr;

    if (m_vpuHandle != INVALID_HANDLE_VALUE) {
      DWORD bytesRet = 0;
      if (m_sessionId != 0) {
        LAPIS_VPU_SESSION_ID_REQ req = { m_sessionId };
        if (m_streamOn) {
          DeviceIoControl(m_vpuHandle, IOCTL_LAPIS_VPU_STOP_STREAM, &req, sizeof(req), nullptr, 0, &bytesRet, nullptr);
          m_streamOn = false;
        }
        DeviceIoControl(m_vpuHandle, IOCTL_LAPIS_VPU_CLOSE_SESSION, &req, sizeof(req), nullptr, 0, &bytesRet, nullptr);
        LapisVaLog(m_debugLog,
          "[LapisD3D11VA] Closed session=%u submitted=%llu decoded=%llu",
          m_sessionId,
          (unsigned long long)m_framesSubmitted,
          (unsigned long long)m_framesDecoded);
        m_sessionId = 0;
      }
      CloseHandle(m_vpuHandle);
      m_vpuHandle = INVALID_HANDLE_VALUE;
    }
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoDecoder::QueryInterface(
          REFIID                          riid,
          void**                          ppvObject) {
    if (!ppvObject)
      return E_POINTER;
    *ppvObject = nullptr;

    if (riid == __uuidof(IUnknown)
     || riid == __uuidof(ID3D11DeviceChild)
     || riid == __uuidof(ID3D11VideoDecoder)) {
      *ppvObject = ref(this);
      return S_OK;
    }

    if (logQueryInterfaceError(__uuidof(ID3D11VideoDecoder), riid)) {
      Logger::warn("D3D11VideoDecoder::QueryInterface: Unknown interface query");
      Logger::warn(str::format(riid));
    }

    return E_NOINTERFACE;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoDecoder::GetCreationParameters(
          D3D11_VIDEO_DECODER_DESC*       pVideoDesc,
          D3D11_VIDEO_DECODER_CONFIG*     pConfig) {
    if (pVideoDesc) *pVideoDesc = m_videoDesc;
    if (pConfig)    *pConfig    = m_config;
    return S_OK;
  }


  HRESULT STDMETHODCALLTYPE D3D11VideoDecoder::GetDriverHandle(
          HANDLE*                         pDriverHandle) {
    if (!pDriverHandle)
      return E_INVALIDARG;
    *pDriverHandle = nullptr;
    return E_NOTIMPL;
  }


  std::vector<uint8_t>& D3D11VideoDecoder::GetBufferStorage(D3D11_VIDEO_DECODER_BUFFER_TYPE Type) {
    switch (Type) {
      case D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS:
        return m_picParamsBuf;
      case D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX:
        return m_qmatrixBuf;
      case D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL:
        return m_sliceCtrlBuf;
      case D3D11_VIDEO_DECODER_BUFFER_BITSTREAM:
      default:
        return m_bitstreamBuf;
    }
  }


  HRESULT D3D11VideoDecoder::BeginFrame(
          D3D11ImmediateContext*          pImmCtx,
          ID3D11VideoDecoderOutputView*   pView) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!pView)
      return E_INVALIDARG;

    if (!m_pendingViews.empty())
      DrainFrames(pImmCtx, 0);

    m_currentView      = static_cast<D3D11VideoDecoderOutputView*>(pView);
    ID3D11Resource* curRes = m_currentView->GetResourcePtr();
    UINT curSlice = m_currentView->GetArraySlice();
    for (auto it = m_pendingViews.begin(); it != m_pendingViews.end(); ) {
      if (it->second != nullptr
       && it->second->GetResourcePtr() == curRes
       && it->second->GetArraySlice() == curSlice) {
        it = m_pendingViews.erase(it);
      } else {
        ++it;
      }
    }
    m_subPicParamsSize = 0;
    m_subQmatrixSize   = 0;
    m_subSliceCtrlSize = 0;
    m_subBitstreamSize = 0;
    return S_OK;
  }


  HRESULT D3D11VideoDecoder::GetBuffer(
          D3D11_VIDEO_DECODER_BUFFER_TYPE Type,
          UINT*                           pBufferSize,
          void**                          ppBuffer) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!pBufferSize || !ppBuffer)
      return E_INVALIDARG;

    if (Type != D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS
     && Type != D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX
     && Type != D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL
     && Type != D3D11_VIDEO_DECODER_BUFFER_BITSTREAM) {
      return E_INVALIDARG;
    }

    auto& buf = GetBufferStorage(Type);
    *pBufferSize = UINT(buf.size());
    *ppBuffer    = buf.data();
    return S_OK;
  }


  HRESULT D3D11VideoDecoder::ReleaseBuffer(D3D11_VIDEO_DECODER_BUFFER_TYPE Type) {
    (void)Type;
    return S_OK;
  }


  HRESULT D3D11VideoDecoder::SubmitBuffers(
          UINT                            BufferCount,
    const D3D11_VIDEO_DECODER_BUFFER_DESC* pBufferDescs) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!pBufferDescs && BufferCount > 0)
      return E_INVALIDARG;

    for (UINT i = 0; i < BufferCount; ++i) {
      const auto& d = pBufferDescs[i];
      switch (d.BufferType) {
        case D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS:
          m_subPicParamsSize = d.DataSize;
          break;
        case D3D11_VIDEO_DECODER_BUFFER_INVERSE_QUANTIZATION_MATRIX:
          m_subQmatrixSize = d.DataSize;
          break;
        case D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL:
          m_subSliceCtrlSize = d.DataSize;
          break;
        case D3D11_VIDEO_DECODER_BUFFER_BITSTREAM:
          m_subBitstreamSize = d.DataSize;
          break;
        default:
          break;
      }
    }
    return S_OK;
  }


  void D3D11VideoDecoder::UploadNv12Frame(
          D3D11ImmediateContext*          pImmCtx,
          D3D11VideoDecoderOutputView*    pView,
    const LAPIS_VPU_FRAME_HDR&            hdr,
    const uint8_t*                        nv12) {
    if (!pImmCtx || !pView || !nv12)
      return;

    D3D11CommonTexture* tex = pView->GetCommonTexture();
    if (!tex)
      return;

    const Rc<DxvkImage>& dstImage = tex->GetImage();
    if (dstImage == nullptr)
      return;

    const uint32_t texW  = tex->Desc()->Width;
    const uint32_t texH  = tex->Desc()->Height;
    const uint32_t slice = pView->GetArraySlice();
    const uint32_t w     = std::min<uint32_t>(hdr.Width  ? hdr.Width  : texW, texW);
    const uint32_t h     = std::min<uint32_t>(hdr.Height ? hdr.Height : texH, texH);
    const uint32_t copyW = w & ~1u;
    const uint32_t copyH = h & ~1u;
    const uint32_t uvH   = copyH / 2u;

    if (copyW == 0 || copyH == 0)
      return;

    const size_t ySize  = size_t(copyW) * copyH;
    const size_t uvSize = size_t(copyW) * uvH;
    const size_t total  = ySize + uvSize;

    const uint32_t srcStride = hdr.Stride ? hdr.Stride : copyW;
    const uint32_t srcScan   = hdr.Scanlines ? hdr.Scanlines : copyH;
    const size_t srcUvOff    = size_t(srcStride) * srcScan;
    if (hdr.DataSize < srcUvOff + size_t(srcStride) * uvH) {
      LapisVaLog(m_debugLog,
        "[LapisD3D11VA] UploadNv12Frame truncated: dataSize=%u need>=%zu",
        hdr.DataSize, srcUvOff + size_t(srcStride) * uvH);
      return;
    }

    // Create a host-visible staging DxvkBuffer with tightly packed Y + UV planes
    DxvkBufferCreateInfo bufInfo = { };
    bufInfo.size   = total;
    bufInfo.usage  = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufInfo.stages = VK_PIPELINE_STAGE_TRANSFER_BIT;
    bufInfo.access = VK_ACCESS_TRANSFER_READ_BIT;

    Rc<DxvkDevice> dxvkDevice = m_parent->GetDXVKDevice();
    Rc<DxvkBuffer> staging = dxvkDevice->createBuffer(
      bufInfo,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    uint8_t* dst = static_cast<uint8_t*>(staging->mapPtr(0));
    if (srcStride == copyW) {
      std::memcpy(dst, nv12, ySize);
      std::memcpy(dst + ySize, nv12 + srcUvOff, uvSize);
    } else {
      for (uint32_t row = 0; row < copyH; ++row)
        std::memcpy(dst + size_t(row) * copyW, nv12 + size_t(row) * srcStride, copyW);
      for (uint32_t row = 0; row < uvH; ++row)
        std::memcpy(dst + ySize + size_t(row) * copyW, nv12 + srcUvOff + size_t(row) * srcStride, copyW);
    }

    const VkFormat dstFmt = dstImage->info().format;
    pImmCtx->EmitCs([
      cDstImage  = dstImage,
      cStaging   = staging,
      cSlice     = slice,
      cW         = copyW,
      cH         = copyH,
      cUvOffset  = VkDeviceSize(ySize),
      cDstFmt    = dstFmt
    ] (DxvkContext* ctx) {
      VkImageSubresourceLayers yLayer  = { VK_IMAGE_ASPECT_PLANE_0_BIT, 0, cSlice, 1 };
      VkImageSubresourceLayers uvLayer = { VK_IMAGE_ASPECT_PLANE_1_BIT, 0, cSlice, 1 };
      VkOffset3D zero = { 0, 0, 0 };

      ctx->copyBufferToImage(
        cDstImage, yLayer, zero, { cW, cH, 1 },
        cStaging, 0, cW, cW * cH, cDstFmt);

      // DxvkContext::copyImageBufferData divides extent by plane->blockSize ({2,2} for UV),
      // so pass full luma image dimensions { cW, cH, 1 } for both planes.
      ctx->copyBufferToImage(
        cDstImage, uvLayer, zero, { cW, cH, 1 },
        cStaging, cUvOffset, 0, 0, cDstFmt);
    });
  }


  bool D3D11VideoDecoder::IsSlicePendingLocked(
          ID3D11Resource*                 pResource,
          UINT                            slice) const {
    for (const auto& kv : m_pendingViews) {
      if (kv.second != nullptr
       && kv.second->GetResourcePtr() == pResource
       && kv.second->GetArraySlice() == slice) {
        return true;
      }
    }
    return false;
  }


  void D3D11VideoDecoder::SyncSlice(
          D3D11ImmediateContext*          pImmCtx,
          ID3D11Resource*                 pResource,
          UINT                            slice) {
    if (!pImmCtx || !pResource)
      return;

    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_vpuHandle == INVALID_HANDLE_VALUE || !m_streamOn)
      return;

    if (m_av1Pending.valid && m_av1Pending.view != nullptr
     && m_av1Pending.view->GetResourcePtr() == pResource
     && m_av1Pending.view->GetArraySlice() == slice) {
      PendingAv1Frame pend = std::move(m_av1Pending);
      m_av1Pending.valid = false;
      m_av1Pending.view = nullptr;
      SubmitAv1FrameLocked(
        pImmCtx, pend.pp,
        pend.tiles.empty() ? nullptr : pend.tiles.data(), pend.tiles.size(),
        pend.bitstream.data(), pend.bitstream.size(),
        pend.view, pend.emitSeq, nullptr);
    }

    if (IsSlicePendingLocked(pResource, slice))
      DrainFrames(pImmCtx, 200, pResource, slice);
  }


  bool LapisHasActiveVideoDecoders() {
    return g_decoderCount.load(std::memory_order_acquire) != 0;
  }


  void LapisSyncVideoDecoderSlice(
          D3D11ImmediateContext*          pImmCtx,
          ID3D11Resource*                 pResource,
          UINT                            slice) {
    if (!pImmCtx || !pResource || !LapisHasActiveVideoDecoders())
      return;

    std::vector<Com<D3D11VideoDecoder>> active;
    {
      std::lock_guard<std::mutex> regLock(g_decodersMutex);
      active.reserve(g_decoders.size());
      for (D3D11VideoDecoder* dec : g_decoders) {
        if (dec)
          active.emplace_back(dec);
      }
    }
    for (auto& dec : active)
      dec->SyncSlice(pImmCtx, pResource, slice);
  }


  void D3D11VideoDecoder::DrainFrames(
          D3D11ImmediateContext*          pImmCtx,
          int                             maxPolls,
          ID3D11Resource*                 waitRes,
          UINT                            waitSlice) {
    int pollsLeft = maxPolls;
    for (int iter = 0; iter < 32 + maxPolls; ++iter) {
      LAPIS_VPU_SESSION_ID_REQ req = { m_sessionId };
      DWORD bytesRet = 0;
      BOOL ok = DeviceIoControl(
        m_vpuHandle,
        IOCTL_LAPIS_VPU_DEQUEUE_FRAME,
        &req, sizeof(req),
        m_frameIoBuf.data(), DWORD(m_frameIoBuf.size()),
        &bytesRet, nullptr);

      if (!ok || bytesRet < sizeof(LAPIS_VPU_FRAME_HDR))
        break;

      LAPIS_VPU_FRAME_HDR hdr;
      std::memcpy(&hdr, m_frameIoBuf.data(), sizeof(hdr));

      if (hdr.Status == LAPIS_VPU_FRAME_READY) {
        const uint8_t* nv12 = m_frameIoBuf.data() + sizeof(LAPIS_VPU_FRAME_HDR);
        Com<D3D11VideoDecoderOutputView> target;

        auto it = m_pendingViews.find(hdr.Timestamp);
        if (it != m_pendingViews.end()) {
          target = it->second;
          m_pendingViews.erase(it);
        }

        if (target != nullptr)
          UploadNv12Frame(pImmCtx, target.ptr(), hdr, nv12);

        ++m_framesDecoded;
        if (m_debugLog && (m_framesDecoded <= 5 || (m_framesDecoded % 30) == 0)) {
          LapisVaLog(m_debugLog,
            "[LapisD3D11VA] Dequeued frame #%llu ts=%llu %ux%u stride=%u scan=%u size=%u",
            (unsigned long long)m_framesDecoded,
            (unsigned long long)hdr.Timestamp,
            hdr.Width, hdr.Height, hdr.Stride, hdr.Scanlines, hdr.DataSize);
        }

        if (waitRes != nullptr) {
          if (!IsSlicePendingLocked(waitRes, waitSlice))
            break; // Target slice has been uploaded
        } else {
          pollsLeft = 0; // Got at least one frame; keep draining non-blockingly
        }
        continue;
      }

      if (hdr.Status == LAPIS_VPU_FRAME_TRY_AGAIN) {
        if (pollsLeft > 0) {
          --pollsLeft;
          Sleep(1);
          continue;
        }
        break;
      }

      // EOS / DRC / error
      break;
    }
  }


  HRESULT D3D11VideoDecoder::SubmitPacketToVpu(
          D3D11ImmediateContext*            pImmCtx,
    const Com<D3D11VideoDecoderOutputView>& targetView,
    const std::vector<uint8_t>&             packet,
          bool                              emitParamSets,
          size_t                            sliceCount) {
    uint64_t ts = ++m_frameSeq;
    m_pendingViews[ts] = targetView;

    // Evict stale pending entries (e.g., VP9/AV1 invisible alt-ref frames recycled by kernel)
    if (m_pendingViews.size() > 16) {
      for (auto it = m_pendingViews.begin(); it != m_pendingViews.end(); ) {
        if (it->first + 16 < ts)
          it = m_pendingViews.erase(it);
        else
          ++it;
      }
    }

    size_t submitSize = sizeof(LAPIS_VPU_SUBMIT_HDR) + packet.size();
    if (m_ioBuf.size() < submitSize)
      m_ioBuf.resize(submitSize);

    LAPIS_VPU_SUBMIT_HDR hdr = { };
    hdr.SessionId = m_sessionId;
    hdr.Flags     = 0;
    hdr.DataSize  = UINT32(packet.size());
    hdr.Reserved  = 0;
    hdr.Timestamp = ts;

    std::memcpy(m_ioBuf.data(), &hdr, sizeof(hdr));
    std::memcpy(m_ioBuf.data() + sizeof(hdr), packet.data(), packet.size());

    BOOL ok = FALSE;
    DWORD err = 0;
    DWORD bytesRet = 0;
    for (int attempt = 0; attempt < 150; ++attempt) {
      ok = DeviceIoControl(
        m_vpuHandle,
        IOCTL_LAPIS_VPU_SUBMIT_BITSTREAM,
        m_ioBuf.data(), DWORD(submitSize),
        nullptr, 0,
        &bytesRet, nullptr);
      if (ok)
        break;
      err = GetLastError();
      if (err != ERROR_BUSY)
        break;
      DrainFrames(pImmCtx, (attempt >= 10) ? 2 : 0);
      Sleep((attempt < 20) ? 1 : 2);
    }

    if (!ok) {
      LapisVaLog(m_debugLog,
        "[LapisD3D11VA] SUBMIT_BITSTREAM failed codec=%u ts=%llu size=%u err=%lu",
        m_vpuCodec, (unsigned long long)ts, hdr.DataSize, (unsigned long)err);
      m_pendingViews.erase(ts);
      return HRESULT_FROM_WIN32(err ? err : ERROR_GEN_FAILURE);
    }

    ++m_framesSubmitted;
    if (m_debugLog && (m_framesSubmitted <= 5 || (m_framesSubmitted % 30) == 0)) {
      LapisVaLog(m_debugLog,
        "[LapisD3D11VA] Submitted frame #%llu codec=%u ts=%llu bytes=%u slices=%zu psets=%d",
        (unsigned long long)m_framesSubmitted, m_vpuCodec,
        (unsigned long long)ts,
        hdr.DataSize, sliceCount, emitParamSets ? 1 : 0);
    }

    int waitPolls = (m_framesSubmitted == 1) ? 30
                  : (m_pendingViews.size() >= 6) ? 4
                  : 0;
    DrainFrames(pImmCtx, waitPolls);
    return S_OK;
  }


  HRESULT D3D11VideoDecoder::SubmitAv1FrameLocked(
          D3D11ImmediateContext*            pImmCtx,
    const lapis_va::LapisDXVA_PicParams_AV1& pp,
    const lapis_va::LapisDXVA_Tile_AV1*     tiles,
          size_t                            tileCount,
    const uint8_t*                          bitstream,
          size_t                            bitstreamSize,
    const Com<D3D11VideoDecoderOutputView>& targetView,
          bool                              emitSeq,
    const uint8_t*                          nextRefMap) {
    const bool isKeyShow = (pp.format.frame_type == 0 && pp.format.show_frame != 0);
    const bool isSwitch  = (pp.format.frame_type == 3);
    const bool isIntra   = (pp.format.frame_type == 0 || pp.format.frame_type == 2);

    // Remap DXVA frame_refs[0..6].Index -> our VPU OBU slot indices 0..7
    lapis_va::LapisDXVA_PicParams_AV1 ppRemap = pp;
    if (!isIntra) {
      for (int r = 0; r < 7; ++r) {
        uint8_t dxvaSlot = pp.frame_refs[r].Index & 7u;
        uint8_t wantTex  = pp.RefFrameMapTextureIndex[dxvaSlot];
        int bestSlot = dxvaSlot;
        uint64_t bestSeq = 0;
        for (int s = 0; s < 8; ++s) {
          if (m_av1SlotTex[s] == wantTex && m_av1SlotSeq[s] >= bestSeq) {
            bestSlot = s;
            bestSeq  = m_av1SlotSeq[s];
          }
        }
        ppRemap.frame_refs[r].Index = uint8_t(bestSlot);
      }
    }

    uint8_t rf = 0xFFu;
    if (!isKeyShow && !isSwitch) {
      if (!pp.coding.reference_frame_update) {
        rf = 0x00u;
      } else {
        rf = 0x00u;
        if (nextRefMap != nullptr) {
          // Exact 8-bit refresh_frame_flags recovery from next frame's RefFrameMapTextureIndex!
          for (int d = 0; d < 8; ++d) {
            if (nextRefMap[d] == pp.CurrPicTextureIndex
             && pp.RefFrameMapTextureIndex[d] != pp.CurrPicTextureIndex) {
              if (m_av1SlotTex[d] == pp.RefFrameMapTextureIndex[d] || m_av1SlotTex[d] == 0xFFu) {
                rf |= uint8_t(1u << d);
              } else {
                int targetSlot = -1;
                for (int s = 0; s < 8; ++s) {
                  if (m_av1SlotTex[s] == pp.RefFrameMapTextureIndex[d]) { targetSlot = s; break; }
                }
                if (targetSlot < 0) targetSlot = d;
                rf |= uint8_t(1u << targetSlot);
              }
            }
          }
          if (rf == 0x00u) {
            for (int d = 0; d < 8; ++d) {
              if (nextRefMap[d] == pp.CurrPicTextureIndex) {
                rf |= uint8_t(1u << d);
              }
            }
          }
        } else {
          // Flushed early by SyncSlice without nextRefMap.
          // If this displayed inter frame references a future frame (order_hint > cur),
          // it is a leaf B-frame in a pyramid GOP whose real refresh_frame_flags is 0x00;
          // do NOT evict any live reference slot!
          bool hasFutureRef = false;
          if (!isIntra && pp.order_hint_bits > 0) {
            const int32_t half = 1 << (pp.order_hint_bits - 1u);
            for (int r = 0; r < 7; ++r) {
              int s = ppRemap.frame_refs[r].Index & 7;
              int32_t diff = int32_t(m_av1RefOrderHints[s]) - int32_t(pp.order_hint);
              int32_t dist = (diff & (half - 1)) - (diff & half);
              if (dist > 0) {
                hasFutureRef = true;
                break;
              }
            }
          }
          if (hasFutureRef && pp.format.show_frame != 0) {
            rf = 0x00u;
          } else {
            // Heuristic fallback for IPPP / forward-only streams without lookahead
            bool inUse[8] = {};
            int golden = -1;
            if (!isIntra) {
              for (int r = 0; r < 7; ++r)
                inUse[ppRemap.frame_refs[r].Index & 7u] = true;
              golden = ppRemap.frame_refs[3].Index & 7u;
            }
            int evictSlot = -1;
            uint64_t bestSeq = ~0ULL;
            for (int s = 0; s < 8; ++s) {
              uint8_t t = m_av1SlotTex[s];
              bool stillNeeded = false;
              if (t != 0xFFu && t != pp.CurrPicTextureIndex) {
                for (int d = 0; d < 8; ++d) {
                  if (pp.RefFrameMapTextureIndex[d] == t) { stillNeeded = true; break; }
                }
              }
              if (!stillNeeded && m_av1SlotSeq[s] < bestSeq) {
                evictSlot = s;
                bestSeq = m_av1SlotSeq[s];
              }
            }
            if (evictSlot < 0) {
              for (int s = 7; s >= 0; --s) {
                int dupCount = 0;
                for (int k = 0; k < 8; ++k) {
                  if (m_av1SlotTex[k] == m_av1SlotTex[s]) dupCount++;
                }
                if (dupCount > 1) { evictSlot = s; break; }
              }
            }
            if (evictSlot < 0 && pp.order_hint_bits > 0) {
              int32_t bestDist = 0;
              bestSeq = ~0ULL;
              for (int pass = 0; pass < 2 && evictSlot < 0; ++pass) {
                for (int s = 0; s < 8; ++s) {
                  if (pass == 0 ? inUse[s] : (s == golden)) continue;
                  int32_t diff = int32_t(m_av1RefOrderHints[s]) - int32_t(pp.order_hint);
                  int32_t m = 1 << (pp.order_hint_bits - 1u);
                  int32_t dist = (diff & (m - 1)) - (diff & m);
                  if (dist < 0 && (evictSlot < 0 || dist < bestDist || (dist == bestDist && m_av1SlotSeq[s] < bestSeq))) {
                    evictSlot = s;
                    bestDist = dist;
                    bestSeq = m_av1SlotSeq[s];
                  }
                }
              }
            }
            if (evictSlot < 0) {
              bestSeq = ~0ULL;
              for (int s = 0; s < 8; ++s) {
                if (s == golden) continue;
                if (m_av1SlotSeq[s] < bestSeq) { evictSlot = s; bestSeq = m_av1SlotSeq[s]; }
              }
            }
            if (evictSlot < 0) evictSlot = 0;
            rf = uint8_t(1u << (evictSlot & 7));
          }
        }
      }
    }

    const bool origShow = (pp.format.show_frame != 0);
    if (!origShow && (pp.format.frame_type == 1 || pp.format.frame_type == 2)) {
      // Force VPU to emit hidden alt-ref frames so their DXVA texture slice
      // is populated before a subsequent show_existing_frame displays it.
      ppRemap.format.show_frame = 1;
    }

    if (m_debugLog && m_av1Seq < 5) {
      LapisVaLog(m_debugLog,
        "[LapisD3D11VA] AV1 #%llu ft=%u show=%d->%d upd=%u exact=%d oh=%u/%u prf=%u rf=0x%02x cur=%u tiles=%ux%u",
        (unsigned long long)(m_av1Seq + 1),
        (unsigned)pp.format.frame_type,
        origShow ? 1 : 0, (int)ppRemap.format.show_frame,
        (unsigned)pp.coding.reference_frame_update,
        (nextRefMap != nullptr) ? 1 : 0,
        (unsigned)pp.order_hint, (unsigned)pp.order_hint_bits,
        (unsigned)pp.primary_ref_frame, (unsigned)rf,
        (unsigned)pp.CurrPicTextureIndex,
        (unsigned)pp.tiles.cols, (unsigned)pp.tiles.rows);
    }

    bool ok = lapis_va::AssembleAv1ObuFrame(
      ppRemap, rf, m_av1RefOrderHints,
      tiles, tileCount,
      bitstream, bitstreamSize,
      emitSeq, m_annexBBuf);

    ++m_av1Seq;
    for (int s = 0; s < 8; ++s) {
      if ((rf >> s) & 1u) {
        m_av1SlotTex[s]       = pp.CurrPicTextureIndex;
        m_av1SlotSeq[s]       = m_av1Seq;
        m_av1RefOrderHints[s] = pp.order_hint;
      }
    }

    if (!ok)
      return E_FAIL;

    return SubmitPacketToVpu(pImmCtx, targetView, m_annexBBuf, emitSeq, tileCount);
  }


  HRESULT D3D11VideoDecoder::EndFrame(D3D11ImmediateContext* pImmCtx) {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_vpuHandle == INVALID_HANDLE_VALUE || !m_streamOn || m_currentView == nullptr)
      return E_UNEXPECTED;

    const UINT minPpSize = (m_vpuCodec == 7)
      ? UINT(sizeof(lapis_va::LapisDXVA_PicParams_AV1))
      : (m_vpuCodec == 3)
        ? UINT(sizeof(lapis_va::LapisDXVA_PicParams_HEVC))
        : (m_vpuCodec == 5)
          ? 0u
          : UINT(sizeof(lapis_va::LapisDXVA_PicParams_H264));

    if (m_subPicParamsSize < minPpSize
     || (m_vpuCodec != 5 && m_vpuCodec != 7 && m_subSliceCtrlSize < sizeof(lapis_va::LapisDXVA_Slice_H264_Short))
     || m_subBitstreamSize == 0) {
      LapisVaLog(m_debugLog,
        "[LapisD3D11VA] EndFrame missing buffers: codec=%u pp=%u need=%u sl=%u bs=%u",
        m_vpuCodec, m_subPicParamsSize, minPpSize, m_subSliceCtrlSize, m_subBitstreamSize);
      m_currentView = nullptr;
      return S_OK;
    }

    if (m_vpuCodec == 7) {
      lapis_va::LapisDXVA_PicParams_AV1 pp;
      std::memcpy(&pp, m_picParamsBuf.data(), sizeof(pp));

      size_t tileCount = m_subSliceCtrlSize / sizeof(lapis_va::LapisDXVA_Tile_AV1);
      const auto* tilePtr = reinterpret_cast<const lapis_va::LapisDXVA_Tile_AV1*>(m_sliceCtrlBuf.data());

      // Flush previously buffered AV1 frame using current frame's RefFrameMapTextureIndex
      // to recover its exact 8-bit refresh_frame_flags.
      if (m_av1Pending.valid) {
        PendingAv1Frame pend = std::move(m_av1Pending);
        m_av1Pending.valid = false;
        m_av1Pending.view = nullptr;
        HRESULT phr = SubmitAv1FrameLocked(
          pImmCtx, pend.pp,
          pend.tiles.empty() ? nullptr : pend.tiles.data(), pend.tiles.size(),
          pend.bitstream.data(), pend.bitstream.size(),
          pend.view, pend.emitSeq, pp.RefFrameMapTextureIndex);
        if (FAILED(phr)) {
          m_currentView = nullptr;
          return phr;
        }
      }

      bool emitSeq = !m_haveLastPp
                  || Av1ParamsRequireSeqHdr(pp, m_lastAv1Pp)
                  || (pp.format.frame_type == 0);
      if (!m_haveLastPp || Av1ParamsRequireSeqHdr(pp, m_lastAv1Pp)) {
        m_lastAv1Pp = pp;
        m_haveLastPp = true;
      }

      const bool isKeyShow = (pp.format.frame_type == 0 && pp.format.show_frame != 0);
      const bool isSwitch  = (pp.format.frame_type == 3);
      const bool needsLookahead = !isKeyShow && !isSwitch && (pp.coding.reference_frame_update != 0);

      if (needsLookahead) {
        m_av1Pending.valid   = true;
        m_av1Pending.pp      = pp;
        m_av1Pending.tiles.assign(tilePtr, tilePtr + tileCount);
        m_av1Pending.bitstream.assign(m_bitstreamBuf.data(), m_bitstreamBuf.data() + m_subBitstreamSize);
        m_av1Pending.view    = m_currentView;
        m_av1Pending.emitSeq = emitSeq;
        m_currentView = nullptr;
        return S_OK;
      }

      HRESULT hr = SubmitAv1FrameLocked(
        pImmCtx, pp, tilePtr, tileCount,
        m_bitstreamBuf.data(), m_subBitstreamSize,
        m_currentView, emitSeq, nullptr);
      m_currentView = nullptr;
      return hr;
    }

    size_t sliceCount = m_subSliceCtrlSize / sizeof(lapis_va::LapisDXVA_Slice_H264_Short);
    const auto* slices = reinterpret_cast<const lapis_va::LapisDXVA_Slice_H264_Short*>(m_sliceCtrlBuf.data());
    bool emitParamSets = false;
    bool assembled = false;

    if (m_vpuCodec == 5) {
      m_annexBBuf.clear();
      if (sliceCount > 0) {
        size_t off = slices[0].BSNALunitDataLocation;
        size_t len = slices[0].SliceBytesInBuffer;
        if (off < m_subBitstreamSize && len > 0) {
          if (off + len > m_subBitstreamSize)
            len = m_subBitstreamSize - off;
          m_annexBBuf.assign(m_bitstreamBuf.data() + off, m_bitstreamBuf.data() + off + len);
        }
      }
      if (m_annexBBuf.empty())
        m_annexBBuf.assign(m_bitstreamBuf.data(), m_bitstreamBuf.data() + m_subBitstreamSize);
      assembled = !m_annexBBuf.empty();
    } else if (m_vpuCodec == 3) {
      lapis_va::LapisDXVA_PicParams_HEVC pp;
      std::memcpy(&pp, m_picParamsBuf.data(), sizeof(pp));
      emitParamSets = !m_haveLastPp
                   || HevcParamsRequireSets(pp, m_lastHevcPp)
                   || (pp.IrapPicFlag != 0)
                   || (pp.IdrPicFlag != 0)
                   || (pp.IntraPicFlag != 0);
      if (!m_haveLastPp || HevcParamsRequireSets(pp, m_lastHevcPp)) {
        m_lastHevcPp = pp;
        m_haveLastPp = true;
      }
      assembled = lapis_va::AssembleHevcAnnexBFrame(
        pp, slices, sliceCount,
        m_bitstreamBuf.data(), m_subBitstreamSize,
        m_videoDesc.SampleWidth, m_videoDesc.SampleHeight,
        emitParamSets, m_annexBBuf);
    } else {
      lapis_va::LapisDXVA_PicParams_H264 pp;
      std::memcpy(&pp, m_picParamsBuf.data(), sizeof(pp));

      const lapis_va::LapisDXVA_Qmatrix_H264* qmPtr = nullptr;
      lapis_va::LapisDXVA_Qmatrix_H264 qm;
      bool qmChanged = false;
      if (m_subQmatrixSize >= sizeof(lapis_va::LapisDXVA_Qmatrix_H264)) {
        std::memcpy(&qm, m_qmatrixBuf.data(), sizeof(qm));
        qmPtr = &qm;
        if (!m_haveLastQm || std::memcmp(&qm, &m_lastQm, sizeof(qm)) != 0) {
          m_lastQm = qm;
          m_haveLastQm = true;
          qmChanged = true;
        }
      }

      emitParamSets = !m_haveLastPp
                   || ParamsRequireSpsPps(pp, m_lastSpsPp)
                   || qmChanged
                   || (pp.IntraPicFlag != 0);
      if (!m_haveLastPp || ParamsRequireSpsPps(pp, m_lastSpsPp)) {
        m_lastSpsPp = pp;
        m_haveLastPp = true;
      }

      assembled = lapis_va::AssembleH264AnnexBFrame(
        pp, qmPtr, slices, sliceCount,
        m_bitstreamBuf.data(), m_subBitstreamSize,
        m_videoDesc.SampleWidth, m_videoDesc.SampleHeight,
        emitParamSets, m_annexBBuf);
    }

    if (!assembled) {
      m_currentView = nullptr;
      return E_FAIL;
    }

    HRESULT hr = SubmitPacketToVpu(pImmCtx, m_currentView, m_annexBBuf, emitParamSets, sliceCount);
    m_currentView = nullptr;
    return hr;
  }

}
