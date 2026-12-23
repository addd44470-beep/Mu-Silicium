#include "lapis_h264_annexb.h"

#include <algorithm>
#include <cstring>

namespace lapis_va {

namespace {

class H264BitWriter {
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

    void appendAnnexBNal(uint8_t nalHeader, std::vector<uint8_t>& out) const {
        // 4-byte Annex-B start code + NAL header
        out.push_back(0x00);
        out.push_back(0x00);
        out.push_back(0x00);
        out.push_back(0x01);
        out.push_back(nalHeader);

        // Emulation-prevention byte (0x03) escaping for RBSP payload
        uint32_t zeroCount = 0;
        for (uint8_t b : m_bytes) {
            if (zeroCount >= 2 && b <= 0x03) {
                out.push_back(0x03);
                zeroCount = 0;
            }
            out.push_back(b);
            if (b == 0x00)
                ++zeroCount;
            else
                zeroCount = 0;
        }
    }

private:
    std::vector<uint8_t> m_bytes;
    uint32_t m_bitPos = 0;
};

static bool IsFlatList(const uint8_t* list, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        if (list[i] != 16)
            return false;
    }
    return true;
}

static bool HasCustomScalingMatrix(const LapisDXVA_Qmatrix_H264* qm, bool include8x8) {
    if (!qm)
        return false;
    for (int i = 0; i < 6; ++i) {
        if (!IsFlatList(qm->bScalingLists4x4[i], 16))
            return true;
    }
    if (include8x8) {
        for (int i = 0; i < 2; ++i) {
            if (!IsFlatList(qm->bScalingLists8x8[i], 64))
                return true;
        }
    }
    return false;
}

static void WriteScalingList(H264BitWriter& bw, const uint8_t* list, size_t size) {
    int32_t lastScale = 8;
    int32_t nextScale = 8;
    for (size_t j = 0; j < size; ++j) {
        if (nextScale != 0) {
            int32_t target = (list[j] == 0) ? 16 : int32_t(list[j]);
            int32_t delta = target - lastScale;
            if (delta > 127) delta -= 256;
            if (delta < -128) delta += 256;
            bw.writeSE(delta);
            nextScale = (lastScale + delta + 256) % 256;
        }
        lastScale = (nextScale == 0) ? lastScale : nextScale;
    }
}

static uint8_t ChooseProfileIdc(const LapisDXVA_PicParams_H264& pp, const LapisDXVA_Qmatrix_H264* qm) {
    bool needsHigh = pp.transform_8x8_mode_flag
                  || pp.bit_depth_luma_minus8 != 0
                  || pp.bit_depth_chroma_minus8 != 0
                  || pp.chroma_format_idc != 1
                  || pp.second_chroma_qp_index_offset != pp.chroma_qp_index_offset
                  || HasCustomScalingMatrix(qm, pp.transform_8x8_mode_flag != 0);
    if (needsHigh)
        return 100; // High Profile

    bool needsMain = pp.entropy_coding_mode_flag
                  || pp.weighted_pred_flag
                  || pp.weighted_bipred_idc != 0
                  || pp.MbsConsecutiveFlag == 0
                  || pp.frame_mbs_only_flag == 0;
    if (needsMain)
        return 77;  // Main Profile

    return 66;      // Baseline Profile
}

static uint8_t ChooseLevelIdc(uint32_t mbWidth, uint32_t mbHeight) {
    uint32_t mbs = mbWidth * mbHeight;
    if (mbs <= 1620)  return 30;
    if (mbs <= 3600)  return 31; // 720p30
    if (mbs <= 8192)  return 41; // 1080p30/60
    if (mbs <= 8704)  return 42;
    if (mbs <= 22080) return 50;
    if (mbs <= 36864) return 51; // 4K
    return 52;
}

static size_t StartCodeLength(const uint8_t* data, size_t size) {
    if (size >= 4 && data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x00 && data[3] == 0x01)
        return 4;
    if (size >= 3 && data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x01)
        return 3;
    return 0;
}

} // namespace

