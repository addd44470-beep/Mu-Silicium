#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>

namespace lapis_va {

// Exact Microsoft DXVA2 AV1 packed layouts (dxva.h).
#pragma pack(push, 1)

struct LapisDXVA_PicEntry_AV1 {
    uint32_t width;
    uint32_t height;
    int32_t  wmmat[6];
    union {
        struct {
            uint8_t wminvalid : 1;
            uint8_t wmtype    : 2;
            uint8_t Reserved  : 5;
        };
        uint8_t GlobalMotionFlags;
    };
    uint8_t  Index;
    uint16_t Reserved16Bits;
};

struct LapisDXVA_PicParams_AV1 {
    uint32_t width;
    uint32_t height;
    uint32_t max_width;
    uint32_t max_height;

    uint8_t  CurrPicTextureIndex;
    uint8_t  superres_denom;
    uint8_t  bitdepth;
    uint8_t  seq_profile;

    struct {
        uint8_t  cols;
        uint8_t  rows;
        uint16_t context_update_id;
        uint16_t widths[64];
        uint16_t heights[64];
    } tiles;

    union {
        struct {
            uint32_t use_128x128_superblock     : 1;
            uint32_t intra_edge_filter          : 1;
            uint32_t interintra_compound        : 1;
            uint32_t masked_compound            : 1;
            uint32_t warped_motion              : 1;
            uint32_t dual_filter                : 1;
            uint32_t jnt_comp                   : 1;
            uint32_t screen_content_tools       : 1;
            uint32_t integer_mv                 : 1;
            uint32_t cdef                       : 1;
            uint32_t restoration                : 1;
            uint32_t film_grain                 : 1;
            uint32_t intrabc                    : 1;
            uint32_t high_precision_mv          : 1;
            uint32_t switchable_motion_mode     : 1;
            uint32_t filter_intra               : 1;
            uint32_t disable_frame_end_update_cdf : 1;
            uint32_t disable_cdf_update         : 1;
            uint32_t reference_mode             : 1;
            uint32_t skip_mode                  : 1;
            uint32_t reduced_tx_set             : 1;
            uint32_t superres                   : 1;
            uint32_t tx_mode                    : 2;
            uint32_t use_ref_frame_mvs          : 1;
            uint32_t enable_ref_frame_mvs       : 1;
            uint32_t reference_frame_update     : 1;
            uint32_t Reserved                   : 5;
        };
        uint32_t CodingParamToolFlags;
    } coding;

    union {
        struct {
            uint8_t frame_type     : 2;
            uint8_t show_frame     : 1;
            uint8_t showable_frame : 1;
            uint8_t subsampling_x  : 1;
            uint8_t subsampling_y  : 1;
            uint8_t mono_chrome    : 1;
            uint8_t Reserved       : 1;
        };
        uint8_t FormatAndPictureInfoFlags;
    } format;

    uint8_t primary_ref_frame;
    uint8_t order_hint;
    uint8_t order_hint_bits;

    LapisDXVA_PicEntry_AV1 frame_refs[7];
    uint8_t RefFrameMapTextureIndex[8];

    struct {
        uint8_t filter_level[2];
        uint8_t filter_level_u;
        uint8_t filter_level_v;
        uint8_t sharpness_level;
        union {
            struct {
                uint8_t mode_ref_delta_enabled : 1;
                uint8_t mode_ref_delta_update  : 1;
                uint8_t delta_lf_multi         : 1;
                uint8_t delta_lf_present       : 1;
                uint8_t Reserved               : 4;
            };
            uint8_t ControlFlags;
        };
        int8_t   ref_deltas[8];
        int8_t   mode_deltas[2];
        uint8_t  delta_lf_res;
        uint8_t  frame_restoration_type[3];
        uint16_t log2_restoration_unit_size[3];
        uint16_t Reserved16Bits;
    } loop_filter;

    struct {
        union {
            struct {
                uint8_t delta_q_present : 1;
                uint8_t delta_q_res     : 2;
                uint8_t Reserved        : 5;
            };
            uint8_t ControlFlags;
        };
        uint8_t  base_qindex;
        int8_t   y_dc_delta_q;
        int8_t   u_dc_delta_q;
        int8_t   v_dc_delta_q;
        int8_t   u_ac_delta_q;
        int8_t   v_ac_delta_q;
        uint8_t  qm_y;
        uint8_t  qm_u;
        uint8_t  qm_v;
        uint16_t Reserved16Bits;
    } quantization;

