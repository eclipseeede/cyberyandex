#include "core/WaveController.hpp"

#include "core/YandexProtocol.hpp"

#include <algorithm>
#include <random>
#include <utility>

namespace yw {
namespace {

constexpr std::string_view kErrMissingToken = "Нужен OAuth-токен в config.json";
constexpr std::string_view kErrAuthDefault = "Токен недействителен или истёк";
constexpr std::string_view kErrNetworkDefault = "Нет связи с Яндекс Музыкой";

constexpr std::chrono::milliseconds kInitialBackoff{200};
constexpr std::chrono::milliseconds kMaxBackoff{30000};
constexpr size_t kQueueRefillThreshold = 2;
constexpr size_t kMaxConsecutiveTrackFailures = 5;

std::string FormatTrackIdWithAlbum(const TrackInfo& track) {
    if (track.albumId.empty()) {
        return track.id;
    }
    return track.id + ":" + track.albumId;
}

std::string ResolveErrorText(std::string_view candidate, std::string_view fallback) {
    return candidate.empty() ? std::string(fallback) : std::string(candidate);
}

bool IsFatalStationStatus(StatusCode status) {
    return status == StatusCode::AuthError || status == StatusCode::MissingToken;
}

} // namespace

WaveController::WaveController(
    Config config,
    std::unique_ptr<IYandexClient> client,
    AudioStreamServer& streamServer,
    Logger* logger,
    std::chrono::milliseconds skipDebounceWindow)
    : config_(std::move(config)),
      client_(std::move(client)),
      streamServer_(streamServer),
      logger_(logger),
      skipDebounceWindow_(std::max(std::chrono::milliseconds(0), skipDebounceWindow)) {
    if (IsValidWaveSettings(config_.defaultWaveSettings)) {
        snapshot_.settings = config_.defaultWaveSettings;
        confirmedSettings_ = config_.defaultWaveSettings;
    }
    snapshot_.preferredBitrateKbps = config_.preferredBitrateKbps;
    activeSourceType_ = (config_.sourceType == "likes" || config_.sourceType == "playlist")
                            ? config_.sourceType
                            : "wave";
    activePlaylistOwnerUid_ = config_.playlistOwnerUid;
    activePlaylistKind_ = config_.playlistKind;
    activePlaylistTitle_ = config_.playlistTitle;
    snapshot_.sourceType = activeSourceType_;
    snapshot_.playlistKind = activePlaylistKind_;
    snapshot_.playlistTitle = activePlaylistTitle_;
}

WaveController::~WaveController() {
    Stop();
}

void WaveController::Start() {
    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex_);
    if (workerThread_.joinable()) {
        return;
    }

    if (config_.pauseWhenInactive) {
        std::lock_guard<std::mutex> pauseLock(pauseMutex_);
        bool shouldPause = false;
        {
            std::lock_guard<std::mutex> stateLock(stateMutex_);
            shouldPause = userPaused_ || !snapshot_.stationActive;
        }
        streamServer_.SetPaused(shouldPause);
    }

    bool tokenEmpty = false;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        tokenEmpty = config_.oauthToken.empty();
        if (tokenEmpty) {
            snapshot_.status = StatusCode::MissingToken;
            snapshot_.errorMessage = std::string(kErrMissingToken);
            ++snapshot_.revision;
        }
    }
    if (tokenEmpty) {
        return;
    }

    if (!client_) {
        LogError("WaveController started without IYandexClient");
        SetNetworkErrorState(kErrNetworkDefault);
        return;
    }

    cancelFlag_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        stopRequested_ = false;
        inBackoffWait_ = false;
        retryWakeRequested_ = false;
        reconnectRequested_ = false;
        commands_.clear();
        skipPending_ = false;
        dislikePending_ = false;
        hasLastSkipTime_ = false;
        debouncedTrackGeneration_ = 0;
        debouncedTrackId_.clear();
    }
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        snapshot_.status = StatusCode::Loading;
        snapshot_.errorMessage.clear();
        hasLoadedTrack_ = false;
        confirmedLiked_ = false;
        snapshotGeneration_ = 0;
        ++snapshot_.revision;
    }

    uid_.clear();
    sessionInitialized_ = false;
    needsRecovery_ = false;
    authFailed_ = false;
    playlistsFetched_ = false;
    queue_.clear();
    history_.clear();
    currentTrack_ = {};
    hasCurrentTrack_ = false;
    trackGeneration_ = 0;
    lastFetchedTrackId_.clear();
    lastSkippedTrackId_.clear();
    lastDislikedTrackId_.clear();
    if (IsValidWaveSettings(config_.defaultWaveSettings)) {
        confirmedSettings_ = config_.defaultWaveSettings;
    } else {
        confirmedSettings_ = WaveSettings{};
    }
    ResetBackoff();

    auto gate = std::make_shared<CallbackGate>();
    gate->alive = true;
    gate->owner = this;
    callbackGate_ = gate;

    workerThread_ = std::thread(&WaveController::WorkerLoop, this);
}

void WaveController::Stop() {
    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex_);

    if (callbackGate_) {
        std::lock_guard<std::mutex> gateLock(callbackGate_->mutex);
        callbackGate_->alive = false;
        callbackGate_->owner = nullptr;
    }

    cancelFlag_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        stopRequested_ = true;
    }
    cv_.notify_all();

    if (workerThread_.joinable()) {
        workerThread_.join();
    }

    streamServer_.LoadTrack(nullptr, nullptr);
    callbackGate_.reset();
}

StateSnapshot WaveController::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return snapshot_;
}

void WaveController::RequestSkip() {
    if (ShouldCancel()) {
        return;
    }

    uint64_t expectedGen = 0;
    std::string expectedTrackId;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (!hasLoadedTrack_ || IsFatalStationStatus(snapshot_.status)) {
            return;
        }
        expectedGen = snapshotGeneration_;
        expectedTrackId = snapshot_.track.id;
    }

    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_ || skipPending_) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (hasLastSkipTime_ &&
            debouncedTrackGeneration_ == expectedGen &&
            debouncedTrackId_ == expectedTrackId &&
            (now - lastSkipAcceptedAt_) < skipDebounceWindow_) {
            return;
        }
        skipPending_ = true;
        hasLastSkipTime_ = true;
        debouncedTrackGeneration_ = expectedGen;
        debouncedTrackId_ = std::move(expectedTrackId);
        lastSkipAcceptedAt_ = now;
        if (inBackoffWait_) {
            retryWakeRequested_ = true;
        }
        commands_.push_back(Command{CommandType::Skip, expectedGen});
    }
    cv_.notify_one();
}

