#include "core/AudioStreamServer.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yw {
namespace {

static_assert(sizeof(SOCKET) == sizeof(std::uintptr_t), "SOCKET size mismatch");
static_assert(
    INVALID_SOCKET == static_cast<SOCKET>(~std::uintptr_t{0}),
    "INVALID_SOCKET sentinel mismatch");

constexpr std::string_view kHttp200AudioHeader =
    "HTTP/1.1 200 OK\r\n"
    "Content-Type: audio/mpeg\r\n"
    "Cache-Control: no-cache\r\n"
    "Connection: close\r\n\r\n";

constexpr std::string_view kHttp404Header =
    "HTTP/1.1 404 Not Found\r\n"
    "Content-Length: 0\r\n"
    "Connection: close\r\n\r\n";

void CloseSocketClean(SOCKET& sock) {
    if (sock != INVALID_SOCKET) {
        shutdown(sock, SD_BOTH);
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
}

void CloseSocketHandle(std::uintptr_t& handle) {
    if (handle != ~std::uintptr_t{0}) {
        SOCKET sock = static_cast<SOCKET>(handle);
        CloseSocketClean(sock);
        handle = ~std::uintptr_t{0};
    }
}

bool SetNonBlocking(SOCKET sock) {
    u_long mode = 1;
    return ioctlsocket(sock, FIONBIO, &mode) == 0;
}

void SetTcpNoDelay(SOCKET sock) {
    BOOL opt = 1;
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&opt), sizeof(opt));
}

bool ReadHttpRequest(
    SOCKET sock,
    const std::atomic<bool>& stopRequested,
    std::string& outRequest) {
    outRequest.clear();
    constexpr size_t kMaxRequestBytes = 8192;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);

    while (std::chrono::steady_clock::now() < deadline) {
        if (stopRequested.load(std::memory_order_acquire)) {
            return false;
        }

        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(sock, &readSet);
        timeval tv{0, 20000}; // 20 ms
        const int ready = select(0, &readSet, nullptr, nullptr, &tv);
        if (ready == SOCKET_ERROR) {
            return false;
        }
        if (ready == 0) {
            continue;
        }

        char buf[1024];
        const int n = recv(sock, buf, sizeof(buf), 0);
        if (n > 0) {
            outRequest.append(buf, static_cast<size_t>(n));
            if (outRequest.find("\r\n\r\n") != std::string::npos) {
                return true;
            }
            if (outRequest.size() >= kMaxRequestBytes) {
                return false;
            }
            continue;
        }
        if (n == 0) {
            return false;
        }
        if (WSAGetLastError() != WSAEWOULDBLOCK) {
            return false;
        }
    }
    return false;
}

bool IsValidStreamRequest(std::string_view request) {
    const size_t lineEnd = request.find("\r\n");
    const std::string_view line = (lineEnd == std::string_view::npos)
        ? request
        : request.substr(0, lineEnd);

    const size_t sp1 = line.find(' ');
    if (sp1 == std::string_view::npos) {
        return false;
    }
    const std::string_view method = line.substr(0, sp1);
    if (method != "GET") {
        return false;
    }

    const size_t sp2 = line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos) {
        return false;
    }
    const std::string_view target = line.substr(sp1 + 1, sp2 - (sp1 + 1));
    const std::string_view version = line.substr(sp2 + 1);
    if (!version.starts_with("HTTP/1.")) {
        return false;
    }

    const size_t queryPos = target.find('?');
    const std::string_view path = (queryPos == std::string_view::npos)
        ? target
        : target.substr(0, queryPos);
    return path == "/stream.mp3" || path == "/stream";
}

template <typename AbortFn>
bool SendAllNonBlocking(
    SOCKET sock,
    const uint8_t* data,
    size_t size,
    int timeoutMs,
    AbortFn&& shouldAbort) {
    size_t sent = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

    while (sent < size) {
        if (shouldAbort()) {
            return false;
        }
        const int chunk = static_cast<int>(std::min<size_t>(size - sent, 65536u));
        const int n = send(sock, reinterpret_cast<const char*>(data + sent), chunk, 0);
        if (n > 0) {
            sent += static_cast<size_t>(n);
            continue;
        }
        if (n == 0) {
            return false;
        }
        if (WSAGetLastError() != WSAEWOULDBLOCK) {
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }

        fd_set writeSet;
        FD_ZERO(&writeSet);
        FD_SET(sock, &writeSet);
        timeval tv{0, 20000};
        if (select(0, nullptr, &writeSet, nullptr, &tv) == SOCKET_ERROR) {
            return false;
        }
    }
    return true;
}

