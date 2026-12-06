#include "core/Mp3FrameSanitizer.hpp"

#include <array>

namespace yw {
namespace {

struct ParsedFrameHeader {
    size_t size{0};
    uint32_t sampleRate{0};
    uint32_t bitrateKbps{0};
    double durationMs{0.0};
};

constexpr std::array<uint32_t, 16> kMpeg1Layer3BitratesKbps = {
    0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0
};

constexpr std::array<uint32_t, 16> kMpeg2Layer3BitratesKbps = {
    0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0
};

constexpr std::array<uint32_t, 3> kMpeg1SampleRates = {44100, 48000, 32000};
constexpr std::array<uint32_t, 3> kMpeg2SampleRates = {22050, 24000, 16000};
constexpr std::array<uint32_t, 3> kMpeg25SampleRates = {11025, 12000, 8000};

bool ParseMpegLayer3Header(const uint8_t* data, ParsedFrameHeader& out) {
    if (data[0] != 0xFF || (data[1] & 0xE0) != 0xE0) {
        return false;
    }

    const uint8_t versionBits = (data[1] >> 3) & 0x03;
    const uint8_t layerBits = (data[1] >> 1) & 0x03;
    if (versionBits == 0x01 || layerBits != 0x01) {
        return false;
    }

    const uint8_t bitrateIdx = (data[2] >> 4) & 0x0F;
    const uint8_t sampleRateIdx = (data[2] >> 2) & 0x03;
    if (bitrateIdx == 0 || bitrateIdx == 15 || sampleRateIdx == 3) {
        return false;
    }

    const uint8_t padding = (data[2] >> 1) & 0x01;

    uint32_t bitrateKbps = 0;
    uint32_t sampleRate = 0;
    uint32_t samplesPerFrame = 0;
    uint32_t sizeFactor = 0;

    if (versionBits == 0x03) {
        bitrateKbps = kMpeg1Layer3BitratesKbps[bitrateIdx];
        sampleRate = kMpeg1SampleRates[sampleRateIdx];
        samplesPerFrame = 1152;
        sizeFactor = 144000;
    } else {
        bitrateKbps = kMpeg2Layer3BitratesKbps[bitrateIdx];
        sampleRate = (versionBits == 0x02)
            ? kMpeg2SampleRates[sampleRateIdx]
            : kMpeg25SampleRates[sampleRateIdx];
        samplesPerFrame = 576;
        sizeFactor = 72000;
    }

    if (bitrateKbps == 0 || sampleRate == 0) {
        return false;
    }

    out.size = static_cast<size_t>((sizeFactor * bitrateKbps) / sampleRate + padding);
    out.sampleRate = sampleRate;
    out.bitrateKbps = bitrateKbps;
    out.durationMs = (static_cast<double>(samplesPerFrame) * 1000.0) / static_cast<double>(sampleRate);
    return out.size >= 4;
}

size_t SkipLeadingId3v2Tags(const std::vector<uint8_t>& input, size_t end) {
    size_t pos = 0;
    while (pos + 10 <= end &&
           input[pos] == 'I' &&
           input[pos + 1] == 'D' &&
           input[pos + 2] == '3' &&
           input[pos + 3] < 0xFF &&
           input[pos + 4] < 0xFF &&
           (input[pos + 6] & 0x80) == 0 &&
           (input[pos + 7] & 0x80) == 0 &&
           (input[pos + 8] & 0x80) == 0 &&
           (input[pos + 9] & 0x80) == 0) {
        const size_t bodySize =
            (static_cast<size_t>(input[pos + 6] & 0x7F) << 21) |
            (static_cast<size_t>(input[pos + 7] & 0x7F) << 14) |
            (static_cast<size_t>(input[pos + 8] & 0x7F) << 7) |
            static_cast<size_t>(input[pos + 9] & 0x7F);
        const size_t footerSize = (input[pos + 5] & 0x10) != 0 ? 10 : 0;
        const size_t totalTagSize = 10 + bodySize + footerSize;
        if (totalTagSize > end - pos) {
            return end;
        }
        pos += totalTagSize;
    }
    return pos;
}

} // namespace

SanitizedTrack SanitizeMp3Buffer(const std::vector<uint8_t>& input) {
    SanitizedTrack result;
    if (input.size() < 4) {
        return result;
    }

    size_t end = input.size();
    size_t pos = SkipLeadingId3v2Tags(input, end);

    if (end >= pos + 128 &&
        input[end - 128] == 'T' &&
        input[end - 127] == 'A' &&
        input[end - 126] == 'G') {
        end -= 128;
    }

    if (pos + 4 > end) {
        return result;
    }

    result.rawFrames.reserve(end - pos);

    bool inSync = false;
    while (pos + 4 <= end) {
        ParsedFrameHeader header{};
        if (!ParseMpegLayer3Header(input.data() + pos, header)) {
            inSync = false;
            ++pos;
            continue;
        }

        if (header.size > end - pos) {
            if (inSync) {
                break;
            }
            ++pos;
            continue;
        }

        if (!inSync) {
            const size_t nextOffset = pos + header.size;
            if (nextOffset != end) {
                if (nextOffset + 4 > end) {
                    ++pos;
                    continue;
                }
                ParsedFrameHeader nextHeader{};
                if (!ParseMpegLayer3Header(input.data() + nextOffset, nextHeader)) {
                    ++pos;
                    continue;
                }
            }
            inSync = true;
        }

        const size_t rawOffset = result.rawFrames.size();
        result.rawFrames.insert(
            result.rawFrames.end(),
            input.begin() + static_cast<ptrdiff_t>(pos),
            input.begin() + static_cast<ptrdiff_t>(pos + header.size));

        Mp3Frame frame;
        frame.offset = rawOffset;
        frame.size = header.size;
        frame.sampleRate = header.sampleRate;
        frame.bitrateKbps = header.bitrateKbps;
        frame.durationMs = header.durationMs;
        result.frames.push_back(frame);
        result.totalDurationSec += header.durationMs / 1000.0;

        pos += header.size;
    }

    return result;
}

std::vector<uint8_t> MakeSilentMp3Frame(uint32_t sampleRate, uint32_t bitrateKbps) {
    uint8_t sampleRateIdx = 0;
    uint32_t resolvedSampleRate = 44100;
    for (uint8_t i = 0; i < kMpeg1SampleRates.size(); ++i) {
        if (kMpeg1SampleRates[i] == sampleRate) {
            sampleRateIdx = i;
            resolvedSampleRate = sampleRate;
            break;
        }
    }

    uint8_t bitrateIdx = 11; // 192 kbps
    uint32_t resolvedBitrate = 192;
    for (uint8_t i = 1; i <= 14; ++i) {
        if (kMpeg1Layer3BitratesKbps[i] == bitrateKbps) {
            bitrateIdx = i;
            resolvedBitrate = bitrateKbps;
            break;
        }
    }

    const size_t frameSize = static_cast<size_t>((144000u * resolvedBitrate) / resolvedSampleRate);
    std::vector<uint8_t> frame(frameSize, 0x00);
    frame[0] = 0xFF;
    frame[1] = 0xFB;
    frame[2] = static_cast<uint8_t>((bitrateIdx << 4) | (sampleRateIdx << 2));
    frame[3] = 0x00;
    return frame;
}

} // namespace yw