void WaveController::RequestPrevious() {
    if (ShouldCancel()) {
        return;
    }
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (!snapshot_.canGoPrevious || IsFatalStationStatus(snapshot_.status)) {
            return;
        }
    }
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        if (inBackoffWait_) {
            retryWakeRequested_ = true;
        }
        commands_.push_back(Command{CommandType::Previous});
    }
    cv_.notify_one();
}

void WaveController::RequestPlayQueuedTrack(int32_t index) {
    if (ShouldCancel() || index < 0) {
        return;
    }
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (IsFatalStationStatus(snapshot_.status)) {
            return;
        }
    }
    Command cmd;
    cmd.type = CommandType::PlayQueued;
    cmd.queueIndex = index;
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        if (inBackoffWait_) {
            retryWakeRequested_ = true;
        }
        commands_.push_back(std::move(cmd));
    }
    cv_.notify_one();
}

void WaveController::RequestToggleLike() {
    if (ShouldCancel()) {
        return;
    }

    Command cmd;
    cmd.type = CommandType::ToggleLike;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (!hasLoadedTrack_ ||
            snapshot_.track.id.empty() ||
            IsFatalStationStatus(snapshot_.status)) {
            return;
        }
        cmd.trackGeneration = snapshotGeneration_;
        cmd.trackId = snapshot_.track.id;
        cmd.previousLiked = snapshot_.track.liked;
        cmd.desiredLiked = !snapshot_.track.liked;
        cmd.requestSeq = ++latestLikeSeq_;
        snapshot_.track.liked = cmd.desiredLiked;
        if (cmd.desiredLiked) {
            snapshot_.track.disliked = false;
        }
        ++snapshot_.revision;
    }

    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        commands_.push_back(std::move(cmd));
    }
    cv_.notify_one();
}

void WaveController::RequestDislike() {
    if (ShouldCancel()) {
        return;
    }

    Command cmd;
    cmd.type = CommandType::Dislike;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (!hasLoadedTrack_ ||
            snapshot_.track.id.empty() ||
            IsFatalStationStatus(snapshot_.status)) {
            return;
        }
        cmd.trackGeneration = snapshotGeneration_;
        cmd.trackId = snapshot_.track.id;
        snapshot_.track.disliked = true;
        snapshot_.track.liked = false;
        ++snapshot_.revision;
    }

    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_ || dislikePending_) {
            return;
        }
        dislikePending_ = true;
        if (inBackoffWait_) {
            retryWakeRequested_ = true;
        }
        commands_.push_back(std::move(cmd));
    }
    cv_.notify_one();
}

void WaveController::RequestSetWaveSettings(const WaveSettings& settings) {
    if (ShouldCancel()) {
        return;
    }
    if (!IsValidWaveSettings(settings)) {
        LogWarn("WaveController rejected invalid WaveSettings");
        return;
    }

    Command cmd;
    cmd.type = CommandType::SetWaveSettings;
    cmd.settings = settings;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (IsFatalStationStatus(snapshot_.status)) {
            return;
        }
        cmd.requestSeq = ++latestSettingsSeq_;
        snapshot_.settings = settings;
        ++snapshot_.revision;
    }

    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        if (inBackoffWait_) {
            retryWakeRequested_ = true;
        }
        commands_.push_back(std::move(cmd));
    }
    cv_.notify_one();
}

void WaveController::RequestSetSource(
    std::string sourceType,
    std::string playlistKind,
    std::string playlistTitle,
    std::string playlistOwnerUid) {
    if (ShouldCancel()) {
        return;
    }
    if (sourceType != "wave" && sourceType != "likes" && sourceType != "playlist") {
        return;
    }
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (IsFatalStationStatus(snapshot_.status)) {
            return;
        }
        config_.sourceType = sourceType;
        config_.playlistOwnerUid = playlistOwnerUid;
        config_.playlistKind = playlistKind;
        config_.playlistTitle = playlistTitle;
        snapshot_.sourceType = sourceType;
        snapshot_.playlistKind = playlistKind;
        snapshot_.playlistTitle = playlistTitle;
        ++snapshot_.revision;
    }
    PersistPreferences();

    Command cmd;
    cmd.type = CommandType::SetSource;
    cmd.sourceType = std::move(sourceType);
    cmd.playlistOwnerUid = std::move(playlistOwnerUid);
    cmd.playlistKind = std::move(playlistKind);
    cmd.playlistTitle = std::move(playlistTitle);
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        if (inBackoffWait_) {
            retryWakeRequested_ = true;
        }
        commands_.push_back(std::move(cmd));
    }
    cv_.notify_one();
}

void WaveController::RequestSelectPlaylistByIndex(int32_t index) {
    if (index < 0) {
        return;
    }
    std::string ownerUid;
    std::string kind;
    std::string title;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        const size_t idx = static_cast<size_t>(index);
        if (idx >= snapshot_.playlists.size()) {
            return;
        }
        ownerUid = snapshot_.playlists[idx].ownerUid;
        kind = snapshot_.playlists[idx].kind;
        title = snapshot_.playlists[idx].title;
    }
    RequestSetSource("playlist", std::move(kind), std::move(title), std::move(ownerUid));
}

void WaveController::ToggleBitrate() {
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        config_.preferredBitrateKbps = (config_.preferredBitrateKbps >= 320) ? 192u : 320u;
        snapshot_.preferredBitrateKbps = config_.preferredBitrateKbps;
        ++snapshot_.revision;
    }
    PersistPreferences();
}

void WaveController::SetConfigPath(std::filesystem::path path) {
    std::lock_guard<std::mutex> stateLock(stateMutex_);
    configPath_ = std::move(path);
}

bool WaveController::GetCombatRadioSaved() const {
    std::lock_guard<std::mutex> stateLock(stateMutex_);
    return config_.combatRadioMode;
}

void WaveController::SetCombatRadioSaved(bool enabled) {
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (config_.combatRadioMode == enabled) {
            return;
        }
        config_.combatRadioMode = enabled;
    }
    PersistPreferences();
}