bool IsClientDisconnected(SOCKET sock) {
    char peekByte = 0;
    const int peek = recv(sock, &peekByte, 1, MSG_PEEK);
    if (peek == 0) {
        return true;
    }
    if (peek == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) {
        return true;
    }
    return false;
}

} // namespace

AudioStreamServer::AudioStreamServer(Logger* logger)
    : logger_(logger) {}

AudioStreamServer::~AudioStreamServer() {
    Stop();
}

bool AudioStreamServer::Start(uint16_t port) {
    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex_);
    if (running_.load(std::memory_order_acquire)) {
        return false;
    }

    WSADATA wsaData{};
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        LogError("AudioStreamServer WSAStartup failed");
        return false;
    }
    wsaInitialized_ = true;

    SOCKET listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == INVALID_SOCKET) {
        LogError("AudioStreamServer failed to create listen socket");
        StopInternal();
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);

    if (bind(listenSock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        LogError("AudioStreamServer bind(127.0.0.1) failed");
        CloseSocketClean(listenSock);
        StopInternal();
        return false;
    }

    if (listen(listenSock, SOMAXCONN) == SOCKET_ERROR) {
        LogError("AudioStreamServer listen() failed");
        CloseSocketClean(listenSock);
        StopInternal();
        return false;
    }

    sockaddr_in boundAddr{};
    int boundLen = sizeof(boundAddr);
    if (getsockname(listenSock, reinterpret_cast<sockaddr*>(&boundAddr), &boundLen) == SOCKET_ERROR) {
        LogError("AudioStreamServer getsockname() failed");
        CloseSocketClean(listenSock);
        StopInternal();
        return false;
    }

    if (!SetNonBlocking(listenSock)) {
        LogError("AudioStreamServer failed to set listen socket non-blocking");
        CloseSocketClean(listenSock);
        StopInternal();
        return false;
    }

    listenSocket_ = static_cast<std::uintptr_t>(listenSock);
    boundPort_.store(ntohs(boundAddr.sin_port), std::memory_order_release);
    stopRequested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    try {
        acceptThread_ = std::thread(&AudioStreamServer::AcceptLoop, this);
        streamThread_ = std::thread(&AudioStreamServer::StreamLoop, this);
    } catch (const std::exception& e) {
        LogError((std::string("AudioStreamServer failed to spawn threads: ") + e.what()).c_str());
        StopInternal();
        return false;
    } catch (...) {
        LogError("AudioStreamServer failed to spawn threads (unknown error)");
        StopInternal();
        return false;
    }

    LogInfo(("AudioStreamServer listening on 127.0.0.1:" +
             std::to_string(boundPort_.load(std::memory_order_acquire)))
                .c_str());
    return true;
}

void AudioStreamServer::Stop() {
    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex_);
    StopInternal();
}

void AudioStreamServer::StopInternal() {
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        stopRequested_.store(true, std::memory_order_release);
    }
    stateCv_.notify_all();

    if (acceptThread_.joinable()) {
        acceptThread_.join();
    }
    if (streamThread_.joinable()) {
        streamThread_.join();
    }

    CloseSocketHandle(listenSocket_);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        CloseSocketHandle(pendingClient_);
    }

    boundPort_.store(0, std::memory_order_release);
    running_.store(false, std::memory_order_release);

    if (wsaInitialized_) {
        WSACleanup();
        wsaInitialized_ = false;
    }
}

uint16_t AudioStreamServer::BoundPort() const {
    return boundPort_.load(std::memory_order_acquire);
}

bool AudioStreamServer::IsRunning() const {
    return running_.load(std::memory_order_acquire);
}

void AudioStreamServer::LoadTrack(
    std::shared_ptr<const SanitizedTrack> track,
    std::function<void()> onTrackEnded) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    currentTrack_ = std::move(track);
    onTrackEnded_ = std::move(onTrackEnded);
    ++trackGeneration_;
    frameCursor_ = 0;
    playedSeconds_ = 0.0;
    trackEndedNotified_ = false;
}

void AudioStreamServer::SetPaused(bool paused) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    paused_ = paused;
}

bool AudioStreamServer::IsPaused() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return paused_;
}

double AudioStreamServer::CurrentPlayedSeconds() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return playedSeconds_;
}

bool AudioStreamServer::HasPendingClient() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return pendingClient_ != kInvalidSocket;
}

