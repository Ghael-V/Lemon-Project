// SPDX-FileCopyrightText: Copyright 2026 suyu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "video_core/host1x/media_codec_decoder.h"

#if defined(__ANDROID__)

#include <android/api-level.h>
#include <cstring>
#include <string>
#include <utility>

#include "common/logging.h"

namespace Tegra::Host1x {

namespace {

const char* MimeFor(NvdecCommon::VideoCodec codec) {
    switch (codec) {
    case NvdecCommon::VideoCodec::H264:
        return "video/avc";
    case NvdecCommon::VideoCodec::VP8:
        return "video/x-vnd.on2.vp8";
    case NvdecCommon::VideoCodec::VP9:
        return "video/x-vnd.on2.vp9";
    default:
        return nullptr;
    }
}

// android.media.MediaCodecInfo.CodecCapabilities pixel formats this backend
// can consume, copied from the platform (not exposed as NDK constants).
constexpr int32_t ColorFormatYuv420Planar = 0x13;
constexpr int32_t ColorFormatYuv420SemiPlanar = 0x15;
constexpr int32_t ColorFormatYuv420Flexible = 0x7F420888;

size_t FindNalStartCode(std::span<const u8> data, size_t i) {
    const size_t n = data.size();
    if (i + 3 < n && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1) {
        return 4;
    }
    if (i + 2 < n && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
        return 3;
    }
    return 0;
}

// Split the SPS (NAL type 7) and PPS (NAL type 8) out of an Annex-B H.264
// access unit; each is returned with a 4-byte start code prefix, the shape the
// csd-0/csd-1 buffers want.
std::pair<std::vector<u8>, std::vector<u8>> ExtractH264ParameterSets(
    std::span<const u8> packet) {
    constexpr u8 start[4] = {0, 0, 0, 1};
    std::vector<u8> sps, pps;
    const size_t size = packet.size();
    size_t i = 0;
    while (i < size) {
        const size_t sc = FindNalStartCode(packet, i);
        if (sc == 0) {
            ++i;
            continue;
        }
        const size_t nal_start = i + sc;
        if (nal_start >= size) {
            break;
        }
        const u8 nal_type = packet[nal_start] & 0x1F;

        size_t j = nal_start + 1;
        while (j < size && FindNalStartCode(packet, j) == 0) {
            ++j;
        }

        if (nal_type == 7 && sps.empty()) {
            sps.insert(sps.end(), start, start + sizeof(start));
            sps.insert(sps.end(), packet.begin() + nal_start, packet.begin() + j);
        } else if (nal_type == 8 && pps.empty()) {
            pps.insert(pps.end(), start, start + sizeof(start));
            pps.insert(pps.end(), packet.begin() + nal_start, packet.begin() + j);
        } else if (nal_type == 1 || nal_type == 5) {
            break;
        }
        i = j;
    }
    return {std::move(sps), std::move(pps)};
}

} // namespace

MediaCodecDecoder::MediaCodecDecoder(NvdecCommon::VideoCodec codec) : m_codec(codec) {}

MediaCodecDecoder::~MediaCodecDecoder() {
    Release();
}

void MediaCodecDecoder::Release() {
    if (m_handle) {
        if (m_started) {
            AMediaCodec_stop(m_handle);
            m_started = false;
        }
        AMediaCodec_delete(m_handle);
        m_handle = nullptr;
    }
    if (m_format) {
        AMediaFormat_delete(m_format);
        m_format = nullptr;
    }
}

bool MediaCodecDecoder::Initialize() {
    const char* const mime = MimeFor(m_codec);
    if (!mime) {
        LOG_ERROR(HW_GPU, "MediaCodec: no mime for codec {}", static_cast<int>(m_codec));
        return false;
    }

    // NOTE: AMediaCodecList enumeration is not part of the public NDK
    // (no NdkMediaCodecList.h in the sysroot), so the platform default
    // decoder for the MIME type is used; Android typically resolves it to
    // a hardware codec when one is registered.
    m_handle = AMediaCodec_createDecoderByType(mime);
    if (!m_handle) {
        LOG_ERROR(HW_GPU, "MediaCodec: no decoder for {}", mime);
        return false;
    }
    return true;
}

bool MediaCodecDecoder::Configure(const FFmpeg::FrameDimensions& dimensions,
                                  const std::vector<u8>& sps, const std::vector<u8>& pps) {
    const char* const mime = MimeFor(m_codec);
    m_format = AMediaFormat_new();
    AMediaFormat_setString(m_format, AMEDIAFORMAT_KEY_MIME, mime);
    AMediaFormat_setInt32(m_format, AMEDIAFORMAT_KEY_WIDTH, dimensions.width);
    AMediaFormat_setInt32(m_format, AMEDIAFORMAT_KEY_HEIGHT, dimensions.height);
    if (!sps.empty()) {
        AMediaFormat_setBuffer(m_format, "csd-0", sps.data(), static_cast<size_t>(sps.size()));
    }
    if (!pps.empty()) {
        AMediaFormat_setBuffer(m_format, "csd-1", pps.data(), static_cast<size_t>(pps.size()));
    }

    if (AMediaCodec_configure(m_handle, m_format, nullptr, nullptr, 0) != AMEDIA_OK) {
        LOG_ERROR(HW_GPU, "MediaCodec: configure failed for {}", mime);
        return false;
    }
    if (AMediaCodec_start(m_handle) != AMEDIA_OK) {
        LOG_ERROR(HW_GPU, "MediaCodec: start failed for {}", mime);
        return false;
    }
    return true;
}

bool MediaCodecDecoder::SendPacket(std::span<const u8> packet_data,
                                   const FFmpeg::FrameOffsets& offsets,
                                   std::optional<FFmpeg::FrameDimensions> dimensions) {
    if (!m_started) {
        if (!dimensions) {
            // Wait for the first frame that carries its dimensions, like the
            // deferred open of the ffmpeg mediacodec path.
            return true;
        }
        std::vector<u8> sps, pps;
        if (m_codec == NvdecCommon::VideoCodec::H264) {
            std::tie(sps, pps) = ExtractH264ParameterSets(packet_data);
            if (sps.empty()) {
                // No parameter sets yet: keep waiting, the stream repeats them.
                return true;
            }
        }
        if (!Configure(*dimensions, sps, pps)) {
            return false;
        }
        m_started = true;
    }

    const ssize_t index = AMediaCodec_dequeueInputBuffer(m_handle, 0);
    if (index < 0) {
        // No input slot free; the packet is dropped and retried next frame,
        // matching avcodec_send_packet's EAGAIN handling in spirit.
        LOG_DEBUG(HW_GPU, "MediaCodec: input queue full, dropping packet");
        return false;
    }
    size_t capacity = 0;
    u8* const dst = AMediaCodec_getInputBuffer(m_handle, static_cast<size_t>(index), &capacity);
    if (!dst || capacity < packet_data.size()) {
        LOG_ERROR(HW_GPU, "MediaCodec: input buffer too small ({} < {})", capacity,
                  packet_data.size());
        return false;
    }
    std::memcpy(dst, packet_data.data(), packet_data.size());

    const s64 pts = m_next_pts++;
    if (AMediaCodec_queueInputBuffer(m_handle, static_cast<size_t>(index), 0,
                                     packet_data.size(), pts, 0) != AMEDIA_OK) {
        --m_next_pts;
        return false;
    }
    if (!offsets.hidden) {
        m_pending.push({pts, offsets});
    }
    return true;
}

std::shared_ptr<FFmpeg::Frame> MediaCodecDecoder::BuildFrame(const u8* buffer,
                                                             const AMediaCodecBufferInfo& info) {
    if (m_width <= 0 || m_height <= 0) {
        LOG_ERROR(HW_GPU, "MediaCodec: output frame before a valid format ({}x{})", m_width,
                  m_height);
        return {};
    }
    const bool planar = m_color_format == ColorFormatYuv420Planar;
    if (!planar && m_color_format != ColorFormatYuv420SemiPlanar &&
        m_color_format != ColorFormatYuv420Flexible) {
        LOG_ERROR(HW_GPU, "MediaCodec: unsupported color format {:#x}", m_color_format);
        return {};
    }

    auto frame = std::make_shared<FFmpeg::Frame>();
    AVFrame* const out = frame->GetFrame();
    out->format = planar ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_NV12;
    out->width = m_width;
    out->height = m_height;
    if (av_frame_get_buffer(out, 0) < 0) {
        LOG_ERROR(HW_GPU, "MediaCodec: av_frame_get_buffer failed");
        return {};
    }

    const u8* src = buffer + info.offset;
    const int stride = m_stride > 0 ? m_stride : m_width;
    const int height = m_height;

    for (int y = 0; y < height; ++y) {
        std::memcpy(out->data[0] + y * out->linesize[0], src + static_cast<size_t>(y) * stride,
                    static_cast<size_t>(m_width));
    }
    if (planar) {
        const u8* u_src = src + static_cast<size_t>(stride) * height;
        const u8* v_src = u_src + static_cast<size_t>(stride) * height / 2;
        for (int y = 0; y < height / 2; ++y) {
            std::memcpy(out->data[1] + y * out->linesize[1],
                        u_src + static_cast<size_t>(y) * stride, static_cast<size_t>(m_width) / 2);
            std::memcpy(out->data[2] + y * out->linesize[2],
                        v_src + static_cast<size_t>(y) * stride, static_cast<size_t>(m_width) / 2);
        }
    } else {
        const u8* uv_src = src + static_cast<size_t>(stride) * height;
        for (int y = 0; y < height / 2; ++y) {
            std::memcpy(out->data[1] + y * out->linesize[1],
                        uv_src + static_cast<size_t>(y) * stride, static_cast<size_t>(m_width));
        }
    }
    return frame;
}

std::optional<MediaCodecDecoder::DecodedFrame> MediaCodecDecoder::ReceiveFrame() {
    if (!m_started) {
        return std::nullopt;
    }
    for (;;) {
        AMediaCodecBufferInfo info{};
        const ssize_t index = AMediaCodec_dequeueOutputBuffer(m_handle, &info, 0);
        if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            if (AMediaFormat* const format = AMediaCodec_getOutputFormat(m_handle)) {
                AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_WIDTH, &m_width);
                AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_HEIGHT, &m_height);
                if (!AMediaFormat_getInt32(format, "stride", &m_stride)) {
                    m_stride = 0;
                }
                AMediaFormat_getInt32(format, "color-format", &m_color_format);
                LOG_INFO(HW_GPU, "MediaCodec: output format {}x{} stride {} color {:#x}",
                         m_width, m_height, m_stride, m_color_format);
            }
            continue;
        }
        if (index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
            continue;
        }
        if (index < 0) {
            return std::nullopt;
        }

        size_t capacity = 0;
        u8* const buffer = AMediaCodec_getOutputBuffer(m_handle, static_cast<size_t>(index),
                                                       &capacity);
        std::shared_ptr<FFmpeg::Frame> frame;
        if (buffer && static_cast<size_t>(info.offset) + static_cast<size_t>(info.size) <= capacity) {
            frame = BuildFrame(buffer, info);
        } else {
            LOG_ERROR(HW_GPU, "MediaCodec: invalid output buffer (offset {} size {} cap {})",
                      info.offset, info.size, capacity);
        }
        AMediaCodec_releaseOutputBuffer(m_handle, static_cast<size_t>(index), false);
        if (!frame) {
            continue;
        }

        FFmpeg::FrameOffsets offsets{};
        if (!m_pending.empty()) {
            // Output is in presentation order and pts are unique, so a scan is
            // enough even when B-frames reorder the stream.
            const s64 pts = static_cast<s64>(info.presentationTimeUs);
            if (m_pending.front().pts == pts) {
                offsets = m_pending.front().offsets;
                m_pending.pop();
            } else {
                size_t n = m_pending.size();
                while (n-- > 0) {
                    PendingFrame entry = m_pending.front();
                    m_pending.pop();
                    if (entry.pts == pts) {
                        offsets = entry.offsets;
                        break;
                    }
                    m_pending.push(entry);
                }
            }
        }
        return DecodedFrame{std::move(frame), offsets};
    }
}

} // namespace Tegra::Host1x

#endif // defined(__ANDROID__)