void WaveController::PersistPreferences() {
    std::filesystem::path pathCopy;
    Config cfgCopy;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (configPath_.empty()) {
            return;
        }
        pathCopy = configPath_;
        cfgCopy = config_;
    }
    std::string err;
    if (!SaveUserPreferencesToFile(pathCopy, cfgCopy, err)) {
        LogWarn("WaveController failed to persist preferences: " + err);
    }
}

void WaveController::SetStationActive(bool active) {
    std::lock_guard<std::mutex> pauseLock(pauseMutex_);
    bool shouldPause = false;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        const StatusCode targetLoadedStatus = ComputeActiveOrPausedStatus(active);
        const bool statusNeedsSync =
            hasLoadedTrack_ &&
            (snapshot_.status == StatusCode::Ready || snapshot_.status == StatusCode::Paused) &&
            snapshot_.status != targetLoadedStatus;
        if (snapshot_.stationActive != active || statusNeedsSync) {
            snapshot_.stationActive = active;
            if (hasLoadedTrack_ &&
                (snapshot_.status == StatusCode::Ready || snapshot_.status == StatusCode::Paused)) {
                snapshot_.status = targetLoadedStatus;
            }
            ++snapshot_.revision;
        }
        shouldPause = userPaused_ || (config_.pauseWhenInactive && !snapshot_.stationActive);
    }
    streamServer_.SetPaused(shouldPause);
}

void WaveController::ToggleUserPause() {
    std::lock_guard<std::mutex> pauseLock(pauseMutex_);
    bool shouldPause = false;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        userPaused_ = !userPaused_;
        const StatusCode targetLoadedStatus = ComputeActiveOrPausedStatus(snapshot_.stationActive);
        if (hasLoadedTrack_ &&
            (snapshot_.status == StatusCode::Ready || snapshot_.status == StatusCode::Paused)) {
            snapshot_.status = targetLoadedStatus;
        }
        ++snapshot_.revision;
        shouldPause = userPaused_ || (config_.pauseWhenInactive && !snapshot_.stationActive);
    }
    streamServer_.SetPaused(shouldPause);
}

bool WaveController::IsUserPaused() const {
    std::lock_guard<std::mutex> stateLock(stateMutex_);
    return userPaused_;
}

void WaveController::RequestReconnect() {
    if (ShouldCancel()) {
        return;
    }
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (config_.oauthToken.empty()) {
            snapshot_.status = StatusCode::MissingToken;
            snapshot_.errorMessage = std::string(kErrMissingToken);
            ++snapshot_.revision;
            return;
        }
        snapshot_.status = StatusCode::Loading;
        snapshot_.errorMessage.clear();
        ++snapshot_.revision;
    }
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        reconnectRequested_ = true;
        retryWakeRequested_ = true;
    }
    cv_.notify_one();
}

void WaveController::UpdateToken(std::string newToken) {
    bool needStart = false;
    {
        std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex_);
        {
            std::lock_guard<std::mutex> stateLock(stateMutex_);
            config_.oauthToken = newToken;
            if (config_.oauthToken.empty()) {
                snapshot_.status = StatusCode::MissingToken;
                snapshot_.errorMessage = std::string(kErrMissingToken);
            } else {
                snapshot_.status = StatusCode::Loading;
                snapshot_.errorMessage.clear();
            }
            ++snapshot_.revision;
        }
        if (client_) {
            client_->SetOAuthToken(std::move(newToken));
        }

        if (workerThread_.joinable()) {
            std::lock_guard<std::mutex> queueLock(queueMutex_);
            if (!stopRequested_) {
                reconnectRequested_ = true;
                retryWakeRequested_ = true;
            }
            cv_.notify_one();
        } else {
            needStart = true;
        }
    }
    if (needStart) {
        Start();
    }
}

bool WaveController::HasToken() const {
    std::lock_guard<std::mutex> stateLock(stateMutex_);
    return !config_.oauthToken.empty();
}

std::string WaveController::GetMaskedToken() const {
    std::lock_guard<std::mutex> stateLock(stateMutex_);
    return MaskOAuthToken(config_.oauthToken);
}

double WaveController::GetTrackElapsedSeconds() const {
    return streamServer_.CurrentPlayedSeconds();
}

void WaveController::NotifyTrackEnded(uint64_t trackGen) {
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (stopRequested_) {
            return;
        }
        commands_.push_back(Command{CommandType::TrackEnded, trackGen});
    }
    cv_.notify_one();
}

bool WaveController::ShouldCancel() const {
    return cancelFlag_.load(std::memory_order_acquire);
}

void WaveController::ResetBackoff() {
    currentBackoff_ = kInitialBackoff;
}

void WaveController::WaitWithBackoff() {
    const auto delay = currentBackoff_;
    currentBackoff_ = std::min(kMaxBackoff, currentBackoff_ * 2);

    std::unique_lock<std::mutex> queueLock(queueMutex_);
    inBackoffWait_ = true;
    retryWakeRequested_ = false;
    cv_.wait_for(queueLock, delay, [&]() {
        return stopRequested_ || retryWakeRequested_ || reconnectRequested_ || !commands_.empty();
    });
    inBackoffWait_ = false;
    retryWakeRequested_ = false;
}

bool WaveController::SendFeedbackChecked(
    std::string_view type,
    std::string_view trackIdWithAlbum,
    std::string_view batchId,
    double playedSeconds,
    bool& outAuthError) {
    outAuthError = false;
    const auto res =
        client_->SendFeedback(type, trackIdWithAlbum, batchId, playedSeconds, cancelFlag_);
    if (res.cancelled || ShouldCancel()) {
        return false;
    }
    if (!res.Ok()) {
        if (res.errorStatus == StatusCode::AuthError) {
            outAuthError = true;
            SetAuthErrorState(res.errorMessage);
            return false;
        }
        LogWarn(std::string("WaveController failed to send feedback: ") + std::string(type));
    }
    return true;
}

