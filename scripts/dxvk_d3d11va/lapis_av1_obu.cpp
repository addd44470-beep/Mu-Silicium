#include "lapis_av1_obu.h"

#include <algorithm>
#include <cstring>

namespace lapis_va {

namespace {

static uint32_t FloorLog2(uint32_t x) {
    uint32_t s = 0;
    while (x > 1u) {
        x >>= 1u;
        ++s;
    }
    return s;
}

static uint32_t TileLog2(uint32_t blkSize, uint32_t target) {
    uint32_t k = 0;
    while ((blkSize << k) < target)
        ++k;
    return k;
}

static uint32_t CeilDiv(uint32_t a, uint32_t b) {
    return (a + b - 1u) / b;
}

static int32_t RelativeDist(int32_t a, int32_t b, uint32_t orderHintBits) {
    if (orderHintBits == 0)
        return 0;
    int32_t diff = a - b;
    int32_t m = 1 << (orderHintBits - 1u);
    diff = (diff & (m - 1)) - (diff & m);
    return diff;
}

static void WriteLeb128(uint32_t val, std::vector<uint8_t>& out) {
    do {
        uint8_t byte = uint8_t(val & 0x7Fu);
        val >>= 7u;
        if (val != 0)
            byte |= 0x80u;
        out.push_back(byte);
    } while (val != 0);
}

class Av1BitWriter {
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

    void writeNS(uint32_t n, uint32_t val) {
        if (n <= 1u)
            return;
        uint32_t w = FloorLog2(n) + 1u;
        uint32_t m = (1u << w) - n;
        if (val < m) {
            writeBits(val, w - 1u);
        } else {
            writeBits(val + m, w);
        }
    }

    void writeSU(uint32_t n, int32_t val) {
        uint32_t mask = (n >= 32u) ? 0xFFFFFFFFu : ((1u << n) - 1u);
        writeBits(uint32_t(val) & mask, n);
    }

    void writeSubexp(int32_t val, uint32_t numSyms, uint32_t k) {
        // AV1 §5.9.26 encode_unsigned_subexp_with_ref for ref=0 / unsigned
        uint32_t v = uint32_t(val);
        uint32_t i = 0;
        uint32_t mk = 0;
        while (true) {
            uint32_t b2 = i ? (k + i - 1u) : k;
            uint32_t a = 1u << b2;
            if (numSyms <= mk + 3u * a) {
                writeNS(numSyms - mk, v - mk);
                return;
            }
            if (v < mk + a) {
                writeBit(0);
                writeBits(v - mk, b2);
                return;
            }
            writeBit(1);
            mk += a;
            ++i;
        }
    }

    void writeSubexpRef(int32_t val, int32_t ref, int32_t rMin, int32_t rMax, uint32_t k) {
        uint32_t numSyms = uint32_t(rMax - rMin);
        int32_t r = std::max(rMin, std::min(rMax - 1, ref));
        int32_t v = std::max(rMin, std::min(rMax - 1, val)) - rMin;
        int32_t rr = r - rMin;
        int32_t mapped;
        if ((rr << 1) <= int32_t(numSyms)) {
            int32_t d = v - rr;
            if (v >= rr && v <= rr * 2)
                mapped = (d >= 0) ? (d * 2) : (-d * 2 - 1);
            else if (v < rr)
                mapped = (-d) * 2 - 1;
            else
                mapped = v;
        } else {
            int32_t invV = int32_t(numSyms) - 1 - v;
            int32_t invR = int32_t(numSyms) - 1 - rr;
            int32_t d = invV - invR;
            int32_t invM;
            if (invV >= invR && invV <= invR * 2)
                invM = (d >= 0) ? (d * 2) : (-d * 2 - 1);
            else if (invV < invR)
                invM = (-d) * 2 - 1;
            else
                invM = invV;
            mapped = invM;
        }
        writeSubexp(mapped, numSyms, k);
    }

    void writeTrailingBits() {
        writeBit(1);
        while (m_bitPos != 0)
            writeBit(0);
    }

    void byteAlign() {
        while (m_bitPos != 0)
            writeBit(0);
    }

    const std::vector<uint8_t>& bytes() const { return m_bytes; }

    void appendBytes(const uint8_t* data, size_t len) {
        byteAlign();
        m_bytes.insert(m_bytes.end(), data, data + len);
    }

    void appendU32LE(uint32_t v) {
        byteAlign();
        m_bytes.push_back(uint8_t(v & 0xFFu));
        m_bytes.push_back(uint8_t((v >> 8) & 0xFFu));
        m_bytes.push_back(uint8_t((v >> 16) & 0xFFu));
        m_bytes.push_back(uint8_t((v >> 24) & 0xFFu));
    }

