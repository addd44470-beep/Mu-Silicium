#include "lapis_hevc_annexb.h"

#include <algorithm>

namespace lapis_va {

namespace {

class HevcBitWriter {
public:
    void writeBit(uint32_t bit) {
        if (m_bitPos == 0)
            m_bytes.push_back(0);
        if (bit & 1u)
            m_bytes.back() |= uint8_t(1u << (7u - m_bitPos));
        m_bitPos = (m_bitPos + 1u) & 7u;
    }

    void writeBits(uint32_t val, uint32_t count) {
        for (int32_t i = int32_t(count) - 1; i >= 0; --i)
            writeBit((val >> i) & 1u);
    }

    void writeUE(uint32_t val) {
        uint32_t code = val + 1u;
        uint32_t bits = 0;
        uint32_t tmp = code;
        while (tmp > 1u) {
            tmp >>= 1u;
            ++bits;
        }
        for (uint32_t i = 0; i < bits; ++i)
            writeBit(0);
        writeBits(code, bits + 1u);
    }

    void writeSE(int32_t val) {
        uint32_t mapped = (val <= 0)
            ? uint32_t((-val) * 2)
            : uint32_t(val * 2 - 1);
        writeUE(mapped);
    }

    void writeTrailingBits() {
        writeBit(1);
        while (m_bitPos != 0)
            writeBit(0);
    }