void WaveController::WorkerLoop() {
    try {
        while (true) {
            if (ShouldCancel()) {
                break;
            }

            {
                std::lock_guard<std::mutex> queueLock(queueMutex_);
                if (reconnectRequested_) {
                    reconnectRequested_ = false;
                    authFailed_ = false;
                    sessionInitialized_ = false;
                    needsRecovery_ = false;
                    uid_.clear();
                    playlistsFetched_ = false;
                    queue_.clear();
                    history_.clear();
                    commands_.clear();
                    skipPending_ = false;
                    dislikePending_ = false;
                    ResetBackoff();
                }
            }
            if (!sessionInitialized_ && queue_.empty()) {
                PublishQueueSnapshot();
            }

            if (authFailed_) {
                std::unique_lock<std::mutex> queueLock(queueMutex_);
                cv_.wait(queueLock, [&]() { return stopRequested_ || reconnectRequested_; });
                if (stopRequested_) {
                    break;
                }
                continue;
            }

            if (!sessionInitialized_) {
                if (!InitializeSession()) {
                    if (ShouldCancel() || authFailed_) {
                        continue;
                    }
                    WaitWithBackoff();
                    continue;
                }
                ResetBackoff();
                PrefetchNextTrack();
            }

            if (needsRecovery_) {
                WaitWithBackoff();
                if (ShouldCancel()) {
                    break;
                }
                {
                    std::unique_lock<std::mutex> queueLock(queueMutex_);
                    while (!commands_.empty() && !ShouldCancel() && !authFailed_) {
                        Command pendingCmd = std::move(commands_.front());
                        commands_.pop_front();
                        queueLock.unlock();
                        ProcessCommand(pendingCmd);
                        queueLock.lock();
                    }
                }
                if (!ShouldCancel() && !authFailed_ && needsRecovery_) {
                    if (AdvanceToNextTrack()) {
                        needsRecovery_ = false;
                        ResetBackoff();
                        RefillQueueIfNeeded();
                        PrefetchNextTrack();
                    }
                }
                continue;
            }

            Command cmd;
            bool hasCmd = false;
            {
                std::unique_lock<std::mutex> queueLock(queueMutex_);
                cv_.wait(queueLock, [&]() {
                    return stopRequested_ || reconnectRequested_ || !commands_.empty();
                });
                if (stopRequested_) {
                    break;
                }
                if (reconnectRequested_) {
                    continue;
                }
                if (!commands_.empty()) {
                    cmd = std::move(commands_.front());
                    commands_.pop_front();
                    hasCmd = true;
                }
            }

            if (hasCmd) {
                ProcessCommand(cmd);
            }
        }
    } catch (const std::exception& e) {
        LogError(std::string("WaveController worker exception: ") + e.what());
    } catch (...) {
        LogError("WaveController worker unknown exception");
    }
}

bool WaveController::InitializeSession() {
    if (uid_.empty()) {
        const auto statusRes = client_->GetAccountStatus(cancelFlag_);
        if (statusRes.cancelled || ShouldCancel()) {
            return false;
        }
        if (!statusRes.Ok()) {
            if (statusRes.errorStatus == StatusCode::AuthError) {
                SetAuthErrorState(statusRes.errorMessage);
                return false;
            }
            SetNetworkErrorState(statusRes.errorMessage);
            return false;
        }
        uid_ = statusRes.value->uid;
    }

    FetchUserPlaylistsOnce();

    if (activeSourceType_ == "wave" &&
        IsValidWaveSettings(confirmedSettings_) &&
        !(confirmedSettings_ == WaveSettings{})) {
        (void)client_->UpdateWaveSettings(confirmedSettings_, cancelFlag_);
    }

    if (queue_.empty()) {
        const DownloadOutcome batchOutcome = LoadActiveSourceIntoQueue(true);
        if (batchOutcome != DownloadOutcome::Loaded) {
            return false;
        }

        if (activeSourceType_ == "wave" && !queue_.empty()) {
            const std::string initialBatchId = queue_.front().batchId;
            bool authErr = false;
            if (!SendFeedbackChecked("radioStarted", "", initialBatchId, 0.0, authErr)) {
                return false;
            }
        }
    }

    if (!AdvanceToNextTrack()) {
        return false;
    }

    sessionInitialized_ = true;
    return true;
}

void WaveController::ProcessCommand(const Command& cmd) {
    switch (cmd.type) {
    case CommandType::Skip:
        HandleSkip(cmd);
        break;
    case CommandType::Previous:
        HandlePrevious();
        break;
    case CommandType::PlayQueued:
        HandlePlayQueued(cmd);
        break;
    case CommandType::Dislike:
        HandleDislike(cmd);
        break;
    case CommandType::ToggleLike:
        HandleToggleLike(cmd);
        break;
    case CommandType::SetWaveSettings:
        HandleSetWaveSettings(cmd);
        break;
    case CommandType::SetSource:
        HandleSetSource(cmd);
        break;
    case CommandType::TrackEnded:
        HandleTrackEnded(cmd);
        break;
    }
}

void WaveController::HandleSkip(const Command& cmd) {
    if (hasCurrentTrack_ && cmd.trackGeneration == trackGeneration_) {
        if (currentTrack_.info.id != lastSkippedTrackId_) {
            lastSkippedTrackId_ = currentTrack_.info.id;
            const double playedSec = streamServer_.CurrentPlayedSeconds();
            bool authErr = false;
            if (!SendFeedbackChecked(
                    "skip",
                    FormatTrackIdWithAlbum(currentTrack_.info),
                    currentTrack_.batchId,
                    playedSec,
                    authErr)) {
                std::lock_guard<std::mutex> queueLock(queueMutex_);
                skipPending_ = false;
                return;
            }
        }

        PushCurrentToHistory();
        hasCurrentTrack_ = false;
        const bool advanced = AdvanceToNextTrack();
        {
            std::lock_guard<std::mutex> queueLock(queueMutex_);
            skipPending_ = false;
        }
        if (advanced) {
            needsRecovery_ = false;
            RefillQueueIfNeeded();
            PrefetchNextTrack();
        } else if (!ShouldCancel() && !authFailed_) {
            needsRecovery_ = true;
        }
        return;
    }

    std::lock_guard<std::mutex> queueLock(queueMutex_);
    skipPending_ = false;
}

void WaveController::PushCurrentToHistory() {
    if (!hasCurrentTrack_ || currentTrack_.info.id.empty()) {
        return;
    }
    constexpr size_t kMaxHistory = 10;
    constexpr size_t kKeepAudioCount = 3;
    QueuedTrack entry = currentTrack_;
    history_.push_back(std::move(entry));
    while (history_.size() > kMaxHistory) {
        history_.pop_front();
    }
    if (history_.size() > kKeepAudioCount) {
        for (size_t i = 0; i + kKeepAudioCount < history_.size(); ++i) {
            history_[i].audio.reset();
        }
    }
}