void AudioStreamServer::AcceptLoop() {
    try {
        SOCKET listenSock = static_cast<SOCKET>(listenSocket_);
        while (!stopRequested_.load(std::memory_order_acquire)) {
            fd_set readSet;
            FD_ZERO(&readSet);
            FD_SET(listenSock, &readSet);
            timeval tv{0, 20000}; // 20 ms

            const int ready = select(0, &readSet, nullptr, nullptr, &tv);
            if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }
            if (ready == SOCKET_ERROR) {
                LogWarn("AudioStreamServer accept select() error");
                break;
            }
            if (ready == 0) {
                continue;
            }

            while (!stopRequested_.load(std::memory_order_acquire)) {
                SOCKET clientSock = accept(listenSock, nullptr, nullptr);
                if (clientSock == INVALID_SOCKET) {
                    const int err = WSAGetLastError();
                    if (err != WSAEWOULDBLOCK) {
                        LogWarn("AudioStreamServer accept() error");
                    }
                    break;
                }
                HandleAcceptedClient(static_cast<std::uintptr_t>(clientSock));
            }
        }
    } catch (const std::exception& e) {
        LogError((std::string("AudioStreamServer AcceptLoop exception: ") + e.what()).c_str());
    } catch (...) {
        LogError("AudioStreamServer AcceptLoop unknown exception");
    }

    CloseSocketHandle(listenSocket_);
}

void AudioStreamServer::HandleAcceptedClient(std::uintptr_t sockVal) {
    SOCKET clientSock = static_cast<SOCKET>(sockVal);
    SetTcpNoDelay(clientSock);
    if (!SetNonBlocking(clientSock)) {
        CloseSocketClean(clientSock);
        return;
    }

    std::string request;
    if (!ReadHttpRequest(clientSock, stopRequested_, request)) {
        CloseSocketClean(clientSock);
        return;
    }

    const auto stopOnly = [&]() { return stopRequested_.load(std::memory_order_acquire); };

    if (!IsValidStreamRequest(request)) {
        SendAllNonBlocking(
            clientSock,
            reinterpret_cast<const uint8_t*>(kHttp404Header.data()),
            kHttp404Header.size(),
            200,
            stopOnly);
        CloseSocketClean(clientSock);
        return;
    }

    if (!SendAllNonBlocking(
            clientSock,
            reinterpret_cast<const uint8_t*>(kHttp200AudioHeader.data()),
            kHttp200AudioHeader.size(),
            500,
            stopOnly)) {
        CloseSocketClean(clientSock);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (stopRequested_.load(std::memory_order_acquire)) {
            CloseSocketClean(clientSock);
            return;
        }
        CloseSocketHandle(pendingClient_);
        pendingClient_ = static_cast<std::uintptr_t>(clientSock);
    }
    stateCv_.notify_all();
}

