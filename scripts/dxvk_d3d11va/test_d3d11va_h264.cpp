// Standalone ARM64 D3D11VA H.264 / HEVC + VideoProcessorBlt verification harness.
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "lapis_h264_annexb.h"
#include "lapis_hevc_annexb.h"

using Microsoft::WRL::ComPtr;

// {1B81BE68-A0C7-11D3-B984-00C04F2E73C5} = H264_VLD_NOFGT
static const GUID kH264VldNoFgt = {
    0x1b81be68, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 }
};
// {5B11D51B-2F4C-4452-BCC3-09F2A1160CC0} = HEVC_VLD_MAIN
static const GUID kHevcVldMain = {
    0x5b11d51b, 0x2f4c, 0x4452, { 0xbc, 0xc3, 0x09, 0xf2, 0xa1, 0x16, 0x0c, 0xc0 }
};

struct NalUnit {
    uint8_t type = 0;
    std::vector<uint8_t> data; // raw NAL bytes without start code
};

static std::vector<uint8_t> ReadFileBytes(const char* path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return {};
    std::streamsize sz = ifs.tellg();
    if (sz <= 0) return {};
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

static size_t FindStartCode(const std::vector<uint8_t>& buf, size_t from, size_t& scLen) {
    size_t n = buf.size();
    for (size_t i = from; i + 3 < n; ++i) {
        if (buf[i] == 0 && buf[i + 1] == 0) {
            if (buf[i + 2] == 1) { scLen = 3; return i; }
            if (i + 3 < n && buf[i + 2] == 0 && buf[i + 3] == 1) { scLen = 4; return i; }
        }
    }
    scLen = 0;
    return n;
}

static std::vector<NalUnit> SplitAnnexB(const std::vector<uint8_t>& buf, bool isHevc) {
    std::vector<NalUnit> out;
    size_t scLen = 0;
    size_t pos = FindStartCode(buf, 0, scLen);
    while (pos < buf.size()) {
        size_t nalStart = pos + scLen;
        size_t nextScLen = 0;
        size_t nextPos = FindStartCode(buf, nalStart, nextScLen);
        if (nextPos > nalStart) {
            NalUnit nu;
            nu.type = isHevc
                ? uint8_t((buf[nalStart] >> 1) & 0x3Fu)
                : uint8_t(buf[nalStart] & 0x1Fu);
            nu.data.assign(buf.begin() + ptrdiff_t(nalStart), buf.begin() + ptrdiff_t(nextPos));
            out.push_back(std::move(nu));
        }
        pos = nextPos;
        scLen = nextScLen;
    }
    return out;
}

static std::vector<uint8_t> RemoveEmulationPrevention(const uint8_t* p, size_t n) {
    std::vector<uint8_t> rbsp;
    rbsp.reserve(n);
    int zeros = 0;
    for (size_t i = 0; i < n; ++i) {
        uint8_t b = p[i];
        if (zeros >= 2 && b == 0x03) { zeros = 0; continue; }
        rbsp.push_back(b);
        zeros = (b == 0x00) ? (zeros + 1) : 0;
    }
    return rbsp;
}

class BitReader {
public:
    BitReader(const uint8_t* data, size_t size) : m_data(data), m_size(size) {}
    uint32_t readBit() {
        if (m_bytePos >= m_size) return 0;
        uint32_t bit = (m_data[m_bytePos] >> (7u - m_bitPos)) & 1u;
        if (++m_bitPos == 8) { m_bitPos = 0; ++m_bytePos; }
        return bit;
    }
    uint32_t readBits(uint32_t count) {
        uint32_t v = 0;
        for (uint32_t i = 0; i < count; ++i) v = (v << 1u) | readBit();
        return v;
    }
    uint32_t readUE() {
        uint32_t zeros = 0;
        while (readBit() == 0 && zeros < 31) ++zeros;
        return zeros ? (((1u << zeros) - 1u) + readBits(zeros)) : 0u;
    }
    int32_t readSE() {
        uint32_t code = readUE();
        return (code & 1u) ? int32_t((code + 1u) / 2u) : -int32_t(code / 2u);
    }
    void skipBits(uint32_t count) {
        for (uint32_t i = 0; i < count; ++i) readBit();
    }
private:
    const uint8_t* m_data;
    size_t m_size;
    size_t m_bytePos = 0;
    uint32_t m_bitPos = 0;
};

static bool ParseH264Sps(const std::vector<uint8_t>& nal, lapis_va::LapisDXVA_PicParams_H264& pp,
                         uint32_t& outW, uint32_t& outH) {
    if (nal.size() < 4) return false;
    auto rbsp = RemoveEmulationPrevention(nal.data() + 1, nal.size() - 1);
    BitReader br(rbsp.data(), rbsp.size());

    uint32_t profileIdc = br.readBits(8);
    br.readBits(8); br.readBits(8); br.readUE();
    pp.chroma_format_idc = 1;
    if (profileIdc == 100 || profileIdc == 110 || profileIdc == 122 || profileIdc == 244 || profileIdc == 44) {
        pp.chroma_format_idc = uint16_t(br.readUE() & 3u);
        if (pp.chroma_format_idc == 3) pp.residual_colour_transform_flag = uint16_t(br.readBit());
        pp.bit_depth_luma_minus8 = uint8_t(br.readUE());
        pp.bit_depth_chroma_minus8 = uint8_t(br.readUE());
        br.readBit();
        if (br.readBit()) {
            int count = (pp.chroma_format_idc != 3) ? 8 : 12;
            for (int i = 0; i < count; ++i) {
                if (br.readBit()) {
                    int sz = (i < 6) ? 16 : 64, last = 8, next = 8;
                    for (int j = 0; j < sz; ++j) {
                        if (next != 0) next = (last + br.readSE() + 256) % 256;
                        last = (next == 0) ? last : next;
                    }
                }
            }
        }
    }
    pp.log2_max_frame_num_minus4 = uint8_t(br.readUE());
    pp.pic_order_cnt_type = uint8_t(br.readUE());
    if (pp.pic_order_cnt_type == 0) pp.log2_max_pic_order_cnt_lsb_minus4 = uint8_t(br.readUE());
    else if (pp.pic_order_cnt_type == 1) {
        pp.delta_pic_order_always_zero_flag = uint8_t(br.readBit());
        br.readSE(); br.readSE();
        uint32_t n = br.readUE();
        for (uint32_t i = 0; i < n; ++i) br.readSE();
    }
    pp.num_ref_frames = uint8_t(br.readUE());
    br.readBit();
    uint32_t wMbsMinus1 = br.readUE();
    uint32_t hMapMinus1 = br.readUE();
    uint32_t frameMbsOnly = br.readBit();
    pp.frame_mbs_only_flag = uint16_t(frameMbsOnly);
    pp.MbsConsecutiveFlag = 1;
    pp.wFrameWidthInMbsMinus1 = uint16_t(wMbsMinus1);
    pp.wFrameHeightInMbsMinus1 = uint16_t(frameMbsOnly ? hMapMinus1 : ((hMapMinus1 + 1u) * 2u - 1u));
    if (!frameMbsOnly) pp.MbaffFrameFlag = uint16_t(br.readBit());
    pp.direct_8x8_inference_flag = uint8_t(br.readBit());
    uint32_t cropL = 0, cropR = 0, cropT = 0, cropB = 0;
    if (br.readBit()) { cropL = br.readUE(); cropR = br.readUE(); cropT = br.readUE(); cropB = br.readUE(); }
    outW = (pp.wFrameWidthInMbsMinus1 + 1u) * 16u - (cropL + cropR) * 2u;
    outH = (pp.wFrameHeightInMbsMinus1 + 1u) * 16u - (cropT + cropB) * 2u * (2u - frameMbsOnly);
    return true;
}

static bool ParseH264Pps(const std::vector<uint8_t>& nal, lapis_va::LapisDXVA_PicParams_H264& pp) {
    if (nal.size() < 2) return false;
    auto rbsp = RemoveEmulationPrevention(nal.data() + 1, nal.size() - 1);
    BitReader br(rbsp.data(), rbsp.size());
    br.readUE(); br.readUE();
    pp.entropy_coding_mode_flag = uint8_t(br.readBit());
    pp.pic_order_present_flag = uint8_t(br.readBit());
    pp.num_slice_groups_minus1 = uint8_t(br.readUE());
    pp.num_ref_idx_l0_active_minus1 = uint8_t(br.readUE());
    pp.num_ref_idx_l1_active_minus1 = uint8_t(br.readUE());
    pp.weighted_pred_flag = uint16_t(br.readBit());
    pp.weighted_bipred_idc = uint16_t(br.readBits(2));
    pp.pic_init_qp_minus26 = int8_t(br.readSE());
    pp.pic_init_qs_minus26 = int8_t(br.readSE());
    pp.chroma_qp_index_offset = int8_t(br.readSE());
    pp.second_chroma_qp_index_offset = pp.chroma_qp_index_offset;
    pp.deblocking_filter_control_present_flag = uint8_t(br.readBit());
    pp.constrained_intra_pred_flag = uint16_t(br.readBit());
    pp.redundant_pic_cnt_present_flag = uint8_t(br.readBit());
    return true;
}

static bool ParseHevcSps(const std::vector<uint8_t>& nal, lapis_va::LapisDXVA_PicParams_HEVC& pp,
                         uint32_t& outW, uint32_t& outH) {
    if (nal.size() < 16) return false;
    auto rbsp = RemoveEmulationPrevention(nal.data() + 2, nal.size() - 2);
    BitReader br(rbsp.data(), rbsp.size());

    br.readBits(4); // vps_id
    uint32_t maxSubLayersMinus1 = br.readBits(3);
    br.readBit();   // temporal_id_nesting
    // profile_tier_level(1, maxSubLayersMinus1)
    br.skipBits(96);
    std::vector<uint32_t> subProf(maxSubLayersMinus1), subLvl(maxSubLayersMinus1);
    for (uint32_t i = 0; i < maxSubLayersMinus1; ++i) { subProf[i] = br.readBit(); subLvl[i] = br.readBit(); }
    if (maxSubLayersMinus1 > 0) for (uint32_t i = maxSubLayersMinus1; i < 8; ++i) br.readBits(2);
    for (uint32_t i = 0; i < maxSubLayersMinus1; ++i) { if (subProf[i]) br.skipBits(88); if (subLvl[i]) br.skipBits(8); }

    br.readUE(); // sps_id
    pp.chroma_format_idc = uint16_t(br.readUE() & 3u);
    if (pp.chroma_format_idc == 3) pp.separate_colour_plane_flag = uint16_t(br.readBit());
    uint32_t picW = br.readUE();
    uint32_t picH = br.readUE();
    uint32_t cL = 0, cR = 0, cT = 0, cB = 0;
    if (br.readBit()) { cL = br.readUE(); cR = br.readUE(); cT = br.readUE(); cB = br.readUE(); }
    pp.bit_depth_luma_minus8 = uint16_t(br.readUE() & 7u);
    pp.bit_depth_chroma_minus8 = uint16_t(br.readUE() & 7u);
    pp.log2_max_pic_order_cnt_lsb_minus4 = uint16_t(br.readUE() & 0xFu);
    uint32_t subOrd = br.readBit();
    for (uint32_t i = subOrd ? 0 : maxSubLayersMinus1; i <= maxSubLayersMinus1; ++i) {
        pp.sps_max_dec_pic_buffering_minus1 = uint8_t(br.readUE());
        br.readUE(); // max_num_reorder_pics
        br.readUE(); // max_latency_increase_plus1
    }
    pp.log2_min_luma_coding_block_size_minus3 = uint8_t(br.readUE());
    pp.log2_diff_max_min_luma_coding_block_size = uint8_t(br.readUE());
    pp.log2_min_transform_block_size_minus2 = uint8_t(br.readUE());
    pp.log2_diff_max_min_transform_block_size = uint8_t(br.readUE());
    pp.max_transform_hierarchy_depth_inter = uint8_t(br.readUE());
    pp.max_transform_hierarchy_depth_intra = uint8_t(br.readUE());
    pp.scaling_list_enabled_flag = br.readBit();
    if (pp.scaling_list_enabled_flag && br.readBit()) return false; // unsupported custom scaling list in test parser
    pp.amp_enabled_flag = br.readBit();
    pp.sample_adaptive_offset_enabled_flag = br.readBit();
    pp.pcm_enabled_flag = br.readBit();
    if (pp.pcm_enabled_flag) {
        pp.pcm_sample_bit_depth_luma_minus1 = br.readBits(4);
        pp.pcm_sample_bit_depth_chroma_minus1 = br.readBits(4);
        pp.log2_min_pcm_luma_coding_block_size_minus3 = br.readUE();
        pp.log2_diff_max_min_pcm_luma_coding_block_size = br.readUE();
        pp.pcm_loop_filter_disabled_flag = br.readBit();
    }
    uint32_t numStRps = br.readUE();
    pp.num_short_term_ref_pic_sets = uint8_t(numStRps);
    // Note: if numStRps > 0, test parser uses raw SPS/PPS bytes when needed;
    // still record PicWidth/Height cleanly.
    uint32_t minCbSize = 1u << (pp.log2_min_luma_coding_block_size_minus3 + 3u);
    pp.PicWidthInMinCbsY  = uint16_t(picW / minCbSize);
    pp.PicHeightInMinCbsY = uint16_t(picH / minCbSize);
    pp.NoPicReorderingFlag = 1;
    outW = picW - (cL + cR) * 2u;
    outH = picH - (cT + cB) * 2u;
    return true;
}

static bool ParseHevcPps(const std::vector<uint8_t>& nal, lapis_va::LapisDXVA_PicParams_HEVC& pp) {
    if (nal.size() < 4) return false;
    auto rbsp = RemoveEmulationPrevention(nal.data() + 2, nal.size() - 2);
    BitReader br(rbsp.data(), rbsp.size());
    br.readUE(); br.readUE();
    pp.dependent_slice_segments_enabled_flag = br.readBit();
    pp.output_flag_present_flag = br.readBit();
    pp.num_extra_slice_header_bits = br.readBits(3);
    pp.sign_data_hiding_enabled_flag = br.readBit();
    pp.cabac_init_present_flag = br.readBit();
    pp.num_ref_idx_l0_default_active_minus1 = uint8_t(br.readUE());
    pp.num_ref_idx_l1_default_active_minus1 = uint8_t(br.readUE());
    pp.init_qp_minus26 = int8_t(br.readSE());
    pp.constrained_intra_pred_flag = br.readBit();
    pp.transform_skip_enabled_flag = br.readBit();
    pp.cu_qp_delta_enabled_flag = br.readBit();
    if (pp.cu_qp_delta_enabled_flag) pp.diff_cu_qp_delta_depth = uint8_t(br.readUE());
    pp.pps_cb_qp_offset = int8_t(br.readSE());
    pp.pps_cr_qp_offset = int8_t(br.readSE());
    pp.pps_slice_chroma_qp_offsets_present_flag = br.readBit();
    pp.weighted_pred_flag = br.readBit();
    pp.weighted_bipred_flag = br.readBit();
    pp.transquant_bypass_enabled_flag = br.readBit();
    pp.tiles_enabled_flag = br.readBit();
    pp.entropy_coding_sync_enabled_flag = br.readBit();
    if (pp.tiles_enabled_flag) {
        pp.num_tile_columns_minus1 = uint8_t(br.readUE());
        pp.num_tile_rows_minus1 = uint8_t(br.readUE());
        pp.uniform_spacing_flag = br.readBit();
        if (!pp.uniform_spacing_flag) {
            for (uint32_t i = 0; i < pp.num_tile_columns_minus1 && i < 19; ++i) pp.column_width_minus1[i] = uint16_t(br.readUE());
            for (uint32_t i = 0; i < pp.num_tile_rows_minus1 && i < 21; ++i) pp.row_height_minus1[i] = uint16_t(br.readUE());
        }
        pp.loop_filter_across_tiles_enabled_flag = br.readBit();
    }
    pp.pps_loop_filter_across_slices_enabled_flag = br.readBit();
    if (br.readBit()) {
        pp.deblocking_filter_override_enabled_flag = br.readBit();
        pp.pps_deblocking_filter_disabled_flag = br.readBit();
        if (!pp.pps_deblocking_filter_disabled_flag) {
            pp.pps_beta_offset_div2 = int8_t(br.readSE());
            pp.pps_tc_offset_div2 = int8_t(br.readSE());
        }
    }
    if (br.readBit()) return false; // pps scaling list not handled
    pp.lists_modification_present_flag = br.readBit();
    pp.log2_parallel_merge_level_minus2 = uint8_t(br.readUE());
    pp.slice_segment_header_extension_present_flag = br.readBit();
    return true;
}

static uint64_t Fnv1a(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) { h ^= data[i]; h *= 1099511628211ULL; }
    return h;
}

