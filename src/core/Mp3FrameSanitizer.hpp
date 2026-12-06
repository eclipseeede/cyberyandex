#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace yw {

struct Mp3Frame {
    size_t offset{0};
    size_t size{0};
    uint32_t sampleRate{0};
    uint32_t bitrateKbps{0};
    double durationMs{0.0};
};

struct SanitizedTrack {
    std::vector<uint8_t> rawFrames;
    std::vector<Mp3Frame> frames;
    double totalDurationSec{0.0};
};

SanitizedTrack SanitizeMp3Buffer(const std::vector<uint8_t>& input);
std::vector<uint8_t> MakeSilentMp3Frame(uint32_t sampleRate = 44100, uint32_t bitrateKbps = 192);

} // namespace yw