    struct {
        union {
            struct {
                uint8_t damping  : 2;
                uint8_t bits     : 2;
                uint8_t Reserved : 4;
            };
            uint8_t ControlFlags;
        };
        union {
            struct { uint8_t primary : 6; uint8_t secondary : 2; };
            uint8_t combined;
        } y_strengths[8];
        union {
            struct { uint8_t primary : 6; uint8_t secondary : 2; };
            uint8_t combined;
        } uv_strengths[8];
    } cdef;

    uint8_t interp_filter;

    struct {
        union {
            struct {
                uint8_t enabled         : 1;
                uint8_t update_map      : 1;
                uint8_t update_data     : 1;
                uint8_t temporal_update : 1;
                uint8_t Reserved        : 4;
            };
            uint8_t ControlFlags;
        };
        uint8_t Reserved24Bits[3];
        union {
            struct {
                uint8_t alt_q      : 1;
                uint8_t alt_lf_y_v : 1;
                uint8_t alt_lf_y_h : 1;
                uint8_t alt_lf_u   : 1;
                uint8_t alt_lf_v   : 1;
                uint8_t ref_frame  : 1;
                uint8_t skip       : 1;
                uint8_t globalmv   : 1;
            };
            uint8_t mask;
        } feature_mask[8];
        int16_t feature_data[8][8];
    } segmentation;

    struct {
        union {
            struct {
                uint16_t apply_grain              : 1;
                uint16_t scaling_shift_minus8     : 2;
                uint16_t chroma_scaling_from_luma : 1;
                uint16_t ar_coeff_lag             : 2;
                uint16_t ar_coeff_shift_minus6    : 2;
                uint16_t grain_scale_shift        : 2;
                uint16_t overlap_flag             : 1;
                uint16_t clip_to_restricted_range : 1;
                uint16_t matrix_coeff_is_identity : 1;
                uint16_t Reserved                 : 3;
            };
            uint16_t ControlFlags;
        };
        uint16_t grain_seed;
        uint8_t  scaling_points_y[14][2];
        uint8_t  num_y_points;
        uint8_t  scaling_points_cb[10][2];
        uint8_t  num_cb_points;
        uint8_t  scaling_points_cr[10][2];
        uint8_t  num_cr_points;
        uint8_t  ar_coeffs_y[24];
        uint8_t  ar_coeffs_cb[25];
        uint8_t  ar_coeffs_cr[25];
        uint8_t  cb_mult;
        uint8_t  cb_luma_mult;
        uint8_t  cr_mult;
        uint8_t  cr_luma_mult;
        uint8_t  Reserved8Bits;
        int16_t  cb_offset;
        int16_t  cr_offset;
    } film_grain;

    uint32_t Reserved32Bits;
    uint32_t StatusReportFeedbackNumber;
};

struct LapisDXVA_Tile_AV1 {
    uint32_t DataOffset;
    uint32_t DataSize;
    uint16_t row;
    uint16_t column;
    uint16_t Reserved16Bits;
    uint8_t  anchor_frame;
    uint8_t  Reserved8Bits;
};

#pragma pack(pop)

static_assert(sizeof(LapisDXVA_PicEntry_AV1) == 36, "PicEntry_AV1 size mismatch");
static_assert(sizeof(LapisDXVA_PicParams_AV1) == 912, "PicParams_AV1 size mismatch");
static_assert(sizeof(LapisDXVA_Tile_AV1) == 16, "Tile_AV1 size mismatch");

// Synthesize OBU_SEQUENCE_HEADER from DXVA2 AV1 picture params.
void SynthesizeAv1SeqHeader(
    const LapisDXVA_PicParams_AV1& pp,
    std::vector<uint8_t>&          out);

// Build a complete AV1 temporal unit (TD + optional SeqHdr + OBU_FRAME with tile data).
bool AssembleAv1ObuFrame(
    const LapisDXVA_PicParams_AV1& pp,
    uint8_t                        refreshFrameFlags,
    const uint8_t                  refOrderHints[8],
    const LapisDXVA_Tile_AV1*      tiles,
    size_t                         tileCount,
    const uint8_t*                 bitstream,
    size_t                         bitstreamSize,
    bool                           emitSeqHdr,
    std::vector<uint8_t>&          out,
    const int32_t                  (*prevGmParams)[6] = nullptr);

} // namespace lapis_va