    void wrapObu(uint8_t obuType, std::vector<uint8_t>& out) const {
        // obu_forbidden_bit=0, obu_type, obu_extension_flag=0, obu_has_size_field=1, reserved=0
        out.push_back(uint8_t(((obuType & 0x0Fu) << 3) | 0x02u));
        WriteLeb128(uint32_t(m_bytes.size()), out);
        out.insert(out.end(), m_bytes.begin(), m_bytes.end());
    }

private:
    std::vector<uint8_t> m_bytes;
    uint32_t m_bitPos = 0;
};

static uint8_t ChooseAv1LevelIdx(uint32_t w, uint32_t h) {
    uint32_t pixels = w * h;
    if (pixels <= 442368)  return 5;  // L3.1
    if (pixels <= 921600)  return 5;  // 720p30 (L3.1)
    if (pixels <= 2228224) return 8;  // 1080p30 (L4.0)
    if (pixels <= 8912896) return 13; // 4K (L5.1)
    return 17;                         // 8K (L6.1)
}

static uint8_t ReverseLrType(uint8_t dxvaType) {
    // FFmpeg libavcodec/dxva2_av1.c:
    //   remap_lr_type[4] = { AV1_RESTORE_NONE(0), AV1_RESTORE_SWITCHABLE(3),
    //                        AV1_RESTORE_WIENER(1), AV1_RESTORE_SGRPROJ(2) };
    // Exact inverse mapping (DXVA -> AV1 bitstream lr_type):
    switch (dxvaType) {
        case 0: return 0; // NONE       -> 0
        case 1: return 2; // SGRPROJ    -> 2
        case 2: return 3; // SWITCHABLE -> 3
        case 3: return 1; // WIENER     -> 1
        default: return 0;
    }
}

static void WriteDeltaQ(Av1BitWriter& bw, int8_t delta) {
    if (delta != 0) {
        bw.writeBit(1);
        bw.writeSU(7, delta);
    } else {
        bw.writeBit(0);
    }
}

static void WriteSuperresParams(Av1BitWriter& bw, const LapisDXVA_PicParams_AV1& pp) {
    if (pp.coding.superres) {
        if (pp.superres_denom > 8 && pp.superres_denom <= 16) {
            bw.writeBit(1);
            bw.writeBits((pp.superres_denom - 9u) & 7u, 3);
        } else {
            bw.writeBit(0);
        }
    }
}

} // namespace

void SynthesizeAv1SeqHeader(
    const LapisDXVA_PicParams_AV1& pp,
    std::vector<uint8_t>&          out)
{
    uint32_t maxW = pp.max_width ? pp.max_width : pp.width;
    uint32_t maxH = pp.max_height ? pp.max_height : pp.height;
    uint32_t maxWMinus1 = maxW ? (maxW - 1u) : 0u;
    uint32_t maxHMinus1 = maxH ? (maxH - 1u) : 0u;
    bool enableOrderHint = (pp.order_hint_bits > 0);
    bool enableRefMvs = enableOrderHint && (pp.coding.enable_ref_frame_mvs != 0);

    Av1BitWriter bw;
    bw.writeBits(pp.seq_profile & 7u, 3);
    bw.writeBit(0); // still_picture
    bw.writeBit(0); // reduced_still_picture_header
    bw.writeBit(0); // timing_info_present_flag
    bw.writeBit(0); // initial_display_delay_present_flag
    bw.writeBits(0, 5); // operating_points_cnt_minus_1 = 0
    bw.writeBits(0, 12); // operating_point_idc[0]
    bw.writeBits(ChooseAv1LevelIdx(maxW, maxH), 5); // seq_level_idx[0]
    if (ChooseAv1LevelIdx(maxW, maxH) > 7)
        bw.writeBit(0); // seq_tier[0]

    // frame_width_bits_minus_1 = 15, frame_height_bits_minus_1 = 15 (16 bits each)
    bw.writeBits(15, 4);
    bw.writeBits(15, 4);
    bw.writeBits(maxWMinus1 & 0xFFFFu, 16);
    bw.writeBits(maxHMinus1 & 0xFFFFu, 16);
    bw.writeBit(0); // frame_id_numbers_present_flag

    bw.writeBit(pp.coding.use_128x128_superblock ? 1u : 0u);
    bw.writeBit(pp.coding.filter_intra ? 1u : 0u);
    bw.writeBit(pp.coding.intra_edge_filter ? 1u : 0u);

    // Non-reduced still picture header tools:
    bw.writeBit(pp.coding.interintra_compound ? 1u : 0u);
    bw.writeBit(pp.coding.masked_compound ? 1u : 0u);
    bw.writeBit(1); // enable_warped_motion (safe superset; per-frame flag controls actual use)
    bw.writeBit(pp.coding.dual_filter ? 1u : 0u);
    bw.writeBit(enableOrderHint ? 1u : 0u);
    if (enableOrderHint) {
        bw.writeBit(pp.coding.jnt_comp ? 1u : 0u);
        bw.writeBit(enableRefMvs ? 1u : 0u);
    }
    bw.writeBit(1); // seq_choose_screen_content_tools
    bw.writeBit(1); // seq_choose_integer_mv
    if (enableOrderHint)
        bw.writeBits((pp.order_hint_bits - 1u) & 7u, 3);
    bw.writeBit(pp.coding.superres ? 1u : 0u);
    bw.writeBit(pp.coding.cdef ? 1u : 0u);
    bw.writeBit(pp.coding.restoration ? 1u : 0u);

    // color_config()
    bw.writeBit(pp.bitdepth == 10 ? 1u : 0u); // high_bitdepth
    if (pp.seq_profile == 2 && pp.bitdepth == 12)
        bw.writeBit(1); // twelve_bit
    if (pp.seq_profile != 1)
        bw.writeBit(pp.format.mono_chrome ? 1u : 0u);
    bw.writeBit(0); // color_description_present_flag
    if (!pp.format.mono_chrome) {
        bw.writeBit(0); // color_range (TV/limited)
        if (pp.seq_profile == 0) {
            bw.writeBits(0, 2); // chroma_sample_position = UNKNOWN
        }
        bw.writeBit(1); // separate_uv_delta_q = 1 (allows exact u/v dc/ac deltas)
    }

    bw.writeBit(pp.coding.film_grain ? 1u : 0u);
    bw.writeTrailingBits();
    bw.wrapObu(1 /* OBU_SEQUENCE_HEADER */, out);
}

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
    const int32_t                  (*prevGmParams)[6])
{
    out.clear();
    if (!bitstream || bitstreamSize == 0)
        return false;

    out.reserve(bitstreamSize + tileCount * 4 + 256);

    // Temporal delimiter OBU (OBU_TEMPORAL_DELIMITER = 2, has_size = 1, size = 0)
    out.push_back(0x12);
    out.push_back(0x00);

    if (emitSeqHdr)
        SynthesizeAv1SeqHeader(pp, out);

    // Build OBU_FRAME (type = 6): uncompressed_header() + byte_alignment() + tile_group_obu()
    Av1BitWriter bw;
    uint32_t frameType = pp.format.frame_type & 3u; // 0=KEY, 1=INTER, 2=INTRA_ONLY, 3=SWITCH
    bool frameIsIntra = (frameType == 0 || frameType == 2);
    bool showFrame = (pp.format.show_frame != 0);
    bool isKeyAndShow = (frameType == 0 && showFrame);
    bool enableOrderHint = (pp.order_hint_bits > 0);
    bool enableRefMvs = enableOrderHint && (pp.coding.enable_ref_frame_mvs != 0);
    uint32_t maxW = pp.max_width ? pp.max_width : pp.width;
    uint32_t maxH = pp.max_height ? pp.max_height : pp.height;
    uint32_t curW = pp.width ? pp.width : maxW;
    uint32_t curH = pp.height ? pp.height : maxH;
    bool use128 = (pp.coding.use_128x128_superblock != 0);
    bool mono = (pp.format.mono_chrome != 0);

    bw.writeBit(0); // show_existing_frame = 0
    bw.writeBits(frameType, 2);
    bw.writeBit(showFrame ? 1u : 0u);
    if (!showFrame)
        bw.writeBit(pp.format.showable_frame ? 1u : 0u);

    bool errResilient = (frameType == 3) || isKeyAndShow; // SWITCH_FRAME and KEY+show_frame imply error_resilient_mode=1
    if (!errResilient)
        bw.writeBit(0); // error_resilient_mode = 0

    bw.writeBit(pp.coding.disable_cdf_update ? 1u : 0u);
    bw.writeBit(pp.coding.screen_content_tools ? 1u : 0u);
    if (pp.coding.screen_content_tools)
        bw.writeBit(pp.coding.integer_mv ? 1u : 0u);

    // AV1 §5.9.2: frame_size_override_flag IS coded on KEY+show_frame (only omitted on SWITCH_FRAME / reduced_still_picture_header)
    bool frameSizeOverride = (curW != maxW || curH != maxH);
    if (frameType != 3)
        bw.writeBit(frameSizeOverride ? 1u : 0u);

    if (enableOrderHint)
        bw.writeBits(pp.order_hint, pp.order_hint_bits);

    if (!frameIsIntra && !errResilient)
        bw.writeBits(pp.primary_ref_frame & 7u, 3);

    if (frameType == 3 || isKeyAndShow) {
        // implicit refresh_frame_flags = 0xFF
    } else {
        bw.writeBits(refreshFrameFlags, 8);
    }

    if (frameIsIntra) {
        // frame_size()
        if (frameSizeOverride) {
            bw.writeBits((curW - 1u) & 0xFFFFu, 16);
            bw.writeBits((curH - 1u) & 0xFFFFu, 16);
        }
        WriteSuperresParams(bw, pp);
        bw.writeBit(0); // render_and_frame_size_different = 0
        if (pp.coding.screen_content_tools && (!pp.coding.superres || pp.superres_denom <= 8))
            bw.writeBit(pp.coding.intrabc ? 1u : 0u);
    } else {
        if (enableOrderHint)
            bw.writeBit(0); // frame_refs_short_signaling = 0
        for (int i = 0; i < 7; ++i)
            bw.writeBits(pp.frame_refs[i].Index & 7u, 3);
        if (frameSizeOverride && !errResilient) {
            // frame_size_with_refs(): found_ref = 0 for all 7 refs -> write explicit frame_size + render_size
            for (int i = 0; i < 7; ++i)
                bw.writeBit(0);
            bw.writeBits((curW - 1u) & 0xFFFFu, 16);
            bw.writeBits((curH - 1u) & 0xFFFFu, 16);
            WriteSuperresParams(bw, pp);
            bw.writeBit(0); // render_and_frame_size_different = 0
        } else {
            // frame_size() + render_size()
            if (frameSizeOverride) {
                bw.writeBits((curW - 1u) & 0xFFFFu, 16);
                bw.writeBits((curH - 1u) & 0xFFFFu, 16);
            }
            WriteSuperresParams(bw, pp);
            bw.writeBit(0); // render_and_frame_size_different = 0
        }
        if (!pp.coding.integer_mv)
            bw.writeBit(pp.coding.high_precision_mv ? 1u : 0u);
        // read_interpolation_filter()
        if (pp.interp_filter == 4) {
            bw.writeBit(1); // is_filter_switchable
        } else {
            bw.writeBit(0);
            bw.writeBits(pp.interp_filter & 3u, 2);
        }
        bw.writeBit(pp.coding.switchable_motion_mode ? 1u : 0u);
        if (!errResilient && enableRefMvs)
            bw.writeBit(pp.coding.use_ref_frame_mvs ? 1u : 0u);
    }

    if (!pp.coding.disable_cdf_update)
        bw.writeBit(pp.coding.disable_frame_end_update_cdf ? 1u : 0u);

    // tile_info() (§5.9.15)
    uint32_t miCols = 2u * CeilDiv(curW, 8u);
    uint32_t miRows = 2u * CeilDiv(curH, 8u);
    uint32_t sbCols = use128 ? CeilDiv(miCols, 32u) : CeilDiv(miCols, 16u);
    uint32_t sbRows = use128 ? CeilDiv(miRows, 32u) : CeilDiv(miRows, 16u);
    uint32_t sbShift = use128 ? 5u : 4u;
    uint32_t maxTileWidthSb = 4096u >> (sbShift + 2u);
    uint32_t maxTileAreaSb = (4096u * 2304u) >> (2u * sbShift + 4u);
    uint32_t minLog2TileCols = TileLog2(maxTileWidthSb, sbCols);
    uint32_t maxLog2TileCols = TileLog2(1u, std::min(sbCols, 64u));
    uint32_t maxLog2TileRows = TileLog2(1u, std::min(sbRows, 64u));
    uint32_t minLog2Tiles = std::max(minLog2TileCols, TileLog2(maxTileAreaSb, sbRows * sbCols));

    uint32_t tCols = pp.tiles.cols ? pp.tiles.cols : 1u;
    uint32_t tRows = pp.tiles.rows ? pp.tiles.rows : 1u;
    uint32_t actualTileCols = tCols;
    uint32_t actualTileRows = tRows;
    if (tCols == 1u && tRows == 1u && minLog2TileCols == 0u && minLog2Tiles == 0u) {
        bw.writeBit(1); // uniform_tile_spacing_flag = 1
        if (minLog2TileCols < maxLog2TileCols)
            bw.writeBit(0);
        if (minLog2Tiles < maxLog2TileRows)
            bw.writeBit(0);
    } else {
        bw.writeBit(0); // uniform_tile_spacing_flag = 0
        uint32_t widestTileSb = 1u;
        uint32_t startSb = 0;
        uint32_t colCount = 0;
        for (uint32_t i = 0; i < 64u && startSb < sbCols; ++i) {
            uint32_t maxWidth = std::min(sbCols - startSb, maxTileWidthSb);
            uint32_t w = (i < tCols && pp.tiles.widths[i]) ? uint32_t(pp.tiles.widths[i]) : maxWidth;
            w = std::max(1u, std::min(w, maxWidth));
            bw.writeNS(maxWidth, w - 1u);
            widestTileSb = std::max(widestTileSb, w);
            startSb += w;
            ++colCount;
        }
        actualTileCols = colCount ? colCount : 1u;
        // AV1 §5.9.15: maxTileHeightSb = max(1, maxTileAreaSb / widestTileSb)
        // where maxTileAreaSb is already clamped by MAX_TILE_AREA (4096*2304).
        uint32_t maxTileHeightSb = std::max(1u, maxTileAreaSb / widestTileSb);
        if (minLog2Tiles > 0u) {
            uint32_t minArea = (sbRows * sbCols) >> (minLog2Tiles + 1u);
            if (minArea > 0u && (minArea / widestTileSb) < maxTileHeightSb)
                maxTileHeightSb = std::max(1u, minArea / widestTileSb);
        }
        startSb = 0;
        uint32_t rowCount = 0;
        for (uint32_t i = 0; i < 64u && startSb < sbRows; ++i) {
            uint32_t maxHeight = std::min(sbRows - startSb, maxTileHeightSb);
            uint32_t h = (i < tRows && pp.tiles.heights[i]) ? uint32_t(pp.tiles.heights[i]) : maxHeight;
            h = std::max(1u, std::min(h, maxHeight));
            bw.writeNS(maxHeight, h - 1u);
            startSb += h;
            ++rowCount;
        }
        actualTileRows = rowCount ? rowCount : 1u;
        uint32_t tileColsLog2 = TileLog2(1u, actualTileCols);
        uint32_t tileRowsLog2 = TileLog2(1u, actualTileRows);
        uint32_t tileBits = tileColsLog2 + tileRowsLog2;
        if (tileBits > 0) {
            bw.writeBits(pp.tiles.context_update_id & ((1u << tileBits) - 1u), tileBits);
            bw.writeBits(3, 2); // tile_size_bytes_minus_1 = 3 (4-byte LE tile size)
        }
    }

    // quantization_params() (§5.9.12)
    bw.writeBits(pp.quantization.base_qindex, 8);
    WriteDeltaQ(bw, pp.quantization.y_dc_delta_q);
    if (!mono) {
        bool diffUv = (pp.quantization.u_dc_delta_q != pp.quantization.v_dc_delta_q)
                   || (pp.quantization.u_ac_delta_q != pp.quantization.v_ac_delta_q);
        bw.writeBit(diffUv ? 1u : 0u);
        WriteDeltaQ(bw, pp.quantization.u_dc_delta_q);
        WriteDeltaQ(bw, pp.quantization.u_ac_delta_q);
        if (diffUv) {
            WriteDeltaQ(bw, pp.quantization.v_dc_delta_q);
            WriteDeltaQ(bw, pp.quantization.v_ac_delta_q);
        }
    }
    bool usingQmatrix = (pp.quantization.qm_y != 0xFF);
    bw.writeBit(usingQmatrix ? 1u : 0u);
    if (usingQmatrix) {
        bw.writeBits(pp.quantization.qm_y & 0x0Fu, 4);
        bw.writeBits(pp.quantization.qm_u & 0x0Fu, 4);
        bw.writeBits(pp.quantization.qm_v & 0x0Fu, 4);
    }

    // segmentation_params() (§5.9.14)
    bw.writeBit(pp.segmentation.enabled ? 1u : 0u);
    if (pp.segmentation.enabled) {
        if (pp.primary_ref_frame == 7) {
            // implicit update_map=1, temporal_update=0, update_data=1
        } else {
            bw.writeBit(pp.segmentation.update_map ? 1u : 0u);
            if (pp.segmentation.update_map)
                bw.writeBit(pp.segmentation.temporal_update ? 1u : 0u);
            bw.writeBit(pp.segmentation.update_data ? 1u : 0u);
        }
        if (pp.primary_ref_frame == 7 || pp.segmentation.update_data) {
            static const uint8_t kSegBits[8]   = { 8, 6, 6, 6, 6, 3, 0, 0 };
            static const bool    kSegSigned[8] = { true, true, true, true, true, false, false, false };
            for (int i = 0; i < 8; ++i) {
                uint8_t mask = pp.segmentation.feature_mask[i].mask;
                for (int j = 0; j < 8; ++j) {
                    bool en = ((mask >> j) & 1u) != 0;
                    bw.writeBit(en ? 1u : 0u);
                    if (en && kSegBits[j] > 0) {
                        if (kSegSigned[j])
                            bw.writeSU(kSegBits[j] + 1u, pp.segmentation.feature_data[i][j]);
                        else
                            bw.writeBits(uint32_t(pp.segmentation.feature_data[i][j]), kSegBits[j]);
                    }
                }
            }
        }
    }

    // delta_q_params() (§5.9.17)
    bool deltaQPresent = (pp.quantization.base_qindex > 0) && (pp.quantization.delta_q_present != 0);
    if (pp.quantization.base_qindex > 0) {
        bw.writeBit(deltaQPresent ? 1u : 0u);
        if (deltaQPresent)
            bw.writeBits(pp.quantization.delta_q_res & 3u, 2);
    }

    // delta_lf_params() (§5.9.18)
    if (deltaQPresent && !pp.coding.intrabc) {
        bw.writeBit(pp.loop_filter.delta_lf_present ? 1u : 0u);
        if (pp.loop_filter.delta_lf_present) {
            bw.writeBits(pp.loop_filter.delta_lf_res & 3u, 2);
            bw.writeBit(pp.loop_filter.delta_lf_multi ? 1u : 0u);
        }
    }

    bool codedLossless = (pp.quantization.base_qindex == 0)
                      && (pp.quantization.y_dc_delta_q == 0)
                      && (pp.quantization.u_dc_delta_q == 0)
                      && (pp.quantization.v_dc_delta_q == 0)
                      && (pp.quantization.u_ac_delta_q == 0)
                      && (pp.quantization.v_ac_delta_q == 0)
                      && !pp.segmentation.enabled;
    bool allLossless = codedLossless && !pp.coding.superres;

    // loop_filter_params() (§5.9.11)
    if (!codedLossless && !pp.coding.intrabc) {
        bw.writeBits(pp.loop_filter.filter_level[0] & 0x3Fu, 6);
        bw.writeBits(pp.loop_filter.filter_level[1] & 0x3Fu, 6);
        if (!mono && (pp.loop_filter.filter_level[0] || pp.loop_filter.filter_level[1])) {
            bw.writeBits(pp.loop_filter.filter_level_u & 0x3Fu, 6);
            bw.writeBits(pp.loop_filter.filter_level_v & 0x3Fu, 6);
        }
        bw.writeBits(pp.loop_filter.sharpness_level & 7u, 3);
        bw.writeBit(pp.loop_filter.mode_ref_delta_enabled ? 1u : 0u);
        if (pp.loop_filter.mode_ref_delta_enabled) {
            bw.writeBit(pp.loop_filter.mode_ref_delta_update ? 1u : 0u);
            if (pp.loop_filter.mode_ref_delta_update) {
                for (int i = 0; i < 8; ++i) {
                    bw.writeBit(1);
                    bw.writeSU(7, pp.loop_filter.ref_deltas[i]);
                }
                for (int i = 0; i < 2; ++i) {
                    bw.writeBit(1);
                    bw.writeSU(7, pp.loop_filter.mode_deltas[i]);
                }
            }
        }
    }

    // cdef_params() (§5.9.19)
    if (!codedLossless && !pp.coding.intrabc && pp.coding.cdef) {
        bw.writeBits(pp.cdef.damping & 3u, 2);
        bw.writeBits(pp.cdef.bits & 3u, 2);
        uint32_t count = 1u << (pp.cdef.bits & 3u);
        for (uint32_t i = 0; i < count; ++i) {
            bw.writeBits(pp.cdef.y_strengths[i].primary & 0x0Fu, 4);
            uint32_t secY = pp.cdef.y_strengths[i].secondary;
            bw.writeBits(secY == 4 ? 3u : (secY & 3u), 2);
            if (!mono) {
                bw.writeBits(pp.cdef.uv_strengths[i].primary & 0x0Fu, 4);
                uint32_t secUv = pp.cdef.uv_strengths[i].secondary;
                bw.writeBits(secUv == 4 ? 3u : (secUv & 3u), 2);
            }
        }
    }

    // lr_params() (§5.9.20)
    if (!allLossless && !pp.coding.intrabc && pp.coding.restoration) {
        bool usesLr = false;
        bool usesChromaLr = false;
        int planes = mono ? 1 : 3;
        for (int i = 0; i < planes; ++i) {
            uint8_t lr = ReverseLrType(pp.loop_filter.frame_restoration_type[i]);
            bw.writeBits(lr & 3u, 2);
            if (lr != 0) {
                usesLr = true;
                if (i > 0) usesChromaLr = true;
            }
        }
        if (usesLr) {
            uint32_t yShift = pp.loop_filter.log2_restoration_unit_size[0];
            uint32_t lrUnitShift = (yShift >= 6u) ? (yShift - 6u) : 2u;
            if (use128) {
                bw.writeBit(lrUnitShift >= 2u ? 1u : 0u);
            } else {
                bw.writeBit(lrUnitShift >= 1u ? 1u : 0u);
                if (lrUnitShift >= 1u)
                    bw.writeBit(lrUnitShift >= 2u ? 1u : 0u);
            }
            if (usesChromaLr) {
                uint32_t uvShift = pp.loop_filter.log2_restoration_unit_size[1];
                bw.writeBit(uvShift < yShift ? 1u : 0u);
            }
        }
    }

    // read_tx_mode()
    if (!codedLossless) {
        bw.writeBit(pp.coding.tx_mode == 2 ? 1u : 0u); // 2 = TX_MODE_SELECT
    }

    // frame_reference_mode()
    if (!frameIsIntra)
        bw.writeBit(pp.coding.reference_mode ? 1u : 0u);

    // skip_mode_params() (§5.9.22)
    if (!frameIsIntra && pp.coding.reference_mode && enableOrderHint) {
        int32_t forwardIdx = -1, backwardIdx = -1;
        int32_t forwardHint = 0, backwardHint = 0;
        for (int i = 0; i < 7; ++i) {
            uint8_t slot = pp.frame_refs[i].Index & 7u;
            int32_t refHint = refOrderHints[slot];
            int32_t dist = RelativeDist(refHint, pp.order_hint, pp.order_hint_bits);
            if (dist < 0) {
                if (forwardIdx < 0 || RelativeDist(refHint, forwardHint, pp.order_hint_bits) > 0) {
                    forwardIdx = i;
                    forwardHint = refHint;
                }
            } else if (dist > 0) {
                if (backwardIdx < 0 || RelativeDist(refHint, backwardHint, pp.order_hint_bits) < 0) {
                    backwardIdx = i;
                    backwardHint = refHint;
                }
            }
        }
        bool skipAllowed = false;
        if (forwardIdx >= 0 && backwardIdx >= 0) {
            skipAllowed = true;
        } else if (forwardIdx >= 0) {
            int32_t secondIdx = -1, secondHint = 0;
            for (int i = 0; i < 7; ++i) {
                uint8_t slot = pp.frame_refs[i].Index & 7u;
                int32_t refHint = refOrderHints[slot];
                if (RelativeDist(refHint, forwardHint, pp.order_hint_bits) < 0) {
                    if (secondIdx < 0 || RelativeDist(refHint, secondHint, pp.order_hint_bits) > 0) {
                        secondIdx = i;
                        secondHint = refHint;
                    }
                }
            }
            skipAllowed = (secondIdx >= 0);
        }
        if (skipAllowed)
            bw.writeBit(pp.coding.skip_mode ? 1u : 0u);
    }

    if (!frameIsIntra && !errResilient)
        bw.writeBit(pp.coding.warped_motion ? 1u : 0u);

    bw.writeBit(pp.coding.reduced_tx_set ? 1u : 0u);

    // global_motion_params() (§5.9.24)
    if (!frameIsIntra) {
        static const int32_t kDefaultGm[6] = { 0, 0, (1 << 16), 0, 0, (1 << 16) };
        for (int i = 0; i < 7; ++i) {
            uint8_t wmtype = pp.frame_refs[i].wminvalid ? 0u : (pp.frame_refs[i].wmtype & 3u);
            if (wmtype == 0) {
                bw.writeBit(0); // IDENTITY
            } else {
                bw.writeBit(1);
                bool isRotZoom = (wmtype == 2);
                bw.writeBit(isRotZoom ? 1u : 0u);
                if (!isRotZoom) {
                    bool isTrans = (wmtype == 1);
                    bw.writeBit(isTrans ? 1u : 0u);
                }
                const int32_t* mat = pp.frame_refs[i].wmmat;
                const int32_t* prev = prevGmParams ? prevGmParams[i] : kDefaultGm;
                // AV1 §5.9.24 / §5.9.26: decode_subexp always uses k = 3;
                // WARPEDMODEL_PREC_BITS = 16, GM_ALPHA_PREC_BITS = 15 (precDiff=1),
                // GM_TRANS_PREC_BITS = 6 (precDiff=10), GM_TRANS_ONLY_PREC_BITS = 3 (precDiff=13+!hp).
                if (wmtype == 1) { // TRANSLATION
                    uint32_t absBits = 9u - (pp.coding.high_precision_mv ? 0u : 1u);
                    uint32_t precDiff = 13u + (pp.coding.high_precision_mv ? 0u : 1u);
                    int32_t lim = 1 << absBits;
                    bw.writeSubexpRef(mat[0] >> precDiff, prev[0] >> precDiff, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[1] >> precDiff, prev[1] >> precDiff, -lim, lim + 1, 3);
                } else if (wmtype == 2) { // ROTZOOM
                    int32_t lim = 1 << 12;
                    bw.writeSubexpRef((mat[2] - (1 << 16)) >> 1, (prev[2] - (1 << 16)) >> 1, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[3] >> 1, prev[3] >> 1, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[0] >> 10, prev[0] >> 10, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[1] >> 10, prev[1] >> 10, -lim, lim + 1, 3);
                } else { // AFFINE
                    int32_t lim = 1 << 12;
                    bw.writeSubexpRef((mat[2] - (1 << 16)) >> 1, (prev[2] - (1 << 16)) >> 1, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[3] >> 1, prev[3] >> 1, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[4] >> 1, prev[4] >> 1, -lim, lim + 1, 3);
                    bw.writeSubexpRef((mat[5] - (1 << 16)) >> 1, (prev[5] - (1 << 16)) >> 1, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[0] >> 10, prev[0] >> 10, -lim, lim + 1, 3);
                    bw.writeSubexpRef(mat[1] >> 10, prev[1] >> 10, -lim, lim + 1, 3);
                }
            }
        }
    }

    // film_grain_params() (§5.9.30)
    if (pp.coding.film_grain && (showFrame || pp.format.showable_frame)) {
        bw.writeBit(pp.film_grain.apply_grain ? 1u : 0u);
        if (pp.film_grain.apply_grain) {
            bw.writeBits(pp.film_grain.grain_seed, 16);
            if (frameType == 1)
                bw.writeBit(1); // update_grain = 1
            bw.writeBits(pp.film_grain.num_y_points & 0x0Fu, 4);
            for (int i = 0; i < pp.film_grain.num_y_points && i < 14; ++i) {
                bw.writeBits(pp.film_grain.scaling_points_y[i][0], 8);
                bw.writeBits(pp.film_grain.scaling_points_y[i][1], 8);
            }
            if (!mono)
                bw.writeBit(pp.film_grain.chroma_scaling_from_luma ? 1u : 0u);
            if (!mono && !pp.film_grain.chroma_scaling_from_luma) {
                bw.writeBits(pp.film_grain.num_cb_points & 0x0Fu, 4);
                for (int i = 0; i < pp.film_grain.num_cb_points && i < 10; ++i) {
                    bw.writeBits(pp.film_grain.scaling_points_cb[i][0], 8);
                    bw.writeBits(pp.film_grain.scaling_points_cb[i][1], 8);
                }
                bw.writeBits(pp.film_grain.num_cr_points & 0x0Fu, 4);
                for (int i = 0; i < pp.film_grain.num_cr_points && i < 10; ++i) {
                    bw.writeBits(pp.film_grain.scaling_points_cr[i][0], 8);
                    bw.writeBits(pp.film_grain.scaling_points_cr[i][1], 8);
                }
            }
            bw.writeBits(pp.film_grain.scaling_shift_minus8 & 3u, 2);
            bw.writeBits(pp.film_grain.ar_coeff_lag & 3u, 2);
            int numPosLuma = 2 * pp.film_grain.ar_coeff_lag * (pp.film_grain.ar_coeff_lag + 1);
            if (pp.film_grain.num_y_points > 0) {
                for (int i = 0; i < numPosLuma && i < 24; ++i)
                    bw.writeBits(pp.film_grain.ar_coeffs_y[i], 8);
            }
            int numPosChroma = numPosLuma + (pp.film_grain.num_y_points > 0 ? 1 : 0);
            if (pp.film_grain.chroma_scaling_from_luma || pp.film_grain.num_cb_points > 0) {
                for (int i = 0; i < numPosChroma && i < 25; ++i)
                    bw.writeBits(pp.film_grain.ar_coeffs_cb[i], 8);
            }
            if (pp.film_grain.chroma_scaling_from_luma || pp.film_grain.num_cr_points > 0) {
                for (int i = 0; i < numPosChroma && i < 25; ++i)
                    bw.writeBits(pp.film_grain.ar_coeffs_cr[i], 8);
            }
            bw.writeBits(pp.film_grain.ar_coeff_shift_minus6 & 3u, 2);
            bw.writeBits(pp.film_grain.grain_scale_shift & 3u, 2);
            if (pp.film_grain.num_cb_points > 0) {
                bw.writeBits(pp.film_grain.cb_mult, 8);
                bw.writeBits(pp.film_grain.cb_luma_mult, 8);
                bw.writeBits(uint32_t(pp.film_grain.cb_offset) & 0x1FFu, 9);
            }
            if (pp.film_grain.num_cr_points > 0) {
                bw.writeBits(pp.film_grain.cr_mult, 8);
                bw.writeBits(pp.film_grain.cr_luma_mult, 8);
                bw.writeBits(uint32_t(pp.film_grain.cr_offset) & 0x1FFu, 9);
            }
            bw.writeBit(pp.film_grain.overlap_flag ? 1u : 0u);
            bw.writeBit(pp.film_grain.clip_to_restricted_range ? 1u : 0u);
        }
    }

    // byte_alignment() at end of frame_obu() / uncompressed_header()
    bw.byteAlign();

    // tile_group_obu() (§5.11.1): if num_tiles > 1, write tile_start_and_end_present_flag=0 + byte_alignment()
    size_t totalTiles = size_t(actualTileCols) * size_t(actualTileRows);
    if (totalTiles > 1) {
        bw.writeBit(0); // tile_start_and_end_present_flag = 0 (all tiles in one group)
        bw.byteAlign();
    }

    // Append tile_group_obu() payload
    if (tiles && tileCount > 0) {
        size_t n = std::min(tileCount, totalTiles);
        for (size_t i = 0; i < n; ++i) {
            uint32_t off = tiles[i].DataOffset;
            uint32_t sz  = tiles[i].DataSize;
            if (off >= bitstreamSize || sz == 0)
                continue;
            if (size_t(off) + size_t(sz) > bitstreamSize)
                sz = uint32_t(bitstreamSize - off);
            if (totalTiles > 1 && i + 1 < n)
                bw.appendU32LE(sz - 1u);
            bw.appendBytes(bitstream + off, sz);
        }
    } else {
        bw.appendBytes(bitstream, bitstreamSize);
    }

    bw.wrapObu(6 /* OBU_FRAME */, out);
    return true;
}

} // namespace lapis_va