void WaveController::HandlePrevious() {
    if (history_.empty()) {
        return;
    }
    QueuedTrack prev = std::move(history_.back());
    history_.pop_back();

    if (hasCurrentTrack_ && !currentTrack_.info.id.empty()) {
        queue_.push_front(currentTrack_);
    }

    std::shared_ptr<const SanitizedTrack> audio = prev.audio;
    if (!audio) {
        const TrackDownloadResult dl = DownloadAndSanitizeTrack(prev.info);
        if (dl.outcome == DownloadOutcome::Cancelled) {
            return;
        }
        if (dl.outcome == DownloadOutcome::AuthError) {
            SetAuthErrorState(dl.errorMessage);
            return;
        }
        if (dl.outcome != DownloadOutcome::Loaded) {
            SetNetworkErrorState(dl.errorMessage);
            PublishQueueSnapshot();
            return;
        }
        audio = dl.audio;
        prev.audio = audio;
    }

    hasCurrentTrack_ = false;
    LoadTrackOntoServer(prev, audio);
}

void WaveController::HandlePlayQueued(const Command& cmd) {
    if (cmd.queueIndex < 0 || static_cast<size_t>(cmd.queueIndex) >= queue_.size()) {
        return;
    }

    if (hasCurrentTrack_ && currentTrack_.info.id != lastSkippedTrackId_) {
        lastSkippedTrackId_ = currentTrack_.info.id;
        const double playedSec = streamServer_.CurrentPlayedSeconds();
        bool authErr = false;
        if (!SendFeedbackChecked(
                "skip",
                FormatTrackIdWithAlbum(currentTrack_.info),
                currentTrack_.batchId,
                playedSec,
                authErr)) {
            return;
        }
    }

    PushCurrentToHistory();
    for (int32_t i = 0; i < cmd.queueIndex && !queue_.empty(); ++i) {
        queue_.pop_front();
    }
    PublishQueueSnapshot();

    hasCurrentTrack_ = false;
    if (AdvanceToNextTrack()) {
        needsRecovery_ = false;
        RefillQueueIfNeeded();
        PrefetchNextTrack();
    } else if (!ShouldCancel() && !authFailed_) {
        needsRecovery_ = true;
    }
}

void WaveController::HandleDislike(const Command& cmd) {
    if (hasCurrentTrack_ && cmd.trackGeneration == trackGeneration_) {
        if (currentTrack_.info.id != lastDislikedTrackId_) {
            lastDislikedTrackId_ = currentTrack_.info.id;
            const auto dislikeRes =
                client_->AddTrackDislike(uid_, currentTrack_.info.id, cancelFlag_);
            if (dislikeRes.cancelled || ShouldCancel()) {
                std::lock_guard<std::mutex> queueLock(queueMutex_);
                dislikePending_ = false;
                return;
            }
            if (!dislikeRes.Ok()) {
                if (dislikeRes.errorStatus == StatusCode::AuthError) {
                    SetAuthErrorState(dislikeRes.errorMessage);
                    std::lock_guard<std::mutex> queueLock(queueMutex_);
                    dislikePending_ = false;
                    return;
                }
                LogWarn("WaveController AddTrackDislike failed; continuing skip");
            }
        }

        if (currentTrack_.info.id != lastSkippedTrackId_) {
            lastSkippedTrackId_ = currentTrack_.info.id;
            const double playedSec = streamServer_.CurrentPlayedSeconds();
            bool authErr = false;
            if (!SendFeedbackChecked(
                    "skip",
                    FormatTrackIdWithAlbum(currentTrack_.info),
                    currentTrack_.batchId,
                    playedSec,
                    authErr)) {
                std::lock_guard<std::mutex> queueLock(queueMutex_);
                dislikePending_ = false;
                return;
            }
        }

        PushCurrentToHistory();
        hasCurrentTrack_ = false;
        const bool advanced = AdvanceToNextTrack();
        {
            std::lock_guard<std::mutex> queueLock(queueMutex_);
            dislikePending_ = false;
        }
        if (advanced) {
            needsRecovery_ = false;
            RefillQueueIfNeeded();
            PrefetchNextTrack();
        } else if (!ShouldCancel() && !authFailed_) {
            needsRecovery_ = true;
        }
        return;
    }

    std::lock_guard<std::mutex> queueLock(queueMutex_);
    dislikePending_ = false;
}

void WaveController::HandleToggleLike(const Command& cmd) {
    if (uid_.empty() || cmd.trackId.empty()) {
        return;
    }

    const auto res = client_->SetTrackLiked(uid_, cmd.trackId, cmd.desiredLiked, cancelFlag_);
    if (res.cancelled || ShouldCancel()) {
        return;
    }

    if (res.Ok()) {
        {
            std::lock_guard<std::mutex> stateLock(stateMutex_);
            if (snapshotGeneration_ == cmd.trackGeneration && snapshot_.track.id == cmd.trackId) {
                confirmedLiked_ = cmd.desiredLiked;
            }
        }
        ClearTransientNetworkError();
        return;
    }

    std::lock_guard<std::mutex> stateLock(stateMutex_);
    if (snapshotGeneration_ == cmd.trackGeneration &&
        snapshot_.track.id == cmd.trackId &&
        latestLikeSeq_ == cmd.requestSeq) {
        snapshot_.track.liked = confirmedLiked_;
    }

    if (res.errorStatus == StatusCode::AuthError) {
        authFailed_ = true;
        snapshot_.status = StatusCode::AuthError;
        snapshot_.errorMessage = ResolveErrorText(res.errorMessage, kErrAuthDefault);
        ++snapshot_.revision;
    } else if (latestLikeSeq_ == cmd.requestSeq) {
        snapshot_.status = StatusCode::NetworkError;
        snapshot_.errorMessage = ResolveErrorText(res.errorMessage, kErrNetworkDefault);
        ++snapshot_.revision;
    }
}

