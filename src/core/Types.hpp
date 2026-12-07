#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace yw {

enum class StatusCode : int32_t {
    Ready = 0,
    Loading = 1,
    MissingToken = 2,
    AuthError = 3,
    NetworkError = 4,
    Paused = 5,
};

struct WaveSettings {
    std::string moodEnergy{"all"};
    std::string diversity{"default"};
    std::string language{"any"};

    bool operator==(const WaveSettings&) const = default;
};

struct TrackInfo {
    std::string id;
    std::string albumId;
    std::string title;
    std::string artist;
    uint32_t durationMs{0};
    bool liked{false};
    bool disliked{false};

    bool operator==(const TrackInfo&) const = default;
};

struct PlaylistSummary {
    std::string ownerUid;
    std::string kind;
    std::string title;
    int32_t trackCount{0};

    bool operator==(const PlaylistSummary&) const = default;
};

struct StateSnapshot {
    uint64_t revision{0};
    TrackInfo track;
    WaveSettings settings;
    StatusCode status{StatusCode::Loading};
    std::string errorMessage;
    bool stationActive{false};
    std::vector<TrackInfo> upcomingTracks;
    bool canGoPrevious{false};
    uint32_t preferredBitrateKbps{192};
    std::string sourceType{"wave"};
    std::string playlistKind;
    std::string playlistTitle;
    std::vector<PlaylistSummary> playlists;
};

} // namespace yw