int main(int argc, char** argv) {
    const char* path = (argc >= 2) ? argv[1] : "test_720p.h264";
    int maxFrames = (argc >= 3) ? std::atoi(argv[2]) : 30;
    bool isHevc = false;
    bool doVpBlit = false;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--hevc") == 0) isHevc = true;
        if (std::strcmp(argv[i], "--vp-blit") == 0) doVpBlit = true;
    }

    char exePath[MAX_PATH] = { };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    if (char* slash = std::strrchr(exePath, '\\')) { *slash = '\0'; SetDllDirectoryA(exePath); }

    HMODULE hD3D11 = LoadLibraryA("d3d11.dll");
    if (!hD3D11) { std::printf("ERROR: LoadLibrary(d3d11.dll) err=%lu\n", GetLastError()); return 1; }
    char loadedPath[MAX_PATH] = { };
    GetModuleFileNameA(hD3D11, loadedPath, MAX_PATH);
    std::printf("Loaded d3d11.dll from: %s (mode=%s vpBlit=%d)\n", loadedPath, isHevc ? "HEVC" : "H264", int(doVpBlit));

    auto pD3D11CreateDevice = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(GetProcAddress(hD3D11, "D3D11CreateDevice"));
    if (!pD3D11CreateDevice) return 2;

    auto rawBytes = ReadFileBytes(path);
    if (rawBytes.empty()) { std::printf("ERROR: Failed to read %s\n", path); return 3; }
    auto nals = SplitAnnexB(rawBytes, isHevc);
    std::printf("Parsed %zu NAL units from %s (%zu bytes)\n", nals.size(), path, rawBytes.size());

    lapis_va::LapisDXVA_PicParams_H264 pp264 = { };
    lapis_va::LapisDXVA_PicParams_HEVC pp265 = { };
    pp264.ContinuationFlag = 1;
    uint32_t width = 0, height = 0;
    std::vector<const NalUnit*> sliceNals;
    std::vector<uint8_t> rawParamSets; // For HEVC streams with ST-RPS in SPS

    for (const auto& nu : nals) {
        if (!isHevc) {
            if (nu.type == 7) ParseH264Sps(nu.data, pp264, width, height);
            else if (nu.type == 8) ParseH264Pps(nu.data, pp264);
            else if (nu.type == 1 || nu.type == 5) sliceNals.push_back(&nu);
        } else {
            if (nu.type == 32 || nu.type == 33 || nu.type == 34) {
                rawParamSets.push_back(0); rawParamSets.push_back(0); rawParamSets.push_back(0); rawParamSets.push_back(1);
                rawParamSets.insert(rawParamSets.end(), nu.data.begin(), nu.data.end());
                if (nu.type == 33) ParseHevcSps(nu.data, pp265, width, height);
                else if (nu.type == 34) ParseHevcPps(nu.data, pp265);
            } else if (nu.type <= 21) {
                sliceNals.push_back(&nu);
            }
        }
    }
    if (width == 0 || height == 0 || sliceNals.empty()) {
        std::printf("ERROR: Missing param sets/slices (w=%u h=%u slices=%zu)\n", width, height, sliceNals.size());
        return 4;
    }
    std::printf("Stream: %ux%u, %zu VCL slices\n", width, height, sliceNals.size());

    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = pD3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx);
    if (FAILED(hr)) { std::printf("ERROR: D3D11CreateDevice hr=0x%08lX\n", (unsigned long)hr); return 5; }

    ComPtr<ID3D11VideoDevice> vdev;
    ComPtr<ID3D11VideoContext> vctx;
    if (FAILED(dev.As(&vdev)) || FAILED(ctx.As(&vctx))) return 6;

    const GUID& profile = isHevc ? kHevcVldMain : kH264VldNoFgt;
    UINT profCount = vdev->GetVideoDecoderProfileCount();
    std::printf("GetVideoDecoderProfileCount = %u\n", profCount);
    BOOL supported = FALSE;
    vdev->CheckVideoDecoderFormat(&profile, DXGI_FORMAT_NV12, &supported);
    std::printf("CheckVideoDecoderFormat(%s, NV12) supported=%d\n", isHevc ? "HEVC" : "H264", int(supported));
    if (!supported) return 9;

    D3D11_VIDEO_DECODER_DESC vdesc = { profile, width, height, DXGI_FORMAT_NV12 };
    UINT cfgCount = 0;
    vdev->GetVideoDecoderConfigCount(&vdesc, &cfgCount);
    D3D11_VIDEO_DECODER_CONFIG vcfg = { };
    hr = vdev->GetVideoDecoderConfig(&vdesc, 0, &vcfg);
    if (FAILED(hr) || cfgCount == 0) return 10;
    std::printf("ConfigBitstreamRaw=%u\n", vcfg.ConfigBitstreamRaw);

    ComPtr<ID3D11VideoDecoder> decoder;
    hr = vdev->CreateVideoDecoder(&vdesc, &vcfg, &decoder);
    if (FAILED(hr)) { std::printf("ERROR: CreateVideoDecoder hr=0x%08lX\n", (unsigned long)hr); return 12; }

    const UINT arraySize = 4;
    D3D11_TEXTURE2D_DESC td = { };
    td.Width = width; td.Height = height; td.MipLevels = 1; td.ArraySize = arraySize;
    td.Format = DXGI_FORMAT_NV12; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_DECODER | (doVpBlit ? D3D11_BIND_SHADER_RESOURCE : 0);
    ComPtr<ID3D11Texture2D> decTex;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &decTex))) { std::printf("ERROR: CreateTexture2D(decTex)\n"); return 13; }

    D3D11_TEXTURE2D_DESC sd = td;
    sd.ArraySize = 1; sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(dev->CreateTexture2D(&sd, nullptr, &staging))) return 14;

    std::vector<ComPtr<ID3D11VideoDecoderOutputView>> views(arraySize);
    for (UINT i = 0; i < arraySize; ++i) {
        D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC vd = { };
        vd.DecodeProfile = profile;
        vd.ViewDimension = D3D11_VDOV_DIMENSION_TEXTURE2D;
        vd.Texture2D.ArraySlice = i;
        if (FAILED(vdev->CreateVideoDecoderOutputView(decTex.Get(), &vd, &views[i]))) return 15;
    }

    // Optional VideoProcessor NV12 -> BGRA GPU blit setup
    ComPtr<ID3D11VideoProcessorEnumerator> vpEnum;
    ComPtr<ID3D11VideoProcessor> vp;
    ComPtr<ID3D11Texture2D> bgraTex, bgraStaging;
    ComPtr<ID3D11VideoProcessorOutputView> vpOut;
    std::vector<ComPtr<ID3D11VideoProcessorInputView>> vpIns(arraySize);
    if (doVpBlit) {
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd = { };
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputWidth = width; cd.InputHeight = height;
        cd.OutputWidth = width; cd.OutputHeight = height;
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        if (FAILED(vdev->CreateVideoProcessorEnumerator(&cd, &vpEnum))
         || FAILED(vdev->CreateVideoProcessor(vpEnum.Get(), 0, &vp))) {
            std::printf("ERROR: CreateVideoProcessor failed\n"); return 30;
        }
        D3D11_TEXTURE2D_DESC bd = { };
        bd.Width = width; bd.Height = height; bd.MipLevels = 1; bd.ArraySize = 1;
        bd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; bd.SampleDesc.Count = 1;
        bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(dev->CreateTexture2D(&bd, nullptr, &bgraTex))) return 31;
        bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateTexture2D(&bd, nullptr, &bgraStaging))) return 32;
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd = { };
        ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        if (FAILED(vdev->CreateVideoProcessorOutputView(bgraTex.Get(), vpEnum.Get(), &ovd, &vpOut))) return 33;
        for (UINT i = 0; i < arraySize; ++i) {
            D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd = { };
            ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
            ivd.Texture2D.ArraySlice = i;
            if (FAILED(vdev->CreateVideoProcessorInputView(decTex.Get(), vpEnum.Get(), &ivd, &vpIns[i]))) return 34;
        }
        std::printf("VideoProcessor NV12->BGRA initialized OK\n");
    }

    int count = int(sliceNals.size());
    if (maxFrames > 0 && count > maxFrames) count = maxFrames;
    int nonZeroFrames = 0, nonZeroBgra = 0;

    for (int i = 0; i < count; ++i) {
        const NalUnit* nu = sliceNals[i];
        UINT sliceIdx = UINT(i) % arraySize;
        if (FAILED(vctx->DecoderBeginFrame(decoder.Get(), views[sliceIdx].Get(), 0, nullptr))) return 16;

        UINT sz = 0; void* ptr = nullptr;
        UINT ppSize = isHevc ? UINT(sizeof(pp265)) : UINT(sizeof(pp264));
        if (FAILED(vctx->GetDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, &sz, &ptr)) || sz < ppSize) return 17;
        if (isHevc) {
            pp265.CurrPic.Index7Bits = uint8_t(sliceIdx);
            pp265.IdrPicFlag = (nu->type == 19 || nu->type == 20) ? 1u : 0u;
            pp265.IrapPicFlag = (nu->type >= 16 && nu->type <= 21) ? 1u : 0u;
            pp265.IntraPicFlag = pp265.IrapPicFlag;
            pp265.StatusReportFeedbackNumber = UINT(i + 1);
            std::memcpy(ptr, &pp265, sizeof(pp265));
        } else {
            pp264.CurrPic.Index7Bits = uint8_t(sliceIdx);
            pp264.IntraPicFlag = (nu->type == 5) ? 1u : 0u;
            pp264.StatusReportFeedbackNumber = UINT(i + 1);
            std::memcpy(ptr, &pp264, sizeof(pp264));
        }
        vctx->ReleaseDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS);

        if (FAILED(vctx->GetDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, &sz, &ptr))) return 18;
        uint8_t* bs = static_cast<uint8_t*>(ptr);
        UINT bsBytes = 0;
        if (isHevc && i == 0 && !rawParamSets.empty()) {
            std::memcpy(bs, rawParamSets.data(), rawParamSets.size());
            bsBytes += UINT(rawParamSets.size());
        }
        bs[bsBytes++] = 0x00; bs[bsBytes++] = 0x00; bs[bsBytes++] = 0x01;
        std::memcpy(bs + bsBytes, nu->data.data(), nu->data.size());
        bsBytes += UINT(nu->data.size());
        vctx->ReleaseDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_BITSTREAM);

        lapis_va::LapisDXVA_Slice_H264_Short sc = { 0, bsBytes, 0 };
        if (FAILED(vctx->GetDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, &sz, &ptr)) || sz < sizeof(sc)) return 19;
        std::memcpy(ptr, &sc, sizeof(sc));
        vctx->ReleaseDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL);

        D3D11_VIDEO_DECODER_BUFFER_DESC descs[3] = { };
        descs[0].BufferType = D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS; descs[0].DataSize = ppSize;
        descs[1].BufferType = D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL;      descs[1].DataSize = sizeof(sc);
        descs[2].BufferType = D3D11_VIDEO_DECODER_BUFFER_BITSTREAM;          descs[2].DataSize = bsBytes;

        if (FAILED(vctx->SubmitDecoderBuffers(decoder.Get(), 3, descs))) return 20;
        if (FAILED(vctx->DecoderEndFrame(decoder.Get()))) return 21;

        ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, decTex.Get(), sliceIdx, nullptr);
        D3D11_MAPPED_SUBRESOURCE mapped = { };
        size_t nzY = 0, nzUv = 0;
        uint64_t hashY = 14695981039346656037ULL, hashUv = 14695981039346656037ULL;
        if (SUCCEEDED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            const uint8_t* pY = static_cast<const uint8_t*>(mapped.pData);
            const uint8_t* pUv = pY + size_t(mapped.RowPitch) * height;
            for (UINT r = 0; r < height; ++r) {
                const uint8_t* row = pY + size_t(r) * mapped.RowPitch;
                for (UINT x = 0; x < width; ++x) if (row[x]) ++nzY;
                if (r == 0 || r == height / 2 || r == height - 1) { hashY ^= Fnv1a(row, width) + uint64_t(r) * 0x9e3779b97f4a7c15ULL; hashY *= 1099511628211ULL; }
            }
            for (UINT r = 0; r < height / 2; ++r) {
                const uint8_t* row = pUv + size_t(r) * mapped.RowPitch;
                for (UINT x = 0; x < width; ++x) if (row[x]) ++nzUv;
                if (r == 0 || r == height / 4 || r == height / 2 - 1) { hashUv ^= Fnv1a(row, width) + uint64_t(r) * 0x9e3779b97f4a7c15ULL; hashUv *= 1099511628211ULL; }
            }
            if (nzY > 0 && nzUv > 0) ++nonZeroFrames;
            ctx->Unmap(staging.Get(), 0);
        }

        size_t nzBgra = 0;
        uint64_t hashBgra = 0;
        if (doVpBlit) {
            D3D11_VIDEO_PROCESSOR_STREAM st = { };
            st.Enable = TRUE;
            st.pInputSurface = vpIns[sliceIdx].Get();
            HRESULT bhr = vctx->VideoProcessorBlt(vp.Get(), vpOut.Get(), UINT(i), 1, &st);
            if (SUCCEEDED(bhr)) {
                ctx->CopyResource(bgraStaging.Get(), bgraTex.Get());
                D3D11_MAPPED_SUBRESOURCE bm = { };
                if (SUCCEEDED(ctx->Map(bgraStaging.Get(), 0, D3D11_MAP_READ, 0, &bm))) {
                    const uint8_t* pB = static_cast<const uint8_t*>(bm.pData);
                    hashBgra = Fnv1a(pB + size_t(height / 2) * bm.RowPitch, width * 4);
                    for (UINT r = 0; r < height; r += 8) {
                        const uint32_t* row = reinterpret_cast<const uint32_t*>(pB + size_t(r) * bm.RowPitch);
                        for (UINT x = 0; x < width; x += 8) if (row[x] & 0x00FFFFFFu) ++nzBgra;
                    }
                    if (nzBgra > 0) ++nonZeroBgra;
                    ctx->Unmap(bgraStaging.Get(), 0);
                }
            } else if (i == 0) {
                std::printf("WARN: VideoProcessorBlt hr=0x%08lX\n", (unsigned long)bhr);
            }
        }

        if (i < 4 || i == count - 1) {
            std::printf("Frame %02d (type=%u slice=%u): nzY=%zu nzUv=%zu hashY=0x%016llx hashUv=0x%016llx",
                i, nu->type, sliceIdx, nzY, nzUv, (unsigned long long)hashY, (unsigned long long)hashUv);
            if (doVpBlit)
                std::printf(" | BGRA sampleNZ=%zu hash=0x%016llx", nzBgra, (unsigned long long)hashBgra);
            std::printf("\n");
        }
    }

    std::printf("DONE: mode=%s submitted=%d nonZeroFrames=%d", isHevc ? "HEVC" : "H264", count, nonZeroFrames);
    if (doVpBlit) std::printf(" nonZeroBgra=%d", nonZeroBgra);
    std::printf("\n");
    return (nonZeroFrames > 0 && (!doVpBlit || nonZeroBgra > 0)) ? 0 : 22;
}