void WaveController::HandleSetWaveSettings(const Command& cmd) {
    const auto res = client_->UpdateWaveSettings(cmd.settings, cancelFlag_);
    if (res.cancelled || ShouldCancel()) {
        return;
    }

    if (!res.Ok()) {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        if (res.errorStatus == StatusCode::AuthError) {
            authFailed_ = true;
            snapshot_.settings = confirmedSettings_;
            snapshot_.status = StatusCode::AuthError;
            snapshot_.errorMessage = ResolveErrorText(res.errorMessage, kErrAuthDefault);
            ++snapshot_.revision;
        } else if (latestSettingsSeq_ == cmd.requestSeq) {
            snapshot_.settings = confirmedSettings_;
            snapshot_.status = StatusCode::NetworkError;
            snapshot_.errorMessage = ResolveErrorText(res.errorMessage, kErrNetworkDefault);
            ++snapshot_.revision;
        }
        return;
    }

    confirmedSettings_ = cmd.settings;
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        config_.defaultWaveSettings = cmd.settings;
    }
    PersistPreferences();
    activeSourceType_ = "wave";
    activePlaylistKind_.clear();
    activePlaylistTitle_.clear();
    {
        std::lock_guard<std::mutex> stateLock(stateMutex_);
        config_.sourceType = "wave";
        config_.playlistKind.clear();
        config_.playlistTitle.clear();
        snapshot_.sourceType = "wave";
        snapshot_.playlistKind.clear();
        snapshot_.playlistTitle.clear();
        ++snapshot_.revision;
    }
    queue_.clear();
    PublishQueueSnapshot();
    lastFetchedTrackId_.clear();
    ClearTransientNetworkError();

    const DownloadOutcome batchOutcome = FetchBatchIntoQueue("", true);
    if (batchOutcome == DownloadOutcome::Loaded) {
        if (!hasCurrentTrack_) {
            if (AdvanceToNextTrack()) {
                needsRecovery_ = false;
                ResetBackoff();
                RefillQueueIfNeeded();
                PrefetchNextTrack();
            } else if (!ShouldCancel() && !authFailed_) {
                needsRecovery_ = true;
            }
        } else {
            PrefetchNextTrack();
        }
    } else if (!hasCurrentTrack_ && !ShouldCancel() && !authFailed_) {
        needsRecovery_ = true;
    }
}

void WaveController::HandleSetSource(const Command& cmd) {
    activeSourceType_ = cmd.sourceType;
    activePlaylistOwnerUid_ = cmd.playlistOwnerUid;
    activePlaylistKind_ = cmd.playlistKind;
    activePlaylistTitle_ = cmd.playlistTitle;
    queue_.clear();
    lastFetchedTrackId_.clear();
    PublishQueueSnapshot();

    const DownloadOutcome outcome = LoadActiveSourceIntoQueue(true);
    if (outcome != DownloadOutcome::Loaded) {
        if (!ShouldCancel() && !authFailed_) {
            needsRecovery_ = true;
        }
        return;
    }

    PushCurrentToHistory();
    hasCurrentTrack_ = false;
    if (AdvanceToNextTrack()) {
        needsRecovery_ = false;
        ResetBackoff();
        RefillQueueIfNeeded();
        PrefetchNextTrack();
    } else if (!ShouldCancel() && !authFailed_) {
        needsRecovery_ = true;
    }
}

void WaveController::HandleTrackEnded(const Command& cmd) {
    if (!hasCurrentTrack_ || cmd.trackGeneration != trackGeneration_) {
        return;
    }

    if (currentTrack_.info.id != lastSkippedTrackId_) {
        const double playedSec = streamServer_.CurrentPlayedSeconds();
        bool authErr = false;
        if (!SendFeedbackChecked(
                "trackFinished",
                FormatTrackIdWithAlbum(currentTrack_.info),
                currentTrack_.batchId,
                playedSec,
                authErr)) {
            return;
        }
    }

    PushCurrentToHistory();
    hasCurrentTrack_ = false;
    if (AdvanceToNextTrack()) {
        needsRecovery_ = false;
        RefillQueueIfNeeded();
        PrefetchNextTrack();
    } else if (!ShouldCancel() && !authFailed_) {
        needsRecovery_ = true;
    }
}

bool WaveController::AdvanceToNextTrack() {
    size_t failures = 0;
    bool refilledDuringRecovery = false;

    while (!ShouldCancel() && !authFailed_) {
        if (queue_.empty()) {
            if (refilledDuringRecovery) {
                SetNetworkErrorState(kErrNetworkDefault);
                return false;
            }
            refilledDuringRecovery = true;
            const DownloadOutcome batchOutcome = (activeSourceType_ == "wave")
                ? FetchBatchIntoQueue(lastFetchedTrackId_, false)
                : LoadActiveSourceIntoQueue(false);
            if (batchOutcome != DownloadOutcome::Loaded) {
                return false;
            }
        }

        QueuedTrack candidate = std::move(queue_.front());
        queue_.pop_front();

        std::shared_ptr<const SanitizedTrack> audio = std::move(candidate.audio);
        if (!audio) {
            const TrackDownloadResult dl = DownloadAndSanitizeTrack(candidate.info);
            if (dl.outcome == DownloadOutcome::Cancelled) {
                return false;
            }
            if (dl.outcome == DownloadOutcome::AuthError) {
                SetAuthErrorState(dl.errorMessage);
                return false;
            }
            if (dl.outcome != DownloadOutcome::Loaded) {
                ++failures;
                LogWarn("WaveController skipping unplayable track: " + candidate.info.id);
                if (failures >= kMaxConsecutiveTrackFailures) {
                    SetNetworkErrorState(dl.errorMessage);
                    return false;
                }
                continue;
            }
            audio = dl.audio;
        }

        if (LoadTrackOntoServer(candidate, audio)) {
            ResetBackoff();
            return true;
        }
        if (ShouldCancel() || authFailed_) {
            return false;
        }
        ++failures;
        if (failures >= kMaxConsecutiveTrackFailures) {
            SetNetworkErrorState(kErrNetworkDefault);
            return false;
        }
    }

    return false;
}

bool WaveController::LoadTrackOntoServer(
    const QueuedTrack& item,
    const std::shared_ptr<const SanitizedTrack>& audio) {
    if (!audio || audio->frames.empty()) {
        return false;
    }

    const uint64_t nextGen = ++trackGeneration_;
    currentTrack_ = item;
    currentTrack_.audio = audio;
    hasCurrentTrack_ = true;

    std::shared_ptr<CallbackGate> gate = callbackGate_;
    streamServer_.LoadTrack(audio, [gate, nextGen]() {
        if (!gate) {
            return;
        }
        std::lock_guard<std::mutex> gateLock(gate->mutex);
        if (gate->alive && gate->owner != nullptr) {
            gate->owner->NotifyTrackEnded(nextGen);
        }
    });

    bool authErr = false;
    if (!SendFeedbackChecked(
            "trackStarted",
            FormatTrackIdWithAlbum(item.info),
            item.batchId,
            0.0,
            authErr)) {
        return false;
    }

    PublishLoadedTrack(item.info);
    return true;
}

