// Standalone ARM64 D3D11VA H.264 verification harness for Lapis DXVK d3d11.dll.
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

using Microsoft::WRL::ComPtr;

// {1B81BE68-A0C7-11D3-B984-00C04F2E73C5}
static const GUID kH264VldNoFgt = {
    0x1b81be68, 0xa0c7, 0x11d3, { 0xb9, 0x84, 0x00, 0xc0, 0x4f, 0x2e, 0x73, 0xc5 }
};

struct NalUnit {
    uint8_t type = 0;
    std::vector<uint8_t> data; // raw NAL bytes without start code
};

static std::vector<uint8_t> ReadFileBytes(const char* path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs)
        return {};
    std::streamsize sz = ifs.tellg();
    if (sz <= 0)
        return {};
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

static size_t FindStartCode(const std::vector<uint8_t>& buf, size_t from, size_t& scLen) {
    size_t n = buf.size();
    for (size_t i = from; i + 3 < n; ++i) {
        if (buf[i] == 0 && buf[i + 1] == 0) {
            if (buf[i + 2] == 1) {
                scLen = 3;
                return i;
            }
            if (i + 3 < n && buf[i + 2] == 0 && buf[i + 3] == 1) {
                scLen = 4;
                return i;
            }
        }
    }
    scLen = 0;
    return n;
}

