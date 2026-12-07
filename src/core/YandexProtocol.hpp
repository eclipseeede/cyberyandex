#pragma once

#include "core/Types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yw {

struct AccountStatus {
    std::string uid;
    bool hasPlus{false};
};

struct WaveBatch {
    std::string batchId;
    std::vector<TrackInfo> tracks;
};

struct DownloadInfoEntry {
    std::string codec;
    uint32_t bitrateInKbps{0};
    bool preview{false};
    std::string downloadInfoUrl;
};

struct DownloadXmlManifest {
    std::string host;
    std::string path;
    std::string ts;
    std::string s;
};

std::optional<AccountStatus> ParseAccountStatusJson(std::string_view json);
std::optional<WaveBatch> ParseWaveTracksJson(std::string_view json);
std::vector<std::string> ParseLikedTrackIdsJson(std::string_view json);
std::vector<TrackInfo> ParseTracksListJson(std::string_view json);
std::vector<PlaylistSummary> ParseUserPlaylistsJson(std::string_view json);
std::vector<PlaylistSummary> ParseLikedPlaylistsJson(std::string_view json);
std::vector<TrackInfo> ParsePlaylistTracksJson(std::string_view json);
std::vector<DownloadInfoEntry> ParseDownloadInfoJson(std::string_view json);
std::optional<DownloadInfoEntry> SelectBestMp3Entry(
    const std::vector<DownloadInfoEntry>& entries,
    uint32_t preferredBitrateKbps);
std::optional<DownloadXmlManifest> ParseDownloadManifestXml(std::string_view xml);
std::string ComputeMd5Hex(std::string_view input);
std::string BuildDirectMp3Url(const DownloadXmlManifest& manifest);
std::string BuildFeedbackPayloadJson(
    std::string_view type,
    std::string_view trackIdWithAlbum,
    std::string_view batchId,
    double totalPlayedSeconds,
    std::string_view isoTimestamp);
std::string BuildSettings2PayloadJson(const WaveSettings& settings);
bool IsValidWaveSettings(const WaveSettings& settings);

} // namespace yw