void SynthesizeH264SpsPps(
    const LapisDXVA_PicParams_H264& pp,
    const LapisDXVA_Qmatrix_H264*   qm,
    uint32_t                        codedWidth,
    uint32_t                        codedHeight,
    std::vector<uint8_t>&           out)
{
    uint32_t mbWidth  = uint32_t(pp.wFrameWidthInMbsMinus1) + 1u;
    uint32_t mbHeight = uint32_t(pp.wFrameHeightInMbsMinus1) + 1u;
    uint8_t  profileIdc = ChooseProfileIdc(pp, qm);
    uint8_t  levelIdc   = ChooseLevelIdc(mbWidth, mbHeight);
    bool     hasHighExt = (profileIdc == 100 || profileIdc == 110 || profileIdc == 122 || profileIdc == 244);

    // ---- SPS (NAL type 7, nal_ref_idc = 3 -> 0x67) ----
    {
        H264BitWriter bw;
        bw.writeBits(profileIdc, 8);
        // constraint_set0..5_flag + reserved_zero_2bits
        uint8_t constraintFlags = 0;
        if (profileIdc == 66)
            constraintFlags = 0xC0; // constraint_set0 + constraint_set1 (Constrained Baseline)
        else if (profileIdc == 77)
            constraintFlags = 0x40; // constraint_set1
        bw.writeBits(constraintFlags, 8);
        bw.writeBits(levelIdc, 8);

        bw.writeUE(0); // seq_parameter_set_id = 0

        if (hasHighExt) {
            uint32_t chroma = (pp.chroma_format_idc <= 3) ? pp.chroma_format_idc : 1u;
            bw.writeUE(chroma);
            if (chroma == 3)
                bw.writeBit(pp.residual_colour_transform_flag ? 1u : 0u);
            bw.writeUE(pp.bit_depth_luma_minus8);
            bw.writeUE(pp.bit_depth_chroma_minus8);
            bw.writeBit(0); // qpprime_y_zero_transform_bypass_flag
            bw.writeBit(0); // seq_scaling_matrix_present_flag (emit custom lists in PPS)
        }

        bw.writeUE(pp.log2_max_frame_num_minus4 & 0x0Fu);
        uint32_t pocType = (pp.pic_order_cnt_type <= 2) ? pp.pic_order_cnt_type : 0u;
        bw.writeUE(pocType);
        if (pocType == 0) {
            bw.writeUE(pp.log2_max_pic_order_cnt_lsb_minus4 & 0x0Fu);
        } else if (pocType == 1) {
            bw.writeBit(pp.delta_pic_order_always_zero_flag ? 1u : 0u);
            bw.writeSE(0); // offset_for_non_ref_pic
            bw.writeSE(0); // offset_for_top_to_bottom_field
            bw.writeUE(0); // num_ref_frames_in_pic_order_cnt_cycle
        }

        bw.writeUE(std::max<uint32_t>(1u, pp.num_ref_frames));
        bw.writeBit(0); // gaps_in_frame_num_value_allowed_flag

        bw.writeUE(pp.wFrameWidthInMbsMinus1);
        uint32_t frameMbsOnly = pp.frame_mbs_only_flag ? 1u : 0u;
        uint32_t heightInMapUnitsMinus1 = frameMbsOnly
            ? uint32_t(pp.wFrameHeightInMbsMinus1)
            : ((mbHeight / 2u) > 0 ? (mbHeight / 2u - 1u) : 0u);
        bw.writeUE(heightInMapUnitsMinus1);
        bw.writeBit(frameMbsOnly);
        if (!frameMbsOnly)
            bw.writeBit(pp.MbaffFrameFlag ? 1u : 0u);

        bw.writeBit(pp.direct_8x8_inference_flag ? 1u : 0u);

        // Frame cropping for non-multiple-of-16 dimensions (e.g., 1080p -> 1088 -> crop_bottom=4)
        uint32_t mbPxW = mbWidth * 16u;
        uint32_t mbPxH = mbHeight * 16u;
        uint32_t cropRightPx  = (codedWidth > 0 && codedWidth < mbPxW) ? (mbPxW - codedWidth) : 0u;
        uint32_t cropBottomPx = (codedHeight > 0 && codedHeight < mbPxH) ? (mbPxH - codedHeight) : 0u;
        uint32_t subWidthC  = (pp.chroma_format_idc == 1 || pp.chroma_format_idc == 2) ? 2u : 1u;
        uint32_t subHeightC = (pp.chroma_format_idc == 1) ? 2u : 1u;
        uint32_t cropUnitX  = (pp.chroma_format_idc == 0) ? 1u : subWidthC;
        uint32_t cropUnitY  = ((pp.chroma_format_idc == 0) ? 1u : subHeightC) * (2u - frameMbsOnly);

        if ((cropRightPx >= cropUnitX) || (cropBottomPx >= cropUnitY)) {
            bw.writeBit(1); // frame_cropping_flag
            bw.writeUE(0);  // frame_crop_left_offset
            bw.writeUE(cropRightPx / cropUnitX);
            bw.writeUE(0);  // frame_crop_top_offset
            bw.writeUE(cropBottomPx / cropUnitY);
        } else {
            bw.writeBit(0);
        }

        bw.writeBit(0); // vui_parameters_present_flag
        bw.writeTrailingBits();
        bw.appendAnnexBNal(0x67, out);
    }

    // ---- PPS (NAL type 8, nal_ref_idc = 3 -> 0x68) ----
    {
        H264BitWriter bw;
        bw.writeUE(0); // pic_parameter_set_id
        bw.writeUE(0); // seq_parameter_set_id
        bw.writeBit(pp.entropy_coding_mode_flag ? 1u : 0u);
        bw.writeBit(pp.pic_order_present_flag ? 1u : 0u);
        bw.writeUE(0); // num_slice_groups_minus1 = 0
        bw.writeUE(pp.num_ref_idx_l0_active_minus1 & 0x1Fu);
        bw.writeUE(pp.num_ref_idx_l1_active_minus1 & 0x1Fu);
        bw.writeBit(pp.weighted_pred_flag ? 1u : 0u);
        bw.writeBits(pp.weighted_bipred_idc & 0x03u, 2);
        bw.writeSE(pp.pic_init_qp_minus26);
        bw.writeSE(pp.pic_init_qs_minus26);
        bw.writeSE(pp.chroma_qp_index_offset);
        bw.writeBit(pp.deblocking_filter_control_present_flag ? 1u : 0u);
        bw.writeBit(pp.constrained_intra_pred_flag ? 1u : 0u);
        bw.writeBit(pp.redundant_pic_cnt_present_flag ? 1u : 0u);

        bool emitScaling = hasHighExt && HasCustomScalingMatrix(qm, pp.transform_8x8_mode_flag != 0);
        bool emitHighPps = hasHighExt || pp.transform_8x8_mode_flag || emitScaling
                        || (pp.second_chroma_qp_index_offset != pp.chroma_qp_index_offset);
        if (emitHighPps) {
            bw.writeBit(pp.transform_8x8_mode_flag ? 1u : 0u);
            bw.writeBit(emitScaling ? 1u : 0u);
            if (emitScaling) {
                uint32_t listCount = 6u + (pp.transform_8x8_mode_flag ? 2u : 0u);
                for (uint32_t i = 0; i < listCount; ++i) {
                    bw.writeBit(1); // pic_scaling_list_present_flag[i]
                    if (i < 6)
                        WriteScalingList(bw, qm->bScalingLists4x4[i], 16);
                    else
                        WriteScalingList(bw, qm->bScalingLists8x8[i - 6], 64);
                }
            }
            bw.writeSE(pp.second_chroma_qp_index_offset);
        }

        bw.writeTrailingBits();
        bw.appendAnnexBNal(0x68, out);
    }
}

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
    std::vector<uint8_t>&               out)
{
    out.clear();
    if (!slices || sliceCount == 0 || !bitstream || bitstreamSize == 0)
        return false;

    out.reserve(bitstreamSize + sliceCount * 4 + 128);

    if (emitSpsPps)
        SynthesizeH264SpsPps(pp, qm, codedWidth, codedHeight, out);

    size_t emitted = 0;
    for (size_t i = 0; i < sliceCount; ++i) {
        size_t off = slices[i].BSNALunitDataLocation;
        size_t len = slices[i].SliceBytesInBuffer;
        if (off >= bitstreamSize || len == 0)
            continue;
        if (off + len > bitstreamSize)
            len = bitstreamSize - off;

        const uint8_t* p = bitstream + off;
        size_t sc = StartCodeLength(p, len);
        if (sc == 0) {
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
