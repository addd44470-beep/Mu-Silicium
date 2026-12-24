#pragma once

#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "d3d11_device.h"
#include "d3d11_texture.h"
#include "lapis_h264_annexb.h"
#include "lapis_hevc_annexb.h"
#include "lapis_av1_obu.h"
#include "lapis_vpu_ioctl.h"

namespace dxvk {

  // {1B81BE68-A0C7-11D3-B984-00C04F2E73C5} = D3D11_DECODER_PROFILE_H264_VLD_NOFGT
  static const GUID LAPIS_DXVA2_ModeH264_VLD_NoFGT = {
    0x1b81be68, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 }
  };

  // {5B11D51B-2F4C-4452-BCC3-09F2A1160CC0} = D3D11_DECODER_PROFILE_HEVC_VLD_MAIN
  static const GUID LAPIS_DXVA2_ModeHEVC_VLD_Main = {
    0x5b11d51b, 0x2f4c, 0x4452, { 0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0 }
  };

  // {463707F8-A1D0-4585-876D-83AA6D60B89E} = D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0
  static const GUID LAPIS_DXVA2_ModeVP9_VLD_Profile0 = {
    0x463707f8, 0xa1d0, 0x4585, { 0x87, 0x6d, 0x83, 0xaa, 0x6d, 0x60, 0xb8, 0x9e }
  };

  // {B8BE4CCB-CF53-46BA-8D59-D6B8A6DA5D2A} = D3D11_DECODER_PROFILE_AV1_VLD_PROFILE0
  static const GUID LAPIS_DXVA2_ModeAV1_VLD_Profile0 = {
    0xb8be4ccb, 0xcf53, 0x46ba, { 0x8d, 0x59, 0xd6, 0xb8, 0xa6, 0xda, 0x5d, 0x2a }
  };

  // {1B81BE91-A0C7-11D3-B984-00C04F2E73C5} = DXVA_NoEncrypt
  static const GUID LAPIS_DXVA_NoEncrypt = {
    0x1b81be91, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 }
  };

  class D3D11ImmediateContext;

  class D3D11VideoDecoderOutputView : public D3D11DeviceChild<ID3D11VideoDecoderOutputView> {

  public:

    D3D11VideoDecoderOutputView(
            D3D11Device*                                pDevice,
            ID3D11Resource*                             pResource,
      const D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC&       Desc);

    ~D3D11VideoDecoderOutputView();

    HRESULT STDMETHODCALLTYPE QueryInterface(
            REFIID                                      riid,
            void**                                      ppvObject);

    void STDMETHODCALLTYPE GetResource(
            ID3D11Resource**                            ppResource);

    void STDMETHODCALLTYPE GetDesc(
            D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC*       pDesc);

    D3D11CommonTexture* GetCommonTexture() const {
      return dxvk::GetCommonTexture(m_resource.ptr());
    }

    ID3D11Resource* GetResourcePtr() const {
      return m_resource.ptr();
    }

    UINT GetArraySlice() const {
      return m_desc.ViewDimension == D3D11_VDOV_DIMENSION_TEXTURE2D
        ? m_desc.Texture2D.ArraySlice
        : 0u;
    }

  private:

    Com<ID3D11Resource>                   m_resource;
    D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC  m_desc;

  };


  class D3D11VideoDecoder : public D3D11DeviceChild<ID3D11VideoDecoder> {

  public:

    D3D11VideoDecoder(
            D3D11Device*                    pDevice,
      const D3D11_VIDEO_DECODER_DESC*       pVideoDesc,
      const D3D11_VIDEO_DECODER_CONFIG*     pConfig);

    ~D3D11VideoDecoder();

    HRESULT STDMETHODCALLTYPE QueryInterface(
            REFIID                          riid,
            void**                          ppvObject);

    HRESULT STDMETHODCALLTYPE GetCreationParameters(
            D3D11_VIDEO_DECODER_DESC*       pVideoDesc,
            D3D11_VIDEO_DECODER_CONFIG*     pConfig);

    HRESULT STDMETHODCALLTYPE GetDriverHandle(
            HANDLE*                         pDriverHandle);

    HRESULT BeginFrame(
            D3D11ImmediateContext*          pImmCtx,
            ID3D11VideoDecoderOutputView*   pView);

    HRESULT GetBuffer(
            D3D11_VIDEO_DECODER_BUFFER_TYPE Type,
            UINT*                           pBufferSize,
            void**                          ppBuffer);

    HRESULT ReleaseBuffer(
            D3D11_VIDEO_DECODER_BUFFER_TYPE Type);

    HRESULT SubmitBuffers(
            UINT                            BufferCount,
      const D3D11_VIDEO_DECODER_BUFFER_DESC* pBufferDescs);

    HRESULT EndFrame(
            D3D11ImmediateContext*          pImmCtx);

    void SyncSlice(
            D3D11ImmediateContext*          pImmCtx,
            ID3D11Resource*                 pResource,
            UINT                            slice);

  private:

    void OpenVpuSession();
    void CloseVpuSession();
    bool IsSlicePendingLocked(
            ID3D11Resource*                 pResource,
            UINT                            slice) const;
    void DrainFrames(
            D3D11ImmediateContext*          pImmCtx,
            int                             maxPolls,
            ID3D11Resource*                 waitRes = nullptr,
            UINT                            waitSlice = 0);
    HRESULT SubmitAv1FrameLocked(
            D3D11ImmediateContext*          pImmCtx,
      const lapis_va::LapisDXVA_PicParams_AV1& pp,
      const lapis_va::LapisDXVA_Tile_AV1*   tiles,
            size_t                          tileCount,
      const uint8_t*                        bitstream,
            size_t                          bitstreamSize,
      const Com<D3D11VideoDecoderOutputView>& targetView,
            bool                            emitSeq,
      const uint8_t*                        nextRefMap);
    HRESULT SubmitPacketToVpu(
            D3D11ImmediateContext*          pImmCtx,
      const Com<D3D11VideoDecoderOutputView>& targetView,
      const std::vector<uint8_t>&           packet,
            bool                            emitParamSets,
            size_t                          sliceCount);
    void UploadNv12Frame(
            D3D11ImmediateContext*          pImmCtx,
            D3D11VideoDecoderOutputView*    pView,
      const LAPIS_VPU_FRAME_HDR&            hdr,
      const uint8_t*                        nv12);

    std::vector<uint8_t>& GetBufferStorage(D3D11_VIDEO_DECODER_BUFFER_TYPE Type);

    D3D11_VIDEO_DECODER_DESC   m_videoDesc = { };
    D3D11_VIDEO_DECODER_CONFIG m_config    = { };

    std::mutex m_mutex;
    HANDLE     m_vpuHandle   = INVALID_HANDLE_VALUE;
    UINT32     m_vpuCodec    = 1; // 1=AVC, 3=HEVC, 5=VP9, 7=AV1
    UINT32     m_sessionId   = 0;
    bool       m_streamOn    = false;

    uint64_t   m_frameSeq    = 0;
    bool       m_haveLastPp  = false;
    lapis_va::LapisDXVA_PicParams_H264 m_lastSpsPp  = { };
    lapis_va::LapisDXVA_PicParams_HEVC m_lastHevcPp = { };
    lapis_va::LapisDXVA_PicParams_AV1  m_lastAv1Pp  = { };
    bool       m_haveLastQm  = false;
    lapis_va::LapisDXVA_Qmatrix_H264   m_lastQm     = { };

    // AV1 virtual 8-slot DPB + 1-frame lookahead to recover exact 8-bit refresh_frame_flags
    struct PendingAv1Frame {
      bool                                      valid   = false;
      lapis_va::LapisDXVA_PicParams_AV1         pp      = { };
      std::vector<lapis_va::LapisDXVA_Tile_AV1> tiles;
      std::vector<uint8_t>                      bitstream;
      Com<D3D11VideoDecoderOutputView>          view;
      bool                                      emitSeq = false;
    };
    PendingAv1Frame m_av1Pending;
    uint8_t         m_av1SlotTex[8]       = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    uint64_t        m_av1SlotSeq[8]       = { };
    uint64_t        m_av1Seq              = 0;
    uint8_t         m_av1RefOrderHints[8] = { };

    Com<D3D11VideoDecoderOutputView> m_currentView;
    std::unordered_map<uint64_t, Com<D3D11VideoDecoderOutputView>> m_pendingViews;

    std::vector<uint8_t> m_picParamsBuf;
    std::vector<uint8_t> m_qmatrixBuf;
    std::vector<uint8_t> m_sliceCtrlBuf;
    std::vector<uint8_t> m_bitstreamBuf;

    UINT m_subPicParamsSize = 0;
    UINT m_subQmatrixSize   = 0;
    UINT m_subSliceCtrlSize = 0;
    UINT m_subBitstreamSize = 0;

    std::vector<uint8_t> m_annexBBuf;
    std::vector<uint8_t> m_ioBuf;
    std::vector<uint8_t> m_frameIoBuf;

    uint64_t m_framesSubmitted = 0;
    uint64_t m_framesDecoded   = 0;
    bool     m_debugLog        = false;

  };

  bool LapisHasActiveVideoDecoders();

  void LapisSyncVideoDecoderSlice(
          D3D11ImmediateContext*          pImmCtx,
          ID3D11Resource*                 pResource,
          UINT                            slice);

  template<typename T>
  inline void LapisSyncVideoDecoderSlice(T*, ID3D11Resource*, UINT) { }

}