    void appendAnnexBNal(uint8_t nalUnitType, std::vector<uint8_t>& out) const {
        // 4-byte Annex-B start code + 2-byte HEVC NAL header (nuh_layer_id=0, nuh_temporal_id_plus1=1)
        out.push_back(0x00);
        out.push_back(0x00);
        out.push_back(0x00);
        out.push_back(0x01);
        out.push_back(uint8_t((nalUnitType & 0x3Fu) << 1));
        out.push_back(0x01);

        uint32_t zeroCount = 0;
        for (uint8_t b : m_bytes) {
            if (zeroCount >= 2 && b <= 0x03) {
                out.push_back(0x03);
                zeroCount = 0;
            }
            out.push_back(b);
            zeroCount = (b == 0x00) ? (zeroCount + 1u) : 0u;
        }
    }

private:
    std::vector<uint8_t> m_bytes;
    uint32_t m_bitPos = 0;
};

static uint8_t ChooseHevcLevelIdc(uint32_t width, uint32_t height) {
    uint32_t samples = width * height;
    if (samples <= 36864)   return 63;  // L2.1
    if (samples <= 122880)  return 63;
    if (samples <= 245760)  return 90;  // L3.0
    if (samples <= 552960)  return 93;  // L3.1
    if (samples <= 983040)  return 93;  // 720p30
    if (samples <= 2228224) return 120; // L4.0 (1080p30)
    if (samples <= 8912896) return 153; // L5.1 (4K)
    return 180;                         // L6.0
}

static void WriteProfileTierLevel(HevcBitWriter& bw, uint8_t profileIdc, uint8_t levelIdc) {
    bw.writeBits(0, 2);           // general_profile_space
    bw.writeBit(0);               // general_tier_flag
    bw.writeBits(profileIdc, 5);  // general_profile_idc (1=Main, 2=Main10)
    // general_profile_compatibility_flag[32]
    uint32_t compat = (1u << (31u - profileIdc));
    if (profileIdc == 1)
        compat |= (1u << (31u - 2));
    bw.writeBits(compat, 32);
    bw.writeBit(1);               // general_progressive_source_flag
    bw.writeBit(0);               // general_interlaced_source_flag
    bw.writeBit(1);               // general_non_packed_constraint_flag
    bw.writeBit(1);               // general_frame_only_constraint_flag
    // 44 reserved zero bits
    bw.writeBits(0, 32);
    bw.writeBits(0, 12);
    bw.writeBits(levelIdc, 8);
}

static size_t StartCodeLength(const uint8_t* data, size_t size) {
    if (size >= 4 && data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x00 && data[3] == 0x01)
        return 4;
    if (size >= 3 && data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x01)
        return 3;
    return 0;
}

} // namespace

void SynthesizeHevcVpsSpsPps(
    const LapisDXVA_PicParams_HEVC& pp,
    uint32_t                        codedWidth,
    uint32_t                        codedHeight,
    std::vector<uint8_t>&           out)
{
    uint32_t minCbSize = 1u << (pp.log2_min_luma_coding_block_size_minus3 + 3u);
    uint32_t picW = uint32_t(pp.PicWidthInMinCbsY) * minCbSize;
    uint32_t picH = uint32_t(pp.PicHeightInMinCbsY) * minCbSize;
    if (picW == 0) picW = codedWidth;
    if (picH == 0) picH = codedHeight;

    uint8_t profileIdc = (pp.bit_depth_luma_minus8 > 0 || pp.bit_depth_chroma_minus8 > 0) ? 2u : 1u;
    uint8_t levelIdc   = ChooseHevcLevelIdc(picW, picH);
    uint32_t maxDpbMinus1 = std::max<uint32_t>(1u, pp.sps_max_dec_pic_buffering_minus1);

    // ---- VPS (NAL unit type 32) ----
    {
        HevcBitWriter bw;
        bw.writeBits(0, 4);      // vps_video_parameter_set_id
        bw.writeBits(3, 2);      // vps_base_layer_internal/available flags
        bw.writeBits(0, 6);      // vps_max_layers_minus1
        bw.writeBits(0, 3);      // vps_max_sub_layers_minus1
        bw.writeBit(1);          // vps_temporal_id_nesting_flag
        bw.writeBits(0xFFFF, 16);// vps_reserved_0xffff_16bits
        WriteProfileTierLevel(bw, profileIdc, levelIdc);
        bw.writeBit(0);          // vps_sub_layer_ordering_info_present_flag
        bw.writeUE(maxDpbMinus1);// vps_max_dec_pic_buffering_minus1[0]
        bw.writeUE(pp.NoPicReorderingFlag ? 0u : std::min<uint32_t>(maxDpbMinus1, 2u)); // vps_max_num_reorder_pics[0]
        bw.writeUE(0);           // vps_max_latency_increase_plus1[0]
        bw.writeBits(0, 6);      // vps_max_layer_id
        bw.writeUE(0);           // vps_num_layer_sets_minus1
        bw.writeBit(0);          // vps_timing_info_present_flag
        bw.writeBit(0);          // vps_extension_flag
        bw.writeTrailingBits();
        bw.appendAnnexBNal(32, out);
    }

    // ---- SPS (NAL unit type 33) ----
    {
        HevcBitWriter bw;
        bw.writeBits(0, 4);      // sps_video_parameter_set_id
        bw.writeBits(0, 3);      // sps_max_sub_layers_minus1
        bw.writeBit(1);          // sps_temporal_id_nesting_flag
        WriteProfileTierLevel(bw, profileIdc, levelIdc);

        bw.writeUE(0);           // sps_seq_parameter_set_id
        uint32_t chroma = (pp.chroma_format_idc <= 3) ? pp.chroma_format_idc : 1u;
        bw.writeUE(chroma);
        if (chroma == 3)
            bw.writeBit(pp.separate_colour_plane_flag ? 1u : 0u);
        bw.writeUE(picW);
        bw.writeUE(picH);

        uint32_t subW = (chroma == 1 || chroma == 2) ? 2u : 1u;
        uint32_t subH = (chroma == 1) ? 2u : 1u;
        uint32_t cropR = (codedWidth > 0 && codedWidth < picW) ? (picW - codedWidth) : 0u;
        uint32_t cropB = (codedHeight > 0 && codedHeight < picH) ? (picH - codedHeight) : 0u;
        if (cropR >= subW || cropB >= subH) {
            bw.writeBit(1); // conformance_window_flag
            bw.writeUE(0);  // conf_win_left_offset
            bw.writeUE(cropR / subW);
            bw.writeUE(0);  // conf_win_top_offset
            bw.writeUE(cropB / subH);
        } else {
            bw.writeBit(0);
        }

        bw.writeUE(pp.bit_depth_luma_minus8);
        bw.writeUE(pp.bit_depth_chroma_minus8);
        bw.writeUE(pp.log2_max_pic_order_cnt_lsb_minus4);
        bw.writeBit(0);          // sps_sub_layer_ordering_info_present_flag
        bw.writeUE(maxDpbMinus1);
        bw.writeUE(pp.NoPicReorderingFlag ? 0u : std::min<uint32_t>(maxDpbMinus1, 2u));
        bw.writeUE(0);           // sps_max_latency_increase_plus1[0]

        bw.writeUE(pp.log2_min_luma_coding_block_size_minus3);
        bw.writeUE(pp.log2_diff_max_min_luma_coding_block_size);
        bw.writeUE(pp.log2_min_transform_block_size_minus2);
        bw.writeUE(pp.log2_diff_max_min_transform_block_size);
        bw.writeUE(pp.max_transform_hierarchy_depth_inter);
        bw.writeUE(pp.max_transform_hierarchy_depth_intra);
        bw.writeBit(0);          // scaling_list_enabled_flag
        bw.writeBit(pp.amp_enabled_flag ? 1u : 0u);
        bw.writeBit(pp.sample_adaptive_offset_enabled_flag ? 1u : 0u);
        bw.writeBit(0);          // pcm_enabled_flag
        bw.writeUE(0);           // num_short_term_ref_pic_sets
        bw.writeBit(pp.long_term_ref_pics_present_flag ? 1u : 0u);
        if (pp.long_term_ref_pics_present_flag)
            bw.writeUE(0);       // num_long_term_ref_pics_sps
        bw.writeBit(pp.sps_temporal_mvp_enabled_flag ? 1u : 0u);
        bw.writeBit(pp.strong_intra_smoothing_enabled_flag ? 1u : 0u);
        bw.writeBit(0);          // vui_parameters_present_flag
        bw.writeBit(0);          // sps_extension_present_flag
        bw.writeTrailingBits();
        bw.appendAnnexBNal(33, out);
    }

    // ---- PPS (NAL unit type 34) ----
    {
        HevcBitWriter bw;
        bw.writeUE(0);           // pps_pic_parameter_set_id
        bw.writeUE(0);           // pps_seq_parameter_set_id
        bw.writeBit(pp.dependent_slice_segments_enabled_flag ? 1u : 0u);
        bw.writeBit(pp.output_flag_present_flag ? 1u : 0u);
        bw.writeBits(pp.num_extra_slice_header_bits & 7u, 3);
        bw.writeBit(pp.sign_data_hiding_enabled_flag ? 1u : 0u);
        bw.writeBit(pp.cabac_init_present_flag ? 1u : 0u);
        bw.writeUE(pp.num_ref_idx_l0_default_active_minus1 & 0x0Fu);
        bw.writeUE(pp.num_ref_idx_l1_default_active_minus1 & 0x0Fu);
        bw.writeSE(pp.init_qp_minus26);
        bw.writeBit(pp.constrained_intra_pred_flag ? 1u : 0u);
        bw.writeBit(pp.transform_skip_enabled_flag ? 1u : 0u);
        bw.writeBit(pp.cu_qp_delta_enabled_flag ? 1u : 0u);
        if (pp.cu_qp_delta_enabled_flag)
            bw.writeUE(pp.diff_cu_qp_delta_depth);
        bw.writeSE(pp.pps_cb_qp_offset);
        bw.writeSE(pp.pps_cr_qp_offset);
        bw.writeBit(pp.pps_slice_chroma_qp_offsets_present_flag ? 1u : 0u);
        bw.writeBit(pp.weighted_pred_flag ? 1u : 0u);
        bw.writeBit(pp.weighted_bipred_flag ? 1u : 0u);
        bw.writeBit(pp.transquant_bypass_enabled_flag ? 1u : 0u);
        bw.writeBit(pp.tiles_enabled_flag ? 1u : 0u);
        bw.writeBit(pp.entropy_coding_sync_enabled_flag ? 1u : 0u);
        if (pp.tiles_enabled_flag) {
            bw.writeUE(pp.num_tile_columns_minus1);
            bw.writeUE(pp.num_tile_rows_minus1);
            bw.writeBit(pp.uniform_spacing_flag ? 1u : 0u);
            if (!pp.uniform_spacing_flag) {
                for (uint32_t i = 0; i < pp.num_tile_columns_minus1 && i < 19; ++i)
                    bw.writeUE(pp.column_width_minus1[i]);
                for (uint32_t i = 0; i < pp.num_tile_rows_minus1 && i < 21; ++i)
                    bw.writeUE(pp.row_height_minus1[i]);
            }
            bw.writeBit(pp.loop_filter_across_tiles_enabled_flag ? 1u : 0u);
        }
        bw.writeBit(pp.pps_loop_filter_across_slices_enabled_flag ? 1u : 0u);
        bool deblockCtrl = pp.deblocking_filter_override_enabled_flag
                        || pp.pps_deblocking_filter_disabled_flag
                        || pp.pps_beta_offset_div2 != 0
                        || pp.pps_tc_offset_div2 != 0;
        bw.writeBit(deblockCtrl ? 1u : 0u);
        if (deblockCtrl) {
            bw.writeBit(pp.deblocking_filter_override_enabled_flag ? 1u : 0u);
            bw.writeBit(pp.pps_deblocking_filter_disabled_flag ? 1u : 0u);
            if (!pp.pps_deblocking_filter_disabled_flag) {
                bw.writeSE(pp.pps_beta_offset_div2);
                bw.writeSE(pp.pps_tc_offset_div2);
            }
        }
        bw.writeBit(0);          // pps_scaling_list_data_present_flag
        bw.writeBit(pp.lists_modification_present_flag ? 1u : 0u);
        bw.writeUE(pp.log2_parallel_merge_level_minus2);
        bw.writeBit(pp.slice_segment_header_extension_present_flag ? 1u : 0u);
        bw.writeBit(0);          // pps_extension_present_flag
        bw.writeTrailingBits();
        bw.appendAnnexBNal(34, out);
    }
}

bool AssembleHevcAnnexBFrame(
    const LapisDXVA_PicParams_HEVC&     pp,
    const LapisDXVA_Slice_H264_Short*   slices,
    size_t                              sliceCount,
    const uint8_t*                      bitstream,
    size_t                              bitstreamSize,
    uint32_t                            codedWidth,
    uint32_t                            codedHeight,
    bool                                emitParamSets,
    std::vector<uint8_t>&               out)
{
    out.clear();
    if (!slices || sliceCount == 0 || !bitstream || bitstreamSize == 0)
        return false;

    out.reserve(bitstreamSize + sliceCount * 4 + 192);

    if (emitParamSets)
        SynthesizeHevcVpsSpsPps(pp, codedWidth, codedHeight, out);

    size_t emitted = 0;
    for (size_t i = 0; i < sliceCount; ++i) {
        size_t off = slices[i].BSNALunitDataLocation;
        size_t len = slices[i].SliceBytesInBuffer;
        if (off >= bitstreamSize || len == 0)
            continue;
        if (off + len > bitstreamSize)
            len = bitstreamSize - off;

        const uint8_t* p = bitstream + off;
        if (StartCodeLength(p, len) == 0) {
            out.push_back(0x00);
            out.push_back(0x00);
            out.push_back(0x00);
            out.push_back(0x01);
        }
        out.insert(out.end(), p, p + len);
        ++emitted;
    }

    return emitted > 0;
}

} // namespace lapis_va
