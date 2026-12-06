#pragma once

#include "core/Logger.hpp"
#include "core/Mp3FrameSanitizer.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace yw {

class AudioStreamServer {
public:
    explicit AudioStreamServer(Logger* logger = nullptr);
    ~AudioStreamServer();

    AudioStreamServer(const AudioStreamServer&) = delete;
    AudioStreamServer& operator=(const AudioStreamServer&) = delete;

    bool Start(uint16_t port);
    void Stop();

    uint16_t BoundPort() const;
    bool IsRunning() const;

    void LoadTrack(std::shared_ptr<const SanitizedTrack> track, std::function<void()> onTrackEnded);
    void SetPaused(bool paused);
    bool IsPaused() const;
    double CurrentPlayedSeconds() const;

private:
    void AcceptLoop();
    void StreamLoop();
    void HandleAcceptedClient(std::uintptr_t clientSock);
    bool HasPendingClient() const;
    void StopInternal();

    void LogInfo(const char* msg) const;
    void LogWarn(const char* msg) const;
    void LogError(const char* msg) const;

    static constexpr std::uintptr_t kInvalidSocket = ~std::uintptr_t{0};

    Logger* logger_{nullptr};
    std::mutex lifecycleMutex_;
    bool wsaInitialized_{false};

    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<uint16_t> boundPort_{0};

    std::uintptr_t listenSocket_{kInvalidSocket};
    std::thread acceptThread_;
    std::thread streamThread_;

    mutable std::mutex stateMutex_;
    std::condition_variable stateCv_;
    std::uintptr_t pendingClient_{kInvalidSocket};
    std::shared_ptr<const SanitizedTrack> currentTrack_;
    std::function<void()> onTrackEnded_;
    uint64_t trackGeneration_{0};
    size_t frameCursor_{0};
    double playedSeconds_{0.0};
    bool paused_{false};
    bool trackEndedNotified_{false};
};

} // namespace yw
