#pragma once

#include "core/IYandexClient.hpp"
#include "core/Logger.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace yw {

class WinHttpBackend final : public IHttpBackend {
public:
    WinHttpBackend();
    ~WinHttpBackend() override;

    WinHttpBackend(const WinHttpBackend&) = delete;
    WinHttpBackend& operator=(const WinHttpBackend&) = delete;

    HttpResponse Send(const HttpRequest& req, const std::atomic<bool>& cancelFlag) override;

private:
    struct SessionState;
    std::unique_ptr<SessionState> session_;
};

class YandexMusicClient final : public IYandexClient {
public:
    explicit YandexMusicClient(
        std::string oauthToken,
        std::shared_ptr<IHttpBackend> backend = nullptr,
        Logger* logger = nullptr);

    ~YandexMusicClient() override = default;

    YandexMusicClient(const YandexMusicClient&) = delete;
    YandexMusicClient& operator=(const YandexMusicClient&) = delete;

    ApiResult<AccountStatus> GetAccountStatus(const std::atomic<bool>& cancel) override;
    ApiResult<WaveBatch> FetchWaveTracks(
        std::string_view lastTrackId,
        const std::atomic<bool>& cancel) override;
    ApiResult<std::string> ResolveTrackMp3Url(
        std::string_view trackId,
        uint32_t preferredBitrateKbps,
        const std::atomic<bool>& cancel) override;
    ApiResult<std::vector<uint8_t>> DownloadMp3Bytes(
        std::string_view url,
        const std::atomic<bool>& cancel) override;
    ApiResult<bool> SendFeedback(
        std::string_view type,
        std::string_view trackIdWithAlbum,
        std::string_view batchId,
        double playedSeconds,
        const std::atomic<bool>& cancel) override;
    ApiResult<bool> SetTrackLiked(
        std::string_view uid,
        std::string_view trackId,
        bool liked,
        const std::atomic<bool>& cancel) override;
    ApiResult<bool> AddTrackDislike(
        std::string_view uid,
        std::string_view trackId,
        const std::atomic<bool>& cancel) override;
    ApiResult<bool> UpdateWaveSettings(
        const WaveSettings& settings,
        const std::atomic<bool>& cancel) override;

    ApiResult<std::vector<TrackInfo>> GetLikedTracks(
        std::string_view uid,
        const std::atomic<bool>& cancel) override;

    ApiResult<std::vector<PlaylistSummary>> GetUserPlaylists(
        std::string_view uid,
        const std::atomic<bool>& cancel) override;

    ApiResult<std::vector<TrackInfo>> GetPlaylistTracks(
        std::string_view uid,
        std::string_view kind,
        const std::atomic<bool>& cancel) override;

    void SetOAuthToken(std::string token) override;

private:
    HttpResponse ExecuteBackendRequest(
        const HttpRequest& req,
        const std::atomic<bool>& cancel) const;

    ApiResult<bool> PostApiBool(
        std::string url,
        std::string contentType,
        std::string body,
        std::string_view endpointLabel,
        const std::atomic<bool>& cancel);

    ApiResult<bool> PostUserTrackAction(
        std::string_view uid,
        std::string_view trackId,
        std::string_view actionPath,
        std::string_view endpointLabel,
        const std::atomic<bool>& cancel);

    std::vector<std::pair<std::string, std::string>> BuildApiHeaders() const;

    void LogWarn(std::string_view message) const;

    mutable std::mutex tokenMutex_;
    std::string oauthToken_;
    std::shared_ptr<IHttpBackend> backend_;
    Logger* logger_{nullptr};
};

} // namespace yw
