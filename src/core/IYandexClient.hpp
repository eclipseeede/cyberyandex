#pragma once

#include "core/Types.hpp"
#include "core/YandexProtocol.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yw {

template <typename T>
struct ApiResult {
    std::optional<T> value;
    StatusCode errorStatus{StatusCode::Ready};
    std::string errorMessage;
    int httpStatus{0};
    bool cancelled{false};

    bool Ok() const {
        return value.has_value() && errorStatus == StatusCode::Ready && !cancelled;
    }
};

struct HttpRequest {
    std::string method{"GET"};
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::string contentType;
    uint32_t timeoutMs{8000};
};

struct HttpResponse {
    int statusCode{0};
    std::vector<uint8_t> body;
    bool networkError{false};
    bool cancelled{false};
    std::string errorDetail;
};

class IHttpBackend {
public:
    virtual ~IHttpBackend() = default;
    virtual HttpResponse Send(const HttpRequest& req, const std::atomic<bool>& cancelFlag) = 0;
};

class IYandexClient {
public:
    virtual ~IYandexClient() = default;

    virtual ApiResult<AccountStatus> GetAccountStatus(const std::atomic<bool>& cancel) = 0;
    virtual ApiResult<WaveBatch> FetchWaveTracks(
        std::string_view lastTrackId,
        const std::atomic<bool>& cancel) = 0;
    virtual ApiResult<std::string> ResolveTrackMp3Url(
        std::string_view trackId,
        uint32_t preferredBitrateKbps,
        const std::atomic<bool>& cancel) = 0;
    virtual ApiResult<std::vector<uint8_t>> DownloadMp3Bytes(
        std::string_view url,
        const std::atomic<bool>& cancel) = 0;
    virtual ApiResult<bool> SendFeedback(
        std::string_view type,
        std::string_view trackIdWithAlbum,
        std::string_view batchId,
        double playedSeconds,
        const std::atomic<bool>& cancel) = 0;
    virtual ApiResult<bool> SetTrackLiked(
        std::string_view uid,
        std::string_view trackId,
        bool liked,
        const std::atomic<bool>& cancel) = 0;
    virtual ApiResult<bool> AddTrackDislike(
        std::string_view uid,
        std::string_view trackId,
        const std::atomic<bool>& cancel) = 0;
    virtual ApiResult<bool> UpdateWaveSettings(
        const WaveSettings& settings,
        const std::atomic<bool>& cancel) = 0;

    virtual ApiResult<std::vector<TrackInfo>> GetLikedTracks(
        std::string_view /*uid*/,
        const std::atomic<bool>& /*cancel*/) {
        ApiResult<std::vector<TrackInfo>> r;
        r.value = std::vector<TrackInfo>{};
        return r;
    }

    virtual ApiResult<std::vector<PlaylistSummary>> GetUserPlaylists(
        std::string_view /*uid*/,
        const std::atomic<bool>& /*cancel*/) {
        ApiResult<std::vector<PlaylistSummary>> r;
        r.value = std::vector<PlaylistSummary>{};
        return r;
    }

    virtual ApiResult<std::vector<TrackInfo>> GetPlaylistTracks(
        std::string_view /*uid*/,
        std::string_view /*kind*/,
        const std::atomic<bool>& /*cancel*/) {
        ApiResult<std::vector<TrackInfo>> r;
        r.value = std::vector<TrackInfo>{};
        return r;
    }

    virtual void SetOAuthToken(std::string /*token*/) {}
};

} // namespace yw