void WaveController::RefillQueueIfNeeded() {
    if (ShouldCancel() || authFailed_ || queue_.size() > kQueueRefillThreshold) {
        return;
    }

    if (activeSourceType_ != "wave") {
        (void)LoadActiveSourceIntoQueue(false);
        return;
    }

    const auto res = client_->FetchWaveTracks(lastFetchedTrackId_, cancelFlag_);
    if (res.cancelled || ShouldCancel()) {
        return;
    }
    if (!res.Ok()) {
        if (res.errorStatus == StatusCode::AuthError) {
            SetAuthErrorState(res.errorMessage);
        } else {
            LogWarn("WaveController background queue refill failed; keeping active playback");
        }
        return;
    }

    for (const auto& track : res.value->tracks) {
        queue_.push_back(QueuedTrack{track, res.value->batchId, nullptr});
    }
    if (!queue_.empty()) {
        lastFetchedTrackId_ = queue_.back().info.id;
    }
    PublishQueueSnapshot();
}

void WaveController::PrefetchNextTrack() {
    size_t failures = 0;
    while (!ShouldCancel() && !authFailed_ && !queue_.empty()) {
        QueuedTrack& nextItem = queue_.front();
        if (nextItem.audio) {
            return;
        }

        const TrackDownloadResult dl = DownloadAndSanitizeTrack(nextItem.info);
        if (dl.outcome == DownloadOutcome::Cancelled) {
            return;
        }
        if (dl.outcome == DownloadOutcome::AuthError) {
            SetAuthErrorState(dl.errorMessage);
            return;
        }
        if (dl.outcome == DownloadOutcome::Loaded) {
            nextItem.audio = dl.audio;
            return;
        }
        if (dl.outcome == DownloadOutcome::CorruptAudio) {
            LogWarn("WaveController dropping corrupt prefetched track: " + nextItem.info.id);
            queue_.pop_front();
            PublishQueueSnapshot();
            ++failures;
            if (failures >= kMaxConsecutiveTrackFailures) {
                return;
            }
            continue;
        }

        LogWarn("WaveController prefetch download failed for track: " + nextItem.info.id);
        return;
    }
}

WaveController::DownloadOutcome WaveController::FetchBatchIntoQueue(
    std::string_view lastTrackId,
    bool resetQueue) {
    const auto res = client_->FetchWaveTracks(lastTrackId, cancelFlag_);
    if (res.cancelled || ShouldCancel()) {
        return DownloadOutcome::Cancelled;
    }
    if (!res.Ok()) {
        if (res.errorStatus == StatusCode::AuthError) {
            SetAuthErrorState(res.errorMessage);
            return DownloadOutcome::AuthError;
        }
        SetNetworkErrorState(res.errorMessage);
        return DownloadOutcome::NetworkError;
    }
    if (res.value->tracks.empty()) {
        LogWarn("WaveController received empty wave track batch");
        SetNetworkErrorState(kErrNetworkDefault);
        return DownloadOutcome::NetworkError;
    }

    if (resetQueue) {
        queue_.clear();
    }
    for (const auto& track : res.value->tracks) {
        queue_.push_back(QueuedTrack{track, res.value->batchId, nullptr});
    }
    lastFetchedTrackId_ = queue_.back().info.id;
    PublishQueueSnapshot();
    return DownloadOutcome::Loaded;
}

void WaveController::FetchUserPlaylistsOnce() {
    if (playlistsFetched_ || uid_.empty() || ShouldCancel()) {
        return;
    }
    playlistsFetched_ = true;
    const auto res = client_->GetUserPlaylists(uid_, cancelFlag_);
    if (!res.Ok() || !res.value.has_value()) {
        return;
    }
    std::lock_guard<std::mutex> lock(stateMutex_);
    snapshot_.playlists = *res.value;
    ++snapshot_.revision;
}

WaveController::DownloadOutcome WaveController::LoadActiveSourceIntoQueue(bool resetQueue) {
    if (activeSourceType_ == "likes") {
        const auto res = client_->GetLikedTracks(uid_, cancelFlag_);
        if (res.cancelled || ShouldCancel()) {
            return DownloadOutcome::Cancelled;
        }
        if (!res.Ok()) {
            if (res.errorStatus == StatusCode::AuthError) {
                SetAuthErrorState(res.errorMessage);
                return DownloadOutcome::AuthError;
            }
            SetNetworkErrorState(res.errorMessage);
            return DownloadOutcome::NetworkError;
        }
        if (res.value->empty()) {
            LogWarn("WaveController likes list is empty; falling back to wave");
            activeSourceType_ = "wave";
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                snapshot_.sourceType = "wave";
                config_.sourceType = "wave";
                ++snapshot_.revision;
            }
            return FetchBatchIntoQueue("", resetQueue);
        }
        if (resetQueue) {
            queue_.clear();
        }
        auto tracks = *res.value;
        std::mt19937 rng(static_cast<uint32_t>(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        std::shuffle(tracks.begin(), tracks.end(), rng);
        for (const auto& t : tracks) {
            queue_.push_back(QueuedTrack{t, "", nullptr});
        }
        PublishQueueSnapshot();
        return DownloadOutcome::Loaded;
    }

    if (activeSourceType_ == "playlist" && !activePlaylistKind_.empty()) {
        const std::string& targetUid =
            activePlaylistOwnerUid_.empty() ? uid_ : activePlaylistOwnerUid_;
        const auto res = client_->GetPlaylistTracks(targetUid, activePlaylistKind_, cancelFlag_);
        if (res.cancelled || ShouldCancel()) {
            return DownloadOutcome::Cancelled;
        }
        if (!res.Ok()) {
            if (res.errorStatus == StatusCode::AuthError) {
                SetAuthErrorState(res.errorMessage);
                return DownloadOutcome::AuthError;
            }
            SetNetworkErrorState(res.errorMessage);
            return DownloadOutcome::NetworkError;
        }
        if (res.value->empty()) {
            LogWarn("WaveController playlist is empty; falling back to wave");
            activeSourceType_ = "wave";
            activePlaylistKind_.clear();
            activePlaylistTitle_.clear();
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                snapshot_.sourceType = "wave";
                snapshot_.playlistKind.clear();
                snapshot_.playlistTitle.clear();
                config_.sourceType = "wave";
                ++snapshot_.revision;
            }
            return FetchBatchIntoQueue("", resetQueue);
        }
        if (resetQueue) {
            queue_.clear();
        }
        for (const auto& t : *res.value) {
            queue_.push_back(QueuedTrack{t, "", nullptr});
        }
        PublishQueueSnapshot();
        return DownloadOutcome::Loaded;
    }

    return FetchBatchIntoQueue("", resetQueue);
}

