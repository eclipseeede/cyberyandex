#pragma once

#include "core/Types.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace yw {

struct Config {
    std::string oauthToken;
    uint16_t streamPort{47321};
    uint32_t preferredBitrateKbps{192};
    bool pauseWhenInactive{true};
    std::string stationName{"Моя волна"};
    WaveSettings defaultWaveSettings{};
    bool combatRadioMode{false};
    std::string sourceType{"wave"};
    std::string playlistOwnerUid;
    std::string playlistKind;
    std::string playlistTitle;
};

struct ConfigLoadResult {
    bool ok{false};
    Config config;
    StatusCode status{StatusCode::Ready};
    std::string errorMessage;
};

ConfigLoadResult LoadConfigFromFile(const std::filesystem::path& path);
std::string ExtractOAuthToken(std::string_view rawInput);
std::string MaskOAuthToken(std::string_view token);
bool SaveOAuthTokenToFile(
    const std::filesystem::path& path,
    std::string_view token,
    std::string& outError);
bool SaveUserPreferencesToFile(
    const std::filesystem::path& path,
    const Config& config,
    std::string& outError);

} // namespace yw