void AudioStreamServer::StreamLoop() {
    SOCKET activeClient = INVALID_SOCKET;
    const std::vector<uint8_t> silentFrame = MakeSilentMp3Frame(44100, 192);
    constexpr double kSilentDurationMs = (1152.0 * 1000.0) / 44100.0;
    auto nextSendTime = std::chrono::steady_clock::now();

    try {
        while (!stopRequested_.load(std::memory_order_acquire)) {
            bool adoptedNewClient = false;
            {
                std::unique_lock<std::mutex> lock(stateMutex_);
                while (!stopRequested_.load(std::memory_order_acquire) &&
                       activeClient == INVALID_SOCKET &&
                       pendingClient_ == kInvalidSocket) {
                    stateCv_.wait(lock);
                }
                if (stopRequested_.load(std::memory_order_acquire)) {
                    break;
                }
                if (pendingClient_ != kInvalidSocket) {
                    CloseSocketClean(activeClient);
                    activeClient = static_cast<SOCKET>(pendingClient_);
                    pendingClient_ = kInvalidSocket;
                    adoptedNewClient = true;
                }
            }

            if (adoptedNewClient) {
                nextSendTime = std::chrono::steady_clock::now() - std::chrono::milliseconds(150);
                LogInfo("AudioStreamServer attached streaming client");
            }

            const auto now = std::chrono::steady_clock::now();
            if (nextSendTime + std::chrono::milliseconds(200) < now) {
                nextSendTime = now - std::chrono::milliseconds(150);
            }
            if (now < nextSendTime) {
                std::unique_lock<std::mutex> lock(stateMutex_);
                stateCv_.wait_until(lock, nextSendTime, [&]() {
                    return stopRequested_.load(std::memory_order_acquire) ||
                           pendingClient_ != kInvalidSocket;
                });
                if (stopRequested_.load(std::memory_order_acquire)) {
                    break;
                }
                if (pendingClient_ != kInvalidSocket) {
                    continue;
                }
            }

            if (IsClientDisconnected(activeClient)) {
                CloseSocketClean(activeClient);
                LogInfo("AudioStreamServer streaming client disconnected");
                continue;
            }

            std::vector<uint8_t> frameToSend;
            double frameDurationMs = kSilentDurationMs;
            bool isTrackFrame = false;
            uint64_t expectedGeneration = 0;
            size_t prevCursor = 0;
            double prevPlayedSeconds = 0.0;
            bool swapPending = false;

            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (stopRequested_.load(std::memory_order_acquire)) {
                    break;
                }
                if (pendingClient_ != kInvalidSocket) {
                    swapPending = true;
                } else if (!paused_ && currentTrack_ && frameCursor_ < currentTrack_->frames.size()) {
                    const Mp3Frame& meta = currentTrack_->frames[frameCursor_];
                    if (meta.offset <= currentTrack_->rawFrames.size() &&
                        meta.size <= currentTrack_->rawFrames.size() - meta.offset &&
                        meta.size > 0) {
                        frameToSend.assign(
                            currentTrack_->rawFrames.begin() + static_cast<ptrdiff_t>(meta.offset),
                            currentTrack_->rawFrames.begin() + static_cast<ptrdiff_t>(meta.offset + meta.size));
                        if (meta.durationMs > 0.0) {
                            frameDurationMs = meta.durationMs;
                        }
                        isTrackFrame = true;
                        expectedGeneration = trackGeneration_;
                        prevCursor = frameCursor_;
                        prevPlayedSeconds = playedSeconds_;
                        ++frameCursor_;
                        playedSeconds_ += frameDurationMs / 1000.0;
                    }
                }
            }

            if (swapPending) {
                continue;
            }

            const uint8_t* sendPtr = frameToSend.empty() ? silentFrame.data() : frameToSend.data();
            const size_t sendSize = frameToSend.empty() ? silentFrame.size() : frameToSend.size();

            const bool sentOk = SendAllNonBlocking(
                activeClient,
                sendPtr,
                sendSize,
                1000,
                [&]() { return stopRequested_.load(std::memory_order_acquire) || HasPendingClient(); });
            if (!sentOk) {
                if (isTrackFrame) {
                    std::lock_guard<std::mutex> lock(stateMutex_);
                    if (trackGeneration_ == expectedGeneration) {
                        frameCursor_ = prevCursor;
                        playedSeconds_ = prevPlayedSeconds;
                    }
                }
                CloseSocketClean(activeClient);
                LogInfo("AudioStreamServer streaming client disconnected");
                continue;
            }

            std::function<void()> endedCallback;
            if (isTrackFrame) {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (!stopRequested_.load(std::memory_order_acquire) &&
                    trackGeneration_ == expectedGeneration &&
                    currentTrack_ &&
                    frameCursor_ >= currentTrack_->frames.size() &&
                    !trackEndedNotified_) {
                    trackEndedNotified_ = true;
                    endedCallback = onTrackEnded_;
                }
            }

            if (endedCallback && !stopRequested_.load(std::memory_order_acquire)) {
                try {
                    endedCallback();
                } catch (const std::exception& e) {
                    LogError((std::string("AudioStreamServer onTrackEnded exception: ") + e.what()).c_str());
                } catch (...) {
                    LogError("AudioStreamServer onTrackEnded unknown exception");
                }
            }

            const auto step = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double, std::milli>(frameDurationMs));
            nextSendTime += step;
        }
    } catch (const std::exception& e) {
        LogError((std::string("AudioStreamServer StreamLoop exception: ") + e.what()).c_str());
    } catch (...) {
        LogError("AudioStreamServer StreamLoop unknown exception");
    }

    CloseSocketClean(activeClient);
}

void AudioStreamServer::LogInfo(const char* msg) const {
    if (logger_ != nullptr) {
        logger_->Info(msg);
    }
}

void AudioStreamServer::LogWarn(const char* msg) const {
    if (logger_ != nullptr) {
        logger_->Warn(msg);
    }
}

void AudioStreamServer::LogError(const char* msg) const {
    if (logger_ != nullptr) {
        logger_->Error(msg);
    }
}

} // namespace yw