WaveController::TrackDownloadResult WaveController::DownloadAndSanitizeTrack(
    const TrackInfo& track) {
    TrackDownloadResult out;

    uint32_t bitrateKbps = 192;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        bitrateKbps = config_.preferredBitrateKbps;
    }
    const auto urlRes =
        client_->ResolveTrackMp3Url(track.id, bitrateKbps, cancelFlag_);
    if (urlRes.cancelled || ShouldCancel()) {
        out.outcome = DownloadOutcome::Cancelled;
        return out;
    }
    if (!urlRes.Ok()) {
        out.outcome = (urlRes.errorStatus == StatusCode::AuthError)
                          ? DownloadOutcome::AuthError
                          : DownloadOutcome::NetworkError;
        out.errorMessage = urlRes.errorMessage;
        return out;
    }

    const auto bytesRes = client_->DownloadMp3Bytes(*urlRes.value, cancelFlag_);
    if (bytesRes.cancelled || ShouldCancel()) {
        out.outcome = DownloadOutcome::Cancelled;
        return out;
    }
    if (!bytesRes.Ok()) {
        out.outcome = (bytesRes.errorStatus == StatusCode::AuthError)
                          ? DownloadOutcome::AuthError
                          : DownloadOutcome::NetworkError;
        out.errorMessage = bytesRes.errorMessage;
        return out;
    }

    auto sanitized = std::make_shared<SanitizedTrack>(SanitizeMp3Buffer(*bytesRes.value));
    if (sanitized->frames.empty()) {
        LogWarn("WaveController sanitized MP3 contains 0 valid frames for track: " + track.id);
        out.outcome = DownloadOutcome::CorruptAudio;
        out.errorMessage = std::string(kErrNetworkDefault);
        return out;
    }

    out.outcome = DownloadOutcome::Loaded;
    out.audio = std::move(sanitized);
    return out;
}

void WaveController::SetAuthErrorState(std::string_view message) {
    authFailed_ = true;
    const std::string text = ResolveErrorText(message, kErrAuthDefault);
    LogError("WaveController authentication error: " + text);

    std::lock_guard<std::mutex> lock(stateMutex_);
    snapshot_.status = StatusCode::AuthError;
    snapshot_.errorMessage = text;
    ++snapshot_.revision;
}

void WaveController::SetNetworkErrorState(std::string_view message) {
    const std::string text = ResolveErrorText(message, kErrNetworkDefault);
    LogWarn("WaveController network error: " + text);

    std::lock_guard<std::mutex> lock(stateMutex_);
    snapshot_.status = StatusCode::NetworkError;
    snapshot_.errorMessage = text;
    ++snapshot_.revision;
}

void WaveController::PublishLoadedTrack(const TrackInfo& track) {
    lastSkippedTrackId_.clear();
    lastDislikedTrackId_.clear();
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        hasLoadedTrack_ = true;
        confirmedLiked_ = track.liked;
        snapshotGeneration_ = trackGeneration_;
        snapshot_.track = track;
        snapshot_.track.disliked = false;
        snapshot_.errorMessage.clear();
        snapshot_.status = ComputeActiveOrPausedStatus(snapshot_.stationActive);
        snapshot_.upcomingTracks.clear();
        const size_t limit = std::min<size_t>(queue_.size(), 12);
        snapshot_.upcomingTracks.reserve(limit);
        for (size_t i = 0; i < limit; ++i) {
            snapshot_.upcomingTracks.push_back(queue_[i].info);
        }
        snapshot_.canGoPrevious = !history_.empty();
        ++snapshot_.revision;
    }
    {
        std::lock_guard<std::mutex> queueLock(queueMutex_);
        if (debouncedTrackGeneration_ != trackGeneration_) {
            hasLastSkipTime_ = false;
            debouncedTrackGeneration_ = 0;
            debouncedTrackId_.clear();
        }
    }
}

void WaveController::PublishQueueSnapshot() {
    std::lock_guard<std::mutex> lock(stateMutex_);
    snapshot_.upcomingTracks.clear();
    const size_t limit = std::min<size_t>(queue_.size(), 12);
    snapshot_.upcomingTracks.reserve(limit);
    for (size_t i = 0; i < limit; ++i) {
        snapshot_.upcomingTracks.push_back(queue_[i].info);
    }
    snapshot_.canGoPrevious = !history_.empty();
    ++snapshot_.revision;
}

void WaveController::ClearTransientNetworkError() {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (snapshot_.status == StatusCode::NetworkError || !snapshot_.errorMessage.empty()) {
        snapshot_.errorMessage.clear();
        if (snapshot_.status == StatusCode::NetworkError && hasLoadedTrack_) {
            snapshot_.status = ComputeActiveOrPausedStatus(snapshot_.stationActive);
        }
        ++snapshot_.revision;
    }
}

StatusCode WaveController::ComputeActiveOrPausedStatus(bool stationActive) const {
    if (userPaused_ || (config_.pauseWhenInactive && !stationActive)) {
        return StatusCode::Paused;
    }
    return StatusCode::Ready;
}

void WaveController::LogInfo(std::string_view msg) const {
    if (logger_ != nullptr) {
        logger_->Info(msg);
    }
}

void WaveController::LogWarn(std::string_view msg) const {
    if (logger_ != nullptr) {
        logger_->Warn(msg);
    }
}

void WaveController::LogError(std::string_view msg) const {
    if (logger_ != nullptr) {
        logger_->Error(msg);
    }
}

} // namespace yw
