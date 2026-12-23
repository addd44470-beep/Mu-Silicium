#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

#include "lapis_h264_annexb.h"

namespace lapis_va {

// Exact Microsoft DXVA2 HEVC packed layouts (dxva.h).
#pragma pack(push, 1)

struct LapisDXVA_PicEntry_HEVC {
    union {
        struct {
            uint8_t Index7Bits     : 7;
            uint8_t AssociatedFlag : 1;
        };
        uint8_t bPicEntry;
    };
};

struct LapisDXVA_PicParams_HEVC {
    uint16_t PicWidthInMinCbsY;
    uint16_t PicHeightInMinCbsY;
    union {
        struct {
            uint16_t chroma_format_idc                 : 2;
            uint16_t separate_colour_plane_flag        : 1;
            uint16_t bit_depth_luma_minus8             : 3;
            uint16_t bit_depth_chroma_minus8           : 3;
            uint16_t log2_max_pic_order_cnt_lsb_minus4 : 4;
            uint16_t NoPicReorderingFlag               : 1;
            uint16_t NoBiPredFlag                      : 1;
            uint16_t ReservedBits1                     : 1;
        };
        uint16_t wFormatAndSequenceInfoFlags;
    };
    LapisDXVA_PicEntry_HEVC CurrPic;
    uint8_t  sps_max_dec_pic_buffering_minus1;
    uint8_t  log2_min_luma_coding_block_size_minus3;
    uint8_t  log2_diff_max_min_luma_coding_block_size;
    uint8_t  log2_min_transform_block_size_minus2;
    uint8_t  log2_diff_max_min_transform_block_size;
    uint8_t  max_transform_hierarchy_depth_inter;
    uint8_t  max_transform_hierarchy_depth_intra;
    uint8_t  num_short_term_ref_pic_sets;
    uint8_t  num_long_term_ref_pics_sps;
    uint8_t  num_ref_idx_l0_default_active_minus1;
    uint8_t  num_ref_idx_l1_default_active_minus1;
    int8_t   init_qp_minus26;
    uint8_t  ucNumDeltaPocsOfRefRpsIdx;
    uint16_t wNumBitsForShortTermRPSInSlice;
    uint16_t ReservedBits2;

    union {
        struct {
            uint32_t scaling_list_enabled_flag                    : 1;
            uint32_t amp_enabled_flag                             : 1;
            uint32_t sample_adaptive_offset_enabled_flag          : 1;
            uint32_t pcm_enabled_flag                             : 1;
            uint32_t pcm_sample_bit_depth_luma_minus1             : 4;
            uint32_t pcm_sample_bit_depth_chroma_minus1           : 4;
            uint32_t log2_min_pcm_luma_coding_block_size_minus3   : 2;
            uint32_t log2_diff_max_min_pcm_luma_coding_block_size : 2;
            uint32_t pcm_loop_filter_disabled_flag                : 1;
            uint32_t long_term_ref_pics_present_flag              : 1;
            uint32_t sps_temporal_mvp_enabled_flag                : 1;
            uint32_t strong_intra_smoothing_enabled_flag          : 1;
            uint32_t dependent_slice_segments_enabled_flag        : 1;
            uint32_t output_flag_present_flag                     : 1;
            uint32_t num_extra_slice_header_bits                  : 3;
            uint32_t sign_data_hiding_enabled_flag                : 1;
            uint32_t cabac_init_present_flag                      : 1;
            uint32_t ReservedBits3                                : 5;
        };
        uint32_t dwCodingParamToolFlags;
    };

    union {
        struct {
            uint32_t constrained_intra_pred_flag                 : 1;
            uint32_t transform_skip_enabled_flag                 : 1;
            uint32_t cu_qp_delta_enabled_flag                    : 1;
            uint32_t pps_slice_chroma_qp_offsets_present_flag    : 1;
            uint32_t weighted_pred_flag                          : 1;
            uint32_t weighted_bipred_flag                        : 1;
            uint32_t transquant_bypass_enabled_flag              : 1;
            uint32_t tiles_enabled_flag                          : 1;
            uint32_t entropy_coding_sync_enabled_flag            : 1;
            uint32_t uniform_spacing_flag                        : 1;
            uint32_t loop_filter_across_tiles_enabled_flag       : 1;
            uint32_t pps_loop_filter_across_slices_enabled_flag  : 1;
            uint32_t deblocking_filter_override_enabled_flag     : 1;
            uint32_t pps_deblocking_filter_disabled_flag         : 1;
            uint32_t lists_modification_present_flag             : 1;
            uint32_t slice_segment_header_extension_present_flag : 1;
            uint32_t IrapPicFlag                                 : 1;
            uint32_t IdrPicFlag                                  : 1;
            uint32_t IntraPicFlag                                : 1;
            uint32_t ReservedBits4                               : 13;
        };
        uint32_t dwCodingSettingPicturePropertyFlags;
    };

    int8_t   pps_cb_qp_offset;
    int8_t   pps_cr_qp_offset;
    uint8_t  num_tile_columns_minus1;
    uint8_t  num_tile_rows_minus1;
    uint16_t column_width_minus1[19];
    uint16_t row_height_minus1[21];
    uint8_t  diff_cu_qp_delta_depth;
    int8_t   pps_beta_offset_div2;
    int8_t   pps_tc_offset_div2;
    uint8_t  log2_parallel_merge_level_minus2;
    int32_t  CurrPicOrderCntVal;
    LapisDXVA_PicEntry_HEVC RefPicList[15];
    uint8_t  ReservedBits5;
    int32_t  PicOrderCntValList[15];
    uint8_t  RefPicSetStCurrBefore[8];
    uint8_t  RefPicSetStCurrAfter[8];
    uint8_t  RefPicSetLtCurr[8];
    uint16_t ReservedBits6;
    uint16_t ReservedBits7;
    uint32_t StatusReportFeedbackNumber;
};

#pragma pack(pop)

static_assert(sizeof(LapisDXVA_PicEntry_HEVC) == 1, "PicEntry_HEVC size mismatch");
static_assert(sizeof(LapisDXVA_PicParams_HEVC) == 232, "PicParams_HEVC size mismatch");

// Synthesize Annex-B VPS + SPS + PPS NAL units from DXVA2 HEVC picture params.
void SynthesizeHevcVpsSpsPps(
    const LapisDXVA_PicParams_HEVC& pp,
    uint32_t                        codedWidth,
    uint32_t                        codedHeight,
    std::vector<uint8_t>&           out);

// Build a complete Annex-B HEVC access unit (optionally prepending VPS+SPS+PPS).
bool AssembleHevcAnnexBFrame(
    const LapisDXVA_PicParams_HEVC&     pp,
    const LapisDXVA_Slice_H264_Short*   slices,
    size_t                              sliceCount,
    const uint8_t*                      bitstream,
    size_t                              bitstreamSize,
    uint32_t                            codedWidth,
    uint32_t                            codedHeight,
    bool                                emitParamSets,
    std::vector<uint8_t>&               out);

} // namespace lapis_va