static std::vector<NalUnit> SplitAnnexB(const std::vector<uint8_t>& buf) {
    std::vector<NalUnit> out;
    size_t scLen = 0;
    size_t pos = FindStartCode(buf, 0, scLen);
    while (pos < buf.size()) {
        size_t nalStart = pos + scLen;
        size_t nextScLen = 0;
        size_t nextPos = FindStartCode(buf, nalStart, nextScLen);
        if (nextPos > nalStart) {
            NalUnit nu;
            nu.type = buf[nalStart] & 0x1Fu;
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
        if (zeros >= 2 && b == 0x03) {
            zeros = 0;
            continue;
        }
        rbsp.push_back(b);
        zeros = (b == 0x00) ? (zeros + 1) : 0;
    }
    return rbsp;
}

class BitReader {
public:
    BitReader(const uint8_t* data, size_t size) : m_data(data), m_size(size) {}

    uint32_t readBit() {
        if (m_bytePos >= m_size)
            return 0;
        uint32_t bit = (m_data[m_bytePos] >> (7u - m_bitPos)) & 1u;
        if (++m_bitPos == 8) {
            m_bitPos = 0;
            ++m_bytePos;
        }
        return bit;
    }

    uint32_t readBits(uint32_t count) {
        uint32_t v = 0;
        for (uint32_t i = 0; i < count; ++i)
            v = (v << 1u) | readBit();
        return v;
    }

    uint32_t readUE() {
        uint32_t zeros = 0;
        while (readBit() == 0 && zeros < 31)
            ++zeros;
        if (zeros == 0)
            return 0;
        return ((1u << zeros) - 1u) + readBits(zeros);
    }

    int32_t readSE() {
        uint32_t code = readUE();
        return (code & 1u) ? int32_t((code + 1u) / 2u) : -int32_t(code / 2u);
    }

private:
    const uint8_t* m_data;
    size_t m_size;
    size_t m_bytePos = 0;
    uint32_t m_bitPos = 0;
};

static bool ParseSps(const std::vector<uint8_t>& nal, lapis_va::LapisDXVA_PicParams_H264& pp,
                     uint32_t& outW, uint32_t& outH) {
    if (nal.size() < 4)
        return false;
    auto rbsp = RemoveEmulationPrevention(nal.data() + 1, nal.size() - 1);
    BitReader br(rbsp.data(), rbsp.size());

    uint32_t profileIdc = br.readBits(8);
    br.readBits(8); // constraints
    br.readBits(8); // level
    br.readUE();    // sps_id

    pp.chroma_format_idc = 1;
    pp.bit_depth_luma_minus8 = 0;
    pp.bit_depth_chroma_minus8 = 0;

    if (profileIdc == 100 || profileIdc == 110 || profileIdc == 122 || profileIdc == 244 || profileIdc == 44) {
        pp.chroma_format_idc = uint16_t(br.readUE() & 3u);
        if (pp.chroma_format_idc == 3)
            pp.residual_colour_transform_flag = uint16_t(br.readBit());
        pp.bit_depth_luma_minus8 = uint8_t(br.readUE());
        pp.bit_depth_chroma_minus8 = uint8_t(br.readUE());
        br.readBit(); // qpprime_y_zero_transform_bypass_flag
        if (br.readBit()) {
            // seq_scaling_matrix_present_flag (skip conservatively)
            int count = (pp.chroma_format_idc != 3) ? 8 : 12;
            for (int i = 0; i < count; ++i) {
                if (br.readBit()) {
                    int sz = (i < 6) ? 16 : 64;
                    int last = 8, next = 8;
                    for (int j = 0; j < sz; ++j) {
                        if (next != 0)
                            next = (last + br.readSE() + 256) % 256;
                        last = (next == 0) ? last : next;
                    }
                }
            }
        }
    }

    pp.log2_max_frame_num_minus4 = uint8_t(br.readUE());
    pp.pic_order_cnt_type = uint8_t(br.readUE());
    if (pp.pic_order_cnt_type == 0) {
        pp.log2_max_pic_order_cnt_lsb_minus4 = uint8_t(br.readUE());
    } else if (pp.pic_order_cnt_type == 1) {
        pp.delta_pic_order_always_zero_flag = uint8_t(br.readBit());
        br.readSE();
        br.readSE();
        uint32_t n = br.readUE();
        for (uint32_t i = 0; i < n; ++i)
            br.readSE();
    }

    pp.num_ref_frames = uint8_t(br.readUE());
    br.readBit(); // gaps_in_frame_num_value_allowed_flag
    uint32_t wMbsMinus1 = br.readUE();
    uint32_t hMapMinus1 = br.readUE();
    uint32_t frameMbsOnly = br.readBit();
    pp.frame_mbs_only_flag = uint16_t(frameMbsOnly);
    pp.MbsConsecutiveFlag = 1;
    pp.wFrameWidthInMbsMinus1 = uint16_t(wMbsMinus1);
    pp.wFrameHeightInMbsMinus1 = uint16_t(frameMbsOnly ? hMapMinus1 : ((hMapMinus1 + 1u) * 2u - 1u));
    if (!frameMbsOnly)
        pp.MbaffFrameFlag = uint16_t(br.readBit());
    pp.direct_8x8_inference_flag = uint8_t(br.readBit());

    uint32_t cropL = 0, cropR = 0, cropT = 0, cropB = 0;
    if (br.readBit()) {
        cropL = br.readUE();
        cropR = br.readUE();
        cropT = br.readUE();
        cropB = br.readUE();
    }
    uint32_t cropUnitX = 2;
    uint32_t cropUnitY = 2 * (2u - frameMbsOnly);
    outW = (pp.wFrameWidthInMbsMinus1 + 1u) * 16u - (cropL + cropR) * cropUnitX;
    outH = (pp.wFrameHeightInMbsMinus1 + 1u) * 16u - (cropT + cropB) * cropUnitY;
    return true;
}

static bool ParsePps(const std::vector<uint8_t>& nal, lapis_va::LapisDXVA_PicParams_H264& pp) {
    if (nal.size() < 2)
        return false;
    auto rbsp = RemoveEmulationPrevention(nal.data() + 1, nal.size() - 1);
    BitReader br(rbsp.data(), rbsp.size());

    br.readUE(); // pps_id
    br.readUE(); // sps_id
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

static uint64_t Fnv1a(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

int main(int argc, char** argv) {
    const char* h264Path = (argc >= 2) ? argv[1] : "test_720p.h264";
    int maxFrames = (argc >= 3) ? std::atoi(argv[2]) : 30;

    // Ensure local d3d11.dll / dxgi.dll in executable directory are loaded first
    char exePath[MAX_PATH] = { };
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    if (char* slash = std::strrchr(exePath, '\\')) {
        *slash = '\0';
        SetDllDirectoryA(exePath);
    }

    HMODULE hD3D11 = LoadLibraryA("d3d11.dll");
    if (!hD3D11) {
        std::printf("ERROR: LoadLibrary(d3d11.dll) failed err=%lu\n", GetLastError());
        return 1;
    }
    char loadedPath[MAX_PATH] = { };
    GetModuleFileNameA(hD3D11, loadedPath, MAX_PATH);
    std::printf("Loaded d3d11.dll from: %s\n", loadedPath);

    auto pD3D11CreateDevice = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>(
        GetProcAddress(hD3D11, "D3D11CreateDevice"));
    if (!pD3D11CreateDevice) {
        std::printf("ERROR: D3D11CreateDevice missing\n");
        return 2;
    }

    auto rawBytes = ReadFileBytes(h264Path);
    if (rawBytes.empty()) {
        std::printf("ERROR: Failed to read %s\n", h264Path);
        return 3;
    }
    auto nals = SplitAnnexB(rawBytes);
    std::printf("Parsed %zu NAL units from %s (%zu bytes)\n", nals.size(), h264Path, rawBytes.size());

    lapis_va::LapisDXVA_PicParams_H264 pp = { };
    pp.ContinuationFlag = 1;
    uint32_t width = 0, height = 0;
    std::vector<const NalUnit*> sliceNals;
    for (const auto& nu : nals) {
        if (nu.type == 7)
            ParseSps(nu.data, pp, width, height);
        else if (nu.type == 8)
            ParsePps(nu.data, pp);
        else if (nu.type == 1 || nu.type == 5)
            sliceNals.push_back(&nu);
    }
    if (width == 0 || height == 0 || sliceNals.empty()) {
        std::printf("ERROR: Missing SPS/PPS/slice (w=%u h=%u slices=%zu)\n",
            width, height, sliceNals.size());
        return 4;
    }
    std::printf("Stream: %ux%u (%u MBs x %u MBs), %zu VCL slices, entropy=%u, numRef=%u\n",
        width, height,
        pp.wFrameWidthInMbsMinus1 + 1u,
        pp.wFrameHeightInMbsMinus1 + 1u,
        sliceNals.size(),
        pp.entropy_coding_mode_flag,
        pp.num_ref_frames);

    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = pD3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION,
        &dev, &fl, &ctx);
    if (FAILED(hr)) {
        std::printf("ERROR: D3D11CreateDevice failed hr=0x%08lX\n", (unsigned long)hr);
        return 5;
    }
    std::printf("D3D11CreateDevice OK (FL=0x%x)\n", unsigned(fl));

    ComPtr<ID3D11VideoDevice> vdev;
    ComPtr<ID3D11VideoContext> vctx;
    hr = dev.As(&vdev);
    if (FAILED(hr)) {
        std::printf("ERROR: QI(ID3D11VideoDevice) failed hr=0x%08lX\n", (unsigned long)hr);
        return 6;
    }
    hr = ctx.As(&vctx);
    if (FAILED(hr)) {
        std::printf("ERROR: QI(ID3D11VideoContext) failed hr=0x%08lX\n", (unsigned long)hr);
        return 7;
    }

    UINT profCount = vdev->GetVideoDecoderProfileCount();
    std::printf("GetVideoDecoderProfileCount = %u\n", profCount);
    GUID prof = { };
    hr = vdev->GetVideoDecoderProfile(0, &prof);
    if (FAILED(hr) || prof != kH264VldNoFgt) {
        std::printf("ERROR: GetVideoDecoderProfile(0) hr=0x%08lX match=%d\n",
            (unsigned long)hr, int(prof == kH264VldNoFgt));
        return 8;
    }

    BOOL supported = FALSE;
    hr = vdev->CheckVideoDecoderFormat(&kH264VldNoFgt, DXGI_FORMAT_NV12, &supported);
    std::printf("CheckVideoDecoderFormat(H264_VLD_NOFGT, NV12) hr=0x%08lX supported=%d\n",
        (unsigned long)hr, int(supported));
    if (FAILED(hr) || !supported)
        return 9;

    D3D11_VIDEO_DECODER_DESC vdesc = { };
    vdesc.Guid         = kH264VldNoFgt;
    vdesc.SampleWidth  = width;
    vdesc.SampleHeight = height;
    vdesc.OutputFormat = DXGI_FORMAT_NV12;

    UINT cfgCount = 0;
    hr = vdev->GetVideoDecoderConfigCount(&vdesc, &cfgCount);
    std::printf("GetVideoDecoderConfigCount hr=0x%08lX count=%u\n", (unsigned long)hr, cfgCount);
    if (FAILED(hr) || cfgCount == 0)
        return 10;

    D3D11_VIDEO_DECODER_CONFIG vcfg = { };
    hr = vdev->GetVideoDecoderConfig(&vdesc, 0, &vcfg);
    std::printf("GetVideoDecoderConfig(0) hr=0x%08lX ConfigBitstreamRaw=%u\n",
        (unsigned long)hr, vcfg.ConfigBitstreamRaw);
    if (FAILED(hr))
        return 11;

    ComPtr<ID3D11VideoDecoder> decoder;
    hr = vdev->CreateVideoDecoder(&vdesc, &vcfg, &decoder);
    if (FAILED(hr)) {
        std::printf("ERROR: CreateVideoDecoder failed hr=0x%08lX\n", (unsigned long)hr);
        return 12;
    }
    std::printf("CreateVideoDecoder OK\n");

    const UINT arraySize = 4;
    D3D11_TEXTURE2D_DESC td = { };
    td.Width              = width;
    td.Height             = height;
    td.MipLevels          = 1;
    td.ArraySize          = arraySize;
    td.Format             = DXGI_FORMAT_NV12;
    td.SampleDesc.Count   = 1;
    td.Usage              = D3D11_USAGE_DEFAULT;
    td.BindFlags          = D3D11_BIND_DECODER;

    ComPtr<ID3D11Texture2D> decTex;
    hr = dev->CreateTexture2D(&td, nullptr, &decTex);
    if (FAILED(hr)) {
        std::printf("ERROR: CreateTexture2D(NV12, BIND_DECODER) failed hr=0x%08lX\n", (unsigned long)hr);
        return 13;
    }

    D3D11_TEXTURE2D_DESC sd = td;
    sd.ArraySize      = 1;
    sd.Usage          = D3D11_USAGE_STAGING;
    sd.BindFlags      = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    hr = dev->CreateTexture2D(&sd, nullptr, &staging);
    if (FAILED(hr)) {
        std::printf("ERROR: CreateTexture2D(staging) failed hr=0x%08lX\n", (unsigned long)hr);
        return 14;
    }

    std::vector<ComPtr<ID3D11VideoDecoderOutputView>> views(arraySize);
    for (UINT i = 0; i < arraySize; ++i) {
        D3D11_VIDEO_DECODER_OUTPUT_VIEW_DESC vd = { };
        vd.DecodeProfile        = kH264VldNoFgt;
        vd.ViewDimension        = D3D11_VDOV_DIMENSION_TEXTURE2D;
        vd.Texture2D.ArraySlice = i;
        hr = vdev->CreateVideoDecoderOutputView(decTex.Get(), &vd, &views[i]);
        if (FAILED(hr)) {
            std::printf("ERROR: CreateVideoDecoderOutputView(%u) failed hr=0x%08lX\n", i, (unsigned long)hr);
            return 15;
        }
    }

    int count = int(sliceNals.size());
    if (maxFrames > 0 && count > maxFrames)
        count = maxFrames;

    int nonZeroFrames = 0;
    for (int i = 0; i < count; ++i) {
        const NalUnit* nu = sliceNals[i];
        UINT sliceIdx = UINT(i) % arraySize;

        hr = vctx->DecoderBeginFrame(decoder.Get(), views[sliceIdx].Get(), 0, nullptr);
        if (FAILED(hr)) {
            std::printf("ERROR: DecoderBeginFrame(%d) hr=0x%08lX\n", i, (unsigned long)hr);
            return 16;
        }

        // 1. Picture parameters
        UINT sz = 0;
        void* ptr = nullptr;
        hr = vctx->GetDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS, &sz, &ptr);
        if (FAILED(hr) || sz < sizeof(pp))
            return 17;
        pp.CurrPic.Index7Bits = uint8_t(sliceIdx);
        pp.IntraPicFlag = (nu->type == 5) ? 1u : 0u;
        pp.StatusReportFeedbackNumber = UINT(i + 1);
        std::memcpy(ptr, &pp, sizeof(pp));
        vctx->ReleaseDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS);

        // 2. Bitstream (prefix 00 00 01 + raw NAL)
        hr = vctx->GetDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_BITSTREAM, &sz, &ptr);
        if (FAILED(hr) || sz < nu->data.size() + 4)
            return 18;
        uint8_t* bs = static_cast<uint8_t*>(ptr);
        bs[0] = 0x00; bs[1] = 0x00; bs[2] = 0x01;
        std::memcpy(bs + 3, nu->data.data(), nu->data.size());
        UINT bsBytes = UINT(nu->data.size() + 3);
        vctx->ReleaseDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_BITSTREAM);

        // 3. Slice control (short)
        lapis_va::LapisDXVA_Slice_H264_Short sc = { };
        sc.BSNALunitDataLocation = 0;
        sc.SliceBytesInBuffer    = bsBytes;
        sc.wBadSliceChopping     = 0;
        hr = vctx->GetDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL, &sz, &ptr);
        if (FAILED(hr) || sz < sizeof(sc))
            return 19;
        std::memcpy(ptr, &sc, sizeof(sc));
        vctx->ReleaseDecoderBuffer(decoder.Get(), D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL);

        D3D11_VIDEO_DECODER_BUFFER_DESC descs[3] = { };
        descs[0].BufferType = D3D11_VIDEO_DECODER_BUFFER_PICTURE_PARAMETERS;
        descs[0].DataSize   = sizeof(pp);
        descs[1].BufferType = D3D11_VIDEO_DECODER_BUFFER_SLICE_CONTROL;
        descs[1].DataSize   = sizeof(sc);
        descs[2].BufferType = D3D11_VIDEO_DECODER_BUFFER_BITSTREAM;
        descs[2].DataSize   = bsBytes;

        hr = vctx->SubmitDecoderBuffers(decoder.Get(), 3, descs);
        if (FAILED(hr)) {
            std::printf("ERROR: SubmitDecoderBuffers(%d) hr=0x%08lX\n", i, (unsigned long)hr);
            return 20;
        }

        hr = vctx->DecoderEndFrame(decoder.Get());
        if (FAILED(hr)) {
            std::printf("ERROR: DecoderEndFrame(%d) hr=0x%08lX\n", i, (unsigned long)hr);
            return 21;
        }

        // Read back decoded NV12 slice via staging texture
        ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, decTex.Get(), sliceIdx, nullptr);
        D3D11_MAPPED_SUBRESOURCE mapped = { };
        hr = ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
        if (SUCCEEDED(hr)) {
            const uint8_t* pY  = static_cast<const uint8_t*>(mapped.pData);
            const uint8_t* pUv = pY + size_t(mapped.RowPitch) * height;
            size_t nzY = 0, nzUv = 0;
            uint64_t hashY = 14695981039346656037ULL, hashUv = 14695981039346656037ULL;
            for (UINT r = 0; r < height; ++r) {
                const uint8_t* row = pY + size_t(r) * mapped.RowPitch;
                for (UINT x = 0; x < width; ++x) if (row[x]) ++nzY;
                if (r == 0 || r == height / 2 || r == height - 1) {
                    hashY ^= Fnv1a(row, width) + uint64_t(r) * 0x9e3779b97f4a7c15ULL;
                    hashY *= 1099511628211ULL;
                }
            }
            for (UINT r = 0; r < height / 2; ++r) {
                const uint8_t* row = pUv + size_t(r) * mapped.RowPitch;
                for (UINT x = 0; x < width; ++x) if (row[x]) ++nzUv;
                if (r == 0 || r == height / 4 || r == height / 2 - 1) {
                    hashUv ^= Fnv1a(row, width) + uint64_t(r) * 0x9e3779b97f4a7c15ULL;
                    hashUv *= 1099511628211ULL;
                }
            }
            if (nzY > 0 && nzUv > 0)
                ++nonZeroFrames;
            if (i < 6 || i == count - 1) {
                std::printf("Frame %02d (type=%u slice=%u pitch=%u): nzY=%zu nzUv=%zu hashY=0x%016llx hashUv=0x%016llx\n",
                    i, nu->type, sliceIdx, mapped.RowPitch, nzY, nzUv,
                    (unsigned long long)hashY, (unsigned long long)hashUv);
            }
            ctx->Unmap(staging.Get(), 0);
        } else {
            std::printf("WARN: Map(staging) failed frame=%d hr=0x%08lX\n", i, (unsigned long)hr);
        }
    }

    std::printf("DONE: submitted=%d nonZeroFrames=%d\n", count, nonZeroFrames);
    return (nonZeroFrames > 0) ? 0 : 22;
}
