#pragma once

#include "core/AudioStreamServer.hpp"
#include "core/Config.hpp"
#include "core/IYandexClient.hpp"
#include "core/Logger.hpp"
#include "core/Mp3FrameSanitizer.hpp"
#include "core/Types.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace yw {

class WaveController {
public:
    WaveController(
        Config config,
        std::unique_ptr<IYandexClient> client,
        AudioStreamServer& streamServer,
        Logger* logger = nullptr,
        std::chrono::milliseconds skipDebounceWindow = std::chrono::milliseconds(350));
    ~WaveController();

    WaveController(const WaveController&) = delete;
    WaveController& operator=(const WaveController&) = delete;

    void Start();
    void Stop();

    StateSnapshot GetSnapshot() const;

    void RequestSkip();
    void RequestPrevious();
    void RequestPlayQueuedTrack(int32_t index);
    void RequestToggleLike();
    void RequestDislike();
    void RequestSetWaveSettings(const WaveSettings& settings);
    void RequestSetSource(
        std::string sourceType,
        std::string playlistKind = {},
        std::string playlistTitle = {},
        std::string playlistOwnerUid = {});
    void RequestSelectPlaylistByIndex(int32_t index);
    void ToggleBitrate();
    void SetStationActive(bool active);
    void ToggleUserPause();
    bool IsUserPaused() const;
    void RequestReconnect();
    void UpdateToken(std::string newToken);
    void SetConfigPath(std::filesystem::path path);
    bool GetCombatRadioSaved() const;
    void SetCombatRadioSaved(bool enabled);
    bool HasToken() const;
    std::string GetMaskedToken() const;
    double GetTrackElapsedSeconds() const;

private:
    enum class CommandType {
        Skip,
        Previous,
        PlayQueued,
        ToggleLike,
        Dislike,
        SetWaveSettings,
        SetSource,
        TrackEnded,
    };

    struct Command {
        CommandType type{CommandType::Skip};
        uint64_t trackGeneration{0};
        std::string trackId;
        bool desiredLiked{false};
        bool previousLiked{false};
        WaveSettings settings;
        uint64_t requestSeq{0};
        int32_t queueIndex{-1};
        std::string sourceType;
        std::string playlistOwnerUid;
        std::string playlistKind;
        std::string playlistTitle;
    };

    struct QueuedTrack {
        TrackInfo info;
        std::string batchId;
        std::shared_ptr<const SanitizedTrack> audio;
    };

    enum class DownloadOutcome {
        Loaded,
        CorruptAudio,
        NetworkError,
        AuthError,
        Cancelled,
    };

    struct TrackDownloadResult {
        DownloadOutcome outcome{DownloadOutcome::NetworkError};
        std::shared_ptr<const SanitizedTrack> audio;
        std::string errorMessage;
    };

    struct CallbackGate {
        std::mutex mutex;
        bool alive{true};
        WaveController* owner{nullptr};
    };

    void WorkerLoop();
    bool InitializeSession();
    void ProcessCommand(const Command& cmd);
    void HandleSkip(const Command& cmd);
    void HandlePrevious();
    void HandlePlayQueued(const Command& cmd);
    void HandleDislike(const Command& cmd);
    void HandleToggleLike(const Command& cmd);
    void HandleSetWaveSettings(const Command& cmd);
    void HandleSetSource(const Command& cmd);
    void HandleTrackEnded(const Command& cmd);

    bool AdvanceToNextTrack();
    bool LoadTrackOntoServer(const QueuedTrack& item, const std::shared_ptr<const SanitizedTrack>& audio);
    void PushCurrentToHistory();
    void RefillQueueIfNeeded();
    void PrefetchNextTrack();
    DownloadOutcome FetchBatchIntoQueue(std::string_view lastTrackId, bool resetQueue);
    DownloadOutcome LoadActiveSourceIntoQueue(bool resetQueue);
    void FetchUserPlaylistsOnce();
    void PersistPreferences();
    TrackDownloadResult DownloadAndSanitizeTrack(const TrackInfo& track);

    void NotifyTrackEnded(uint64_t trackGen);
    bool ShouldCancel() const;
    void WaitWithBackoff();
    void ResetBackoff();
    bool SendFeedbackChecked(
        std::string_view type,
        std::string_view trackIdWithAlbum,
        std::string_view batchId,
        double playedSeconds,
        bool& outAuthError);

    void SetAuthErrorState(std::string_view message);
    void SetNetworkErrorState(std::string_view message);
    void PublishLoadedTrack(const TrackInfo& track);
    void PublishQueueSnapshot();
    void ClearTransientNetworkError();
    StatusCode ComputeActiveOrPausedStatus(bool stationActive) const;

    void LogInfo(std::string_view msg) const;
    void LogWarn(std::string_view msg) const;
    void LogError(std::string_view msg) const;

    Config config_;
    std::unique_ptr<IYandexClient> client_;
    AudioStreamServer& streamServer_;
    Logger* logger_{nullptr};
    std::chrono::milliseconds skipDebounceWindow_;

    std::mutex lifecycleMutex_;
    std::mutex pauseMutex_;
    mutable std::mutex stateMutex_;
    std::mutex queueMutex_;
    std::condition_variable cv_;

    std::atomic<bool> cancelFlag_{false};
    bool stopRequested_{false};
    bool inBackoffWait_{false};
    bool retryWakeRequested_{false};
    bool reconnectRequested_{false};
    std::deque<Command> commands_;
    bool skipPending_{false};
    bool dislikePending_{false};
    bool hasLastSkipTime_{false};
    uint64_t debouncedTrackGeneration_{0};
    std::string debouncedTrackId_;
    std::chrono::steady_clock::time_point lastSkipAcceptedAt_{};

    StateSnapshot snapshot_;
    bool hasLoadedTrack_{false};
    bool userPaused_{false};
    bool confirmedLiked_{false};
    uint64_t snapshotGeneration_{0};
    uint64_t latestLikeSeq_{0};
    uint64_t latestSettingsSeq_{0};

    std::shared_ptr<CallbackGate> callbackGate_;
    std::thread workerThread_;

    // Worker-thread-only session state:
    std::string uid_;
    bool sessionInitialized_{false};
    bool needsRecovery_{false};
    bool authFailed_{false};
    std::deque<QueuedTrack> queue_;
    std::deque<QueuedTrack> history_;
    QueuedTrack currentTrack_;
    bool hasCurrentTrack_{false};
    uint64_t trackGeneration_{0};
    std::string lastFetchedTrackId_;
    std::string lastSkippedTrackId_;
    std::string lastDislikedTrackId_;
    WaveSettings confirmedSettings_;
    std::string activeSourceType_{"wave"};
    std::string activePlaylistOwnerUid_;
    std::string activePlaylistKind_;
    std::string activePlaylistTitle_;
    bool playlistsFetched_{false};
    std::filesystem::path configPath_;
    std::chrono::milliseconds currentBackoff_{std::chrono::milliseconds(200)};
};

} // namespace yw
