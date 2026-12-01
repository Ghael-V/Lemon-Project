// SPDX-FileCopyrightText: Copyright 2026 suyu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#if defined(__ANDROID__)

#include <memory>
#include <optional>
#include <queue>
#include <span>
#include <vector>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>

#include "common/common_funcs.h"
#include "video_core/host1x/ffmpeg.h"
#include "video_core/host1x/nvdec_common.h"

namespace Tegra::Host1x {

// NVDEC decode backend that talks to the Android platform decoder directly
// through the NDK MediaCodec API (AMediaCodec), bypassing ffmpeg's
// *_mediacodec wrappers. Unlike the ffmpeg wrapper it picks a decoder by name
// (preferring a hardware c2.* implementation, falling back to the platform
// software decoder), feeds H.264 SPS/PPS as separate csd buffers, and converts
// the decoder's YUV output into FFmpeg::Frame objects itself, so the
// downstream frame queue and VIC path are unchanged.
//
// Decoded frames are returned in presentation order; FrameOffsets are matched
// by the presentation timestamp assigned at input time.
class MediaCodecDecoder {
public:
    YUZU_NON_COPYABLE(MediaCodecDecoder);
    YUZU_NON_MOVEABLE(MediaCodecDecoder);

    explicit MediaCodecDecoder(NvdecCommon::VideoCodec codec);
    ~MediaCodecDecoder();

    /// Prepare the decoder handle. False means no usable MediaCodec decoder:
    /// the caller must fall back to the ffmpeg pipeline.
    bool Initialize();

    /// Queue one assembled bitstream access unit. Mirrors FFmpeg::DecodeApi:
    /// defers opening until frame dimensions (and H.264 parameter sets) are
    /// seen; a hidden frame is queued but produces no output entry.
    bool SendPacket(std::span<const u8> packet_data, const FFmpeg::FrameOffsets& offsets,
                    std::optional<FFmpeg::FrameDimensions> dimensions);

    struct DecodedFrame {
        std::shared_ptr<FFmpeg::Frame> frame;
        FFmpeg::FrameOffsets offsets;
    };
    /// Drain one decoded frame, if the codec has one ready.
    std::optional<DecodedFrame> ReceiveFrame();

private:
    bool Configure(const FFmpeg::FrameDimensions& dimensions, const std::vector<u8>& sps,
                   const std::vector<u8>& pps);
    std::shared_ptr<FFmpeg::Frame> BuildFrame(const u8* buffer,
                                              const AMediaCodecBufferInfo& info);
    void Release();

    NvdecCommon::VideoCodec m_codec;
    AMediaCodec* m_handle{};
    AMediaFormat* m_format{};
    bool m_started{};

    s32 m_width{};
    s32 m_height{};
    s32 m_stride{};
    s32 m_color_format{};

    s64 m_next_pts{};
    struct PendingFrame {
        s64 pts;
        FFmpeg::FrameOffsets offsets;
    };
    std::queue<PendingFrame> m_pending;
};

} // namespace Tegra::Host1x

#endif // defined(__ANDROID__)
