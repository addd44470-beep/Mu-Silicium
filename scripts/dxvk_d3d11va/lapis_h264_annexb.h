#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

namespace lapis_va {

// Exact Microsoft DXVA2 H.264 packed layouts (dxva.h).
#pragma pack(push, 1)

struct LapisDXVA_PicEntry_H264 {
    union {
        struct {
            uint8_t Index7Bits     : 7;
            uint8_t AssociatedFlag : 1;
        };
        uint8_t bPicEntry;
    };
};

struct LapisDXVA_PicParams_H264 {
    uint16_t wFrameWidthInMbsMinus1;
    uint16_t wFrameHeightInMbsMinus1;
    LapisDXVA_PicEntry_H264 CurrPic;
    uint8_t  num_ref_frames;
    union {
        struct {
            uint16_t field_pic_flag                 : 1;
            uint16_t MbaffFrameFlag                 : 1;
            uint16_t residual_colour_transform_flag : 1;
            uint16_t sp_for_switch_flag             : 1;
            uint16_t chroma_format_idc              : 2;
            uint16_t RefPicFlag                     : 1;
            uint16_t constrained_intra_pred_flag    : 1;
            uint16_t weighted_pred_flag             : 1;
            uint16_t weighted_bipred_idc            : 2;
            uint16_t MbsConsecutiveFlag             : 1;
            uint16_t frame_mbs_only_flag            : 1;
            uint16_t transform_8x8_mode_flag        : 1;
            uint16_t MinLumaBipredSize8x8Flag       : 1;
            uint16_t IntraPicFlag                   : 1;
        };
        uint16_t wBitFields;
    };
    uint8_t  bit_depth_luma_minus8;
    uint8_t  bit_depth_chroma_minus8;
    uint16_t Reserved16Bits;
    uint32_t StatusReportFeedbackNumber;
    LapisDXVA_PicEntry_H264 RefFrameList[16];
    int32_t  CurrFieldOrderCnt[2];
    int32_t  FieldOrderCntList[16][2];
    int8_t   pic_init_qs_minus26;
    int8_t   chroma_qp_index_offset;
    int8_t   second_chroma_qp_index_offset;
    uint8_t  ContinuationFlag;
    int8_t   pic_init_qp_minus26;
    uint8_t  num_ref_idx_l0_active_minus1;
    uint8_t  num_ref_idx_l1_active_minus1;
    uint8_t  Reserved8BitsA;
    uint16_t FrameNumList[16];
    uint32_t UsedForReferenceFlags;
    uint16_t NonExistingFrameFlags;
    uint16_t frame_num;
    uint8_t  log2_max_frame_num_minus4;
    uint8_t  pic_order_cnt_type;
    uint8_t  log2_max_pic_order_cnt_lsb_minus4;
    uint8_t  delta_pic_order_always_zero_flag;
    uint8_t  direct_8x8_inference_flag;
    uint8_t  entropy_coding_mode_flag;
    uint8_t  pic_order_present_flag;
    uint8_t  num_slice_groups_minus1;
    uint8_t  slice_group_map_type;
    uint8_t  deblocking_filter_control_present_flag;
    uint8_t  redundant_pic_cnt_present_flag;
    uint8_t  Reserved8BitsB;
    uint16_t slice_group_change_rate_minus1;
    uint8_t  SliceGroupMap[810];
};

struct LapisDXVA_Qmatrix_H264 {
    uint8_t bScalingLists4x4[6][16];
    uint8_t bScalingLists8x8[2][64];
};

struct LapisDXVA_Slice_H264_Short {
    uint32_t BSNALunitDataLocation;
    uint32_t SliceBytesInBuffer;
    uint16_t wBadSliceChopping;
};

#pragma pack(pop)

static_assert(sizeof(LapisDXVA_PicEntry_H264) == 1, "PicEntry size mismatch");
static_assert(sizeof(LapisDXVA_PicParams_H264) == 1040, "PicParams_H264 size mismatch");
static_assert(sizeof(LapisDXVA_Qmatrix_H264) == 224, "Qmatrix_H264 size mismatch");
static_assert(sizeof(LapisDXVA_Slice_H264_Short) == 10, "Slice_H264_Short size mismatch");

// Synthesize Annex-B SPS + PPS NAL units from DXVA2 picture params & optional Qmatrix.
void SynthesizeH264SpsPps(
    const LapisDXVA_PicParams_H264& pp,
    const LapisDXVA_Qmatrix_H264*   qm,
    uint32_t                        codedWidth,
    uint32_t                        codedHeight,
    std::vector<uint8_t>&           out);

// Build a complete Annex-B access unit (optionally prepending SPS+PPS) from
// DXVA2 short slice control entries and raw slice bitstream buffer.
bool AssembleH264AnnexBFrame(
    const LapisDXVA_PicParams_H264&     pp,
    const LapisDXVA_Qmatrix_H264*       qm,
    const LapisDXVA_Slice_H264_Short*   slices,
    size_t                              sliceCount,
    const uint8_t*                      bitstream,
    size_t                              bitstreamSize,
    uint32_t                            codedWidth,
    uint32_t                            codedHeight,
    bool                                emitSpsPps,
    std::vector<uint8_t>&               out);

} // namespace lapis_va
