#include <catch2/catch_test_macros.hpp>

#include "core/AudioStreamServer.hpp"
#include "core/Config.hpp"
#include "core/IYandexClient.hpp"
#include "core/Logger.hpp"
#include "core/Mp3FrameSanitizer.hpp"
#include "core/Types.hpp"
#include "core/WaveController.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr size_t kMpeg1_192_44100_FrameSize = 626;

struct WsaGuard {
    bool initialized{false};
    WsaGuard() {
        WSADATA wsaData{};
        initialized = (WSAStartup(MAKEWORD(2, 2), &wsaData) == 0);
    }
    ~WsaGuard() {
        if (initialized) {
            WSACleanup();
        }
    }
    WsaGuard(const WsaGuard&) = delete;
    WsaGuard& operator=(const WsaGuard&) = delete;
};

struct SocketGuard {
    SOCKET sock{INVALID_SOCKET};
    SocketGuard() = default;
    explicit SocketGuard(SOCKET s) : sock(s) {}
    ~SocketGuard() { Reset(); }
    SocketGuard(const SocketGuard&) = delete;
    SocketGuard& operator=(const SocketGuard&) = delete;
    SocketGuard(SocketGuard&& other) noexcept : sock(other.sock) {
        other.sock = INVALID_SOCKET;
    }
    SocketGuard& operator=(SocketGuard&& other) noexcept {
        if (this != &other) {
            Reset();
            sock = other.sock;
            other.sock = INVALID_SOCKET;
        }
        return *this;
    }
    void Reset(SOCKET next = INVALID_SOCKET) {
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
        }
        sock = next;
    }
};

struct TempLogFile {
    std::filesystem::path dir;
    std::filesystem::path file;

    explicit TempLogFile(const std::string& name) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() / "yandex_wave_tests" /
              (name + "_" + std::to_string(stamp));
        file = dir / "wave_controller.log";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }

    ~TempLogFile() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    TempLogFile(const TempLogFile&) = delete;
    TempLogFile& operator=(const TempLogFile&) = delete;

    std::string ReadAll() const {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }
};

std::vector<uint8_t> MakeSyntheticMp3Bytes(size_t frameCount, uint8_t marker) {
    std::vector<uint8_t> bytes;
    bytes.reserve(frameCount * kMpeg1_192_44100_FrameSize);
    for (size_t i = 0; i < frameCount; ++i) {
        std::vector<uint8_t> frame(kMpeg1_192_44100_FrameSize, marker);
        frame[0] = 0xFF;
        frame[1] = 0xFB;
        frame[2] = 0xB0;
        frame[3] = 0x00;
        frame[4] = marker;
        frame[5] = static_cast<uint8_t>(i & 0xFF);
        bytes.insert(bytes.end(), frame.begin(), frame.end());
    }
    return bytes;
}

yw::TrackInfo MakeTrack(
    std::string id,
    std::string albumId,
    std::string title,
    std::string artist,
    bool liked = false) {
    yw::TrackInfo t;
    t.id = std::move(id);
    t.albumId = std::move(albumId);
    t.title = std::move(title);
    t.artist = std::move(artist);
    t.durationMs = 180000;
    t.liked = liked;
    t.disliked = false;
    return t;
}

SocketGuard ConnectLoopback(uint16_t port) {
    SocketGuard sock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    REQUIRE(sock.sock != INVALID_SOCKET);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);

    REQUIRE(connect(sock.sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
    return sock;
}

void SendString(SOCKET sock, std::string_view data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const int n = send(
            sock,
            data.data() + sent,
            static_cast<int>(data.size() - sent),
            0);
        REQUIRE(n > 0);
        sent += static_cast<size_t>(n);
    }
}

int RecvSomeWithTimeout(SOCKET sock, char* out, int maxBytes, int timeoutMs) {
    fd_set readSet;
    FD_ZERO(&readSet);
    FD_SET(sock, &readSet);

    timeval tv{};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;

    const int ready = select(0, &readSet, nullptr, nullptr, &tv);
    if (ready <= 0) {
        return -2;
    }
    return recv(sock, out, maxBytes, 0);
}

std::string ReadHttpHeaderAndAppendBody(
    SOCKET sock,
    std::vector<uint8_t>& bodyOut,
    int timeoutMs = 1500) {
    std::string raw;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

    while (std::chrono::steady_clock::now() < deadline) {
        char buf[4096];
        const auto remainingMs = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now())
                .count());
        const int n = RecvSomeWithTimeout(sock, buf, sizeof(buf), std::max(1, remainingMs));
        if (n <= 0) {
            break;
        }
        raw.append(buf, static_cast<size_t>(n));
        const size_t hdrEnd = raw.find("\r\n\r\n");
        if (hdrEnd != std::string::npos) {
            const size_t bodyStart = hdrEnd + 4;
            bodyOut.insert(bodyOut.end(), raw.begin() + static_cast<ptrdiff_t>(bodyStart), raw.end());
            return raw.substr(0, bodyStart);
        }
    }
    return raw;
}

struct ObservedFrame {
    uint8_t marker{0};
    bool isSilent{false};
};

std::vector<ObservedFrame> PopCompleteFrames(std::vector<uint8_t>& streamBuf) {
    std::vector<ObservedFrame> out;
    size_t pos = 0;
    while (pos + kMpeg1_192_44100_FrameSize <= streamBuf.size()) {
        REQUIRE(streamBuf[pos] == 0xFF);
        REQUIRE(streamBuf[pos + 1] == 0xFB);
        const bool allZero = std::all_of(
            streamBuf.begin() + static_cast<ptrdiff_t>(pos + 4),
            streamBuf.begin() + static_cast<ptrdiff_t>(pos + kMpeg1_192_44100_FrameSize),
            [](uint8_t b) { return b == 0x00; });
        ObservedFrame f;
        f.marker = streamBuf[pos + 4];
        f.isSilent = allZero;
        out.push_back(f);
        pos += kMpeg1_192_44100_FrameSize;
    }
    if (pos > 0) {
        streamBuf.erase(streamBuf.begin(), streamBuf.begin() + static_cast<ptrdiff_t>(pos));
    }
    return out;
}

bool ReadAtLeastFrames(
    SOCKET sock,
    std::vector<uint8_t>& streamBuf,
    std::vector<ObservedFrame>& outFrames,
    size_t minFrames,
    int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    auto initial = PopCompleteFrames(streamBuf);
    outFrames.insert(outFrames.end(), initial.begin(), initial.end());

    while (outFrames.size() < minFrames && std::chrono::steady_clock::now() < deadline) {
        const auto remainingMs = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now())
                .count());
        char buf[4096];
        const int n = RecvSomeWithTimeout(sock, buf, sizeof(buf), std::max(1, remainingMs));
        if (n <= 0) {
            break;
        }
        streamBuf.insert(
            streamBuf.end(),
            reinterpret_cast<const uint8_t*>(buf),
            reinterpret_cast<const uint8_t*>(buf) + n);
        auto popped = PopCompleteFrames(streamBuf);
        outFrames.insert(outFrames.end(), popped.begin(), popped.end());
    }
    return outFrames.size() >= minFrames;
}

struct FeedbackRecord {
    std::string type;
    std::string trackIdWithAlbum;
    std::string batchId;
    double playedSeconds{0.0};
};

struct LikeRecord {
    std::string uid;
    std::string trackId;
    bool liked{false};
};

struct DislikeRecord {
    std::string uid;
    std::string trackId;
};

struct SharedFakeState {
    std::mutex mutex;
    std::condition_variable cv;

    int accountStatusCalls{0};
    std::vector<std::string> fetchWaveCalls;
    std::vector<std::pair<std::string, uint32_t>> resolveUrlCalls;
    std::vector<std::string> downloadCalls;
    std::vector<FeedbackRecord> feedbackCalls;
    std::vector<LikeRecord> likeCalls;
    std::vector<DislikeRecord> dislikeCalls;
    std::vector<yw::WaveSettings> settingsCalls;

    std::function<yw::ApiResult<yw::AccountStatus>(const std::atomic<bool>&)> onAccountStatus;
    std::function<yw::ApiResult<yw::WaveBatch>(std::string_view, const std::atomic<bool>&)> onFetchWaveTracks;
    std::function<yw::ApiResult<std::string>(std::string_view, uint32_t, const std::atomic<bool>&)> onResolveUrl;
    std::function<yw::ApiResult<std::vector<uint8_t>>(std::string_view, const std::atomic<bool>&)> onDownloadMp3;
    std::function<yw::ApiResult<bool>(std::string_view, std::string_view, std::string_view, double, const std::atomic<bool>&)> onSendFeedback;
    std::function<yw::ApiResult<bool>(std::string_view, std::string_view, bool, const std::atomic<bool>&)> onSetTrackLiked;
    std::function<yw::ApiResult<bool>(std::string_view, std::string_view, const std::atomic<bool>&)> onAddTrackDislike;
    std::function<yw::ApiResult<bool>(const yw::WaveSettings&, const std::atomic<bool>&)> onUpdateWaveSettings;

    template <typename Pred>
    bool WaitUntil(Pred&& pred, std::chrono::milliseconds timeout = std::chrono::milliseconds(2500)) {
        std::unique_lock<std::mutex> lock(mutex);
        return cv.wait_for(lock, timeout, std::forward<Pred>(pred));
    }
};

class FakeYandexClient final : public yw::IYandexClient {
public:
    explicit FakeYandexClient(std::shared_ptr<SharedFakeState> state)
        : state_(std::move(state)) {}

    yw::ApiResult<yw::AccountStatus> GetAccountStatus(const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<yw::AccountStatus>(const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            ++state_->accountStatusCalls;
            handler = state_->onAccountStatus;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<yw::AccountStatus> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(cancel);
        }
        yw::ApiResult<yw::AccountStatus> ok;
        ok.value = yw::AccountStatus{"100500", true};
        return ok;
    }

    yw::ApiResult<yw::WaveBatch> FetchWaveTracks(
        std::string_view lastTrackId,
        const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<yw::WaveBatch>(std::string_view, const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->fetchWaveCalls.emplace_back(lastTrackId);
            handler = state_->onFetchWaveTracks;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<yw::WaveBatch> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(lastTrackId, cancel);
        }
        yw::ApiResult<yw::WaveBatch> err;
        err.errorStatus = yw::StatusCode::NetworkError;
        err.errorMessage = "Нет связи с Яндекс Музыкой";
        return err;
    }

    yw::ApiResult<std::string> ResolveTrackMp3Url(
        std::string_view trackId,
        uint32_t preferredBitrateKbps,
        const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<std::string>(std::string_view, uint32_t, const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->resolveUrlCalls.emplace_back(std::string(trackId), preferredBitrateKbps);
            handler = state_->onResolveUrl;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<std::string> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(trackId, preferredBitrateKbps, cancel);
        }
        yw::ApiResult<std::string> ok;
        ok.value = "https://cdn.example/" + std::string(trackId) + ".mp3";
        return ok;
    }

    yw::ApiResult<std::vector<uint8_t>> DownloadMp3Bytes(
        std::string_view url,
        const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<std::vector<uint8_t>>(std::string_view, const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->downloadCalls.emplace_back(url);
            handler = state_->onDownloadMp3;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<std::vector<uint8_t>> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(url, cancel);
        }
        yw::ApiResult<std::vector<uint8_t>> ok;
        ok.value = MakeSyntheticMp3Bytes(40, 'A');
        return ok;
    }

    yw::ApiResult<bool> SendFeedback(
        std::string_view type,
        std::string_view trackIdWithAlbum,
        std::string_view batchId,
        double playedSeconds,
        const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<bool>(
            std::string_view, std::string_view, std::string_view, double, const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->feedbackCalls.push_back(FeedbackRecord{
                std::string(type),
                std::string(trackIdWithAlbum),
                std::string(batchId),
                playedSeconds,
            });
            handler = state_->onSendFeedback;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<bool> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(type, trackIdWithAlbum, batchId, playedSeconds, cancel);
        }
        yw::ApiResult<bool> ok;
        ok.value = true;
        return ok;
    }

    yw::ApiResult<bool> SetTrackLiked(
        std::string_view uid,
        std::string_view trackId,
        bool liked,
        const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<bool>(std::string_view, std::string_view, bool, const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->likeCalls.push_back(LikeRecord{std::string(uid), std::string(trackId), liked});
            handler = state_->onSetTrackLiked;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<bool> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(uid, trackId, liked, cancel);
        }
        yw::ApiResult<bool> ok;
        ok.value = true;
        return ok;
    }

    yw::ApiResult<bool> AddTrackDislike(
        std::string_view uid,
        std::string_view trackId,
        const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<bool>(std::string_view, std::string_view, const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->dislikeCalls.push_back(DislikeRecord{std::string(uid), std::string(trackId)});
            handler = state_->onAddTrackDislike;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<bool> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(uid, trackId, cancel);
        }
        yw::ApiResult<bool> ok;
        ok.value = true;
        return ok;
    }

    yw::ApiResult<bool> UpdateWaveSettings(
        const yw::WaveSettings& settings,
        const std::atomic<bool>& cancel) override {
        std::function<yw::ApiResult<bool>(const yw::WaveSettings&, const std::atomic<bool>&)> handler;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            state_->settingsCalls.push_back(settings);
            handler = state_->onUpdateWaveSettings;
        }
        state_->cv.notify_all();
        if (cancel.load(std::memory_order_acquire)) {
            yw::ApiResult<bool> res;
            res.cancelled = true;
            return res;
        }
        if (handler) {
            return handler(settings, cancel);
        }
        yw::ApiResult<bool> ok;
        ok.value = true;
        return ok;
    }

private:
    std::shared_ptr<SharedFakeState> state_;
};

template <typename Pred>
yw::StateSnapshot WaitForSnapshot(
    yw::WaveController& controller,
    Pred&& pred,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(2500)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        auto snap = controller.GetSnapshot();
        if (pred(snap)) {
            return snap;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    auto finalSnap = controller.GetSnapshot();
    REQUIRE(pred(finalSnap));
    return finalSnap;
}

yw::Config MakeValidConfig(bool pauseWhenInactive = true) {
    yw::Config cfg;
    cfg.oauthToken = "y0_TEST_WAVE_TOKEN";
    cfg.streamPort = 0;
    cfg.preferredBitrateKbps = 192;
    cfg.pauseWhenInactive = pauseWhenInactive;
    cfg.stationName = "Моя волна";
    return cfg;
}

} // namespace

TEST_CASE("Startup_AuthenticatesFetchesTracksAndPrefetchesNext", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("Empty OAuth token sets MissingToken immediately without network calls") {
        auto fake = std::make_shared<SharedFakeState>();
        yw::AudioStreamServer server;
        yw::Config cfg = MakeValidConfig(true);
        cfg.oauthToken.clear();

        yw::WaveController controller(cfg, std::make_unique<FakeYandexClient>(fake), server);
        controller.Start();

        const auto snap = controller.GetSnapshot();
        REQUIRE(snap.status == yw::StatusCode::MissingToken);
        REQUIRE(snap.errorMessage == "Нужен OAuth-токен в config.json");

        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            REQUIRE(fake->accountStatusCalls == 0);
            REQUIRE(fake->fetchWaveCalls.empty());
        }
        controller.Stop();
    }

    SECTION("Valid token authenticates, sends radioStarted/trackStarted, loads track 0, and prefetches track 1") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "batch-init";
            batch.tracks = {
                MakeTrack("t1", "a1", "Группа крови", "Кино"),
                MakeTrack("t2", "a2", "Звезда по имени Солнце", "Кино"),
                MakeTrack("t3", "a3", "Перемен", "Кино"),
                MakeTrack("t4", "a4", "Спокойная ночь", "Кино"),
            };
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(true),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        const auto snap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.revision > 0;
        });
        REQUIRE(snap.track.title == "Группа крови");
        REQUIRE(snap.track.artist == "Кино");
        REQUIRE(snap.status == yw::StatusCode::Paused);
        REQUIRE(server.IsPaused());

        // Prefetch for t2 should complete shortly after track 1 loads
        REQUIRE(fake->WaitUntil([&]() { return fake->downloadCalls.size() >= 2; }));

        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            REQUIRE(fake->accountStatusCalls == 1);
            REQUIRE(fake->fetchWaveCalls == std::vector<std::string>{""});
            REQUIRE(fake->resolveUrlCalls.size() == 2);
            REQUIRE(fake->resolveUrlCalls[0].first == "t1");
            REQUIRE(fake->resolveUrlCalls[1].first == "t2");
            REQUIRE(fake->feedbackCalls.size() == 2);
            REQUIRE(fake->feedbackCalls[0].type == "radioStarted");
            REQUIRE(fake->feedbackCalls[0].trackIdWithAlbum.empty());
            REQUIRE(fake->feedbackCalls[0].batchId == "batch-init");
            REQUIRE(fake->feedbackCalls[1].type == "trackStarted");
            REQUIRE(fake->feedbackCalls[1].trackIdWithAlbum == "t1:a1");
            REQUIRE(fake->feedbackCalls[1].batchId == "batch-init");
        }

        controller.Stop();
        server.Stop();
    }
}

TEST_CASE("SetStationActive_PausesAndResumesPlayback", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    auto fake = std::make_shared<SharedFakeState>();
    fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
        yw::ApiResult<yw::WaveBatch> res;
        yw::WaveBatch batch;
        batch.batchId = "batch-pause";
        batch.tracks = {
            MakeTrack("t1", "a1", "Track One", "Artist One"),
            MakeTrack("t2", "a2", "Track Two", "Artist Two"),
            MakeTrack("t3", "a3", "Track Three", "Artist Three"),
        };
        res.value = std::move(batch);
        return res;
    };

    yw::AudioStreamServer server;
    REQUIRE(server.Start(0));

    yw::WaveController controller(
        MakeValidConfig(true),
        std::make_unique<FakeYandexClient>(fake),
        server);
    controller.Start();

    WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
        return s.track.id == "t1" && s.status == yw::StatusCode::Paused;
    });
    REQUIRE(server.IsPaused());

    SocketGuard client = ConnectLoopback(server.BoundPort());
    SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    std::vector<uint8_t> streamBuf;
    REQUIRE(ReadHttpHeaderAndAppendBody(client.sock, streamBuf).find("200 OK") != std::string::npos);

    // While inactive/paused, only silent frames arrive and playedSeconds stays 0
    std::vector<ObservedFrame> initialSilent;
    REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, initialSilent, 4, 1000));
    REQUIRE(std::all_of(initialSilent.begin(), initialSilent.end(), [](const ObservedFrame& f) {
        return f.isSilent;
    }));
    REQUIRE(server.CurrentPlayedSeconds() == 0.0);

    // Activate station -> resumes without losing track
    controller.SetStationActive(true);
    const auto activeSnap = controller.GetSnapshot();
    REQUIRE(activeSnap.stationActive);
    REQUIRE(activeSnap.status == yw::StatusCode::Ready);
    REQUIRE_FALSE(server.IsPaused());

    std::vector<ObservedFrame> activeFrames;
    const auto playDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1200);
    bool sawAudio = false;
    while (!sawAudio && std::chrono::steady_clock::now() < playDeadline) {
        std::vector<ObservedFrame> batch;
        if (!ReadAtLeastFrames(client.sock, streamBuf, batch, 1, 200)) {
            break;
        }
        for (const auto& f : batch) {
            activeFrames.push_back(f);
            if (!f.isSilent && f.marker == 'A') {
                sawAudio = true;
            }
        }
    }
    REQUIRE(sawAudio);
    REQUIRE(server.CurrentPlayedSeconds() > 0.0);

    // Pause again -> position freezes, status becomes Paused, track preserved
    controller.SetStationActive(false);
    const auto pausedSnap = controller.GetSnapshot();
    REQUIRE_FALSE(pausedSnap.stationActive);
    REQUIRE(pausedSnap.status == yw::StatusCode::Paused);
    REQUIRE(pausedSnap.track.id == "t1");
    REQUIRE(server.IsPaused());

    const double frozenSeconds = server.CurrentPlayedSeconds();
    std::vector<ObservedFrame> duringPause;
    REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, duringPause, 5, 1000));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    REQUIRE(server.CurrentPlayedSeconds() == frozenSeconds);

    // Resume again -> restores Ready and advances past frozenSeconds without refetching
    controller.SetStationActive(true);
    const auto resumedSnap = controller.GetSnapshot();
    REQUIRE(resumedSnap.stationActive);
    REQUIRE(resumedSnap.status == yw::StatusCode::Ready);
    REQUIRE(resumedSnap.track.id == "t1");
    REQUIRE_FALSE(server.IsPaused());

    const auto resumeDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1200);
    while (server.CurrentPlayedSeconds() <= frozenSeconds &&
           std::chrono::steady_clock::now() < resumeDeadline) {
        std::vector<ObservedFrame> batch;
        ReadAtLeastFrames(client.sock, streamBuf, batch, 1, 100);
    }
    REQUIRE(server.CurrentPlayedSeconds() > frozenSeconds);

    {
        std::lock_guard<std::mutex> lock(fake->mutex);
        REQUIRE(fake->fetchWaveCalls.size() == 1);
    }

    controller.Stop();
    server.Stop();
}

TEST_CASE("RapidSkipSpam_CoalescesSkipsAndNeverDuplicatesFeedback", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("5 rapid RequestSkip calls coalesce into a single skip with 1 skip feedback") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "batch-skip";
            batch.tracks = {
                MakeTrack("t1", "a1", "Track 1", "Artist"),
                MakeTrack("t2", "a2", "Track 2", "Artist"),
                MakeTrack("t3", "a3", "Track 3", "Artist"),
                MakeTrack("t4", "a4", "Track 4", "Artist"),
                MakeTrack("t5", "a5", "Track 5", "Artist"),
                MakeTrack("t6", "a6", "Track 6", "Artist"),
            };
            res.value = std::move(batch);
            return res;
        };
        fake->onSendFeedback = [](
            std::string_view type,
            std::string_view,
            std::string_view,
            double,
            const std::atomic<bool>&) {
            if (type == "skip") {
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            yw::ApiResult<bool> ok;
            ok.value = true;
            return ok;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server,
            nullptr,
            std::chrono::milliseconds(250));
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(fake->WaitUntil([&]() { return fake->downloadCalls.size() >= 2; }));

        for (int i = 0; i < 5; ++i) {
            controller.RequestSkip();
        }

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t2" && s.status == yw::StatusCode::Ready;
        });

        // Allow any stray queued work (if not coalesced) to settle briefly
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        REQUIRE(controller.GetSnapshot().track.id == "t2");

        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            int skipCountT1 = 0;
            int totalSkipCount = 0;
            for (const auto& fb : fake->feedbackCalls) {
                if (fb.type == "skip") {
                    ++totalSkipCount;
                    if (fb.trackIdWithAlbum == "t1:a1") {
                        ++skipCountT1;
                    }
                }
            }
            REQUIRE(skipCountT1 == 1);
            REQUIRE(totalSkipCount == 1);
        }

        controller.Stop();
        server.Stop();
    }

    SECTION("Skipping past debounce window advances again and refills queue when <= 2 remain") {
        auto fake = std::make_shared<SharedFakeState>();
        std::atomic<int> batchNum{0};
        fake->onFetchWaveTracks = [&batchNum](std::string_view, const std::atomic<bool>&) {
            const int n = batchNum.fetch_add(1, std::memory_order_acq_rel);
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            if (n == 0) {
                batch.batchId = "b1";
                batch.tracks = {
                    MakeTrack("t1", "a1", "T1", "A"),
                    MakeTrack("t2", "a2", "T2", "A"),
                    MakeTrack("t3", "a3", "T3", "A"),
                    MakeTrack("t4", "a4", "T4", "A"),
                };
            } else {
                batch.batchId = "b2";
                batch.tracks = {
                    MakeTrack("t5", "a5", "T5", "A"),
                    MakeTrack("t6", "a6", "T6", "A"),
                    MakeTrack("t7", "a7", "T7", "A"),
                };
            }
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server,
            nullptr,
            std::chrono::milliseconds(40));
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });

        controller.RequestSkip();
        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t2";
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        controller.RequestSkip();
        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t3";
        });

        // After advancing to t3, only t4 remained (<= 2), so refill with lastTrackId=="t4" fires
        REQUIRE(fake->WaitUntil([&]() { return fake->fetchWaveCalls.size() >= 2; }));
        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            REQUIRE(fake->fetchWaveCalls[0] == "");
            REQUIRE(fake->fetchWaveCalls[1] == "t4");
        }

        controller.Stop();
        server.Stop();
    }

    SECTION("Immediate valid skip right after a new track loads is not suppressed by previous skip window") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "batch-immediate";
            batch.tracks = {
                MakeTrack("t1", "a1", "Track 1", "Artist"),
                MakeTrack("t2", "a2", "Track 2", "Artist"),
                MakeTrack("t3", "a3", "Track 3", "Artist"),
                MakeTrack("t4", "a4", "Track 4", "Artist"),
            };
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        // Use default 350ms debounce window; skipping t2 immediately (<250ms) after t2 loads must succeed.
        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });

        controller.RequestSkip();
        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t2" && s.status == yw::StatusCode::Ready;
        });

        // Immediately skip newly loaded t2 within the 350ms window of t1's skip
        controller.RequestSkip();
        const auto snapT3 = WaitForSnapshot(
            controller,
            [](const yw::StateSnapshot& s) {
                return s.track.id == "t3" && s.status == yw::StatusCode::Ready;
            },
            std::chrono::milliseconds(250));
        REQUIRE(snapT3.track.id == "t3");

        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            int skipT1 = 0;
            int skipT2 = 0;
            for (const auto& fb : fake->feedbackCalls) {
                if (fb.type == "skip") {
                    if (fb.trackIdWithAlbum == "t1:a1") {
                        ++skipT1;
                    } else if (fb.trackIdWithAlbum == "t2:a2") {
                        ++skipT2;
                    }
                }
            }
            REQUIRE(skipT1 == 1);
            REQUIRE(skipT2 == 1);
        }

        controller.Stop();
        server.Stop();
    }
}

TEST_CASE("ToggleLike_UpdatesOptimisticallyAndRollsBackOnFailure", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("Optimistic toggle commits on success") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-like";
            batch.tracks = {
                MakeTrack("t1", "a1", "T1", "A", false),
                MakeTrack("t2", "a2", "T2", "A", false),
            };
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        const auto before = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE_FALSE(before.track.liked);

        controller.RequestToggleLike();
        const auto optimistic = controller.GetSnapshot();
        REQUIRE(optimistic.track.liked);
        REQUIRE(optimistic.revision > before.revision);

        REQUIRE(fake->WaitUntil([&]() { return fake->likeCalls.size() == 1; }));
        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            REQUIRE(fake->likeCalls[0].uid == "100500");
            REQUIRE(fake->likeCalls[0].trackId == "t1");
            REQUIRE(fake->likeCalls[0].liked == true);
        }
        REQUIRE(controller.GetSnapshot().track.liked);

        controller.Stop();
        server.Stop();
    }

    SECTION("Rolls back liked flag and sets errorMessage on API failure") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-like-fail";
            batch.tracks = {
                MakeTrack("t1", "a1", "T1", "A", false),
                MakeTrack("t2", "a2", "T2", "A", false),
            };
            res.value = std::move(batch);
            return res;
        };
        std::mutex gateMtx;
        std::condition_variable gateCv;
        bool releaseLike = false;
        fake->onSetTrackLiked = [&](std::string_view, std::string_view, bool, const std::atomic<bool>& cancel) {
            {
                std::unique_lock<std::mutex> lk(gateMtx);
                gateCv.wait_for(lk, std::chrono::seconds(2), [&]() {
                    return releaseLike || cancel.load(std::memory_order_acquire);
                });
            }
            yw::ApiResult<bool> err;
            err.errorStatus = yw::StatusCode::NetworkError;
            err.errorMessage = "Нет связи с Яндекс Музыкой";
            err.httpStatus = 500;
            return err;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });

        controller.RequestToggleLike();
        const auto optimistic = controller.GetSnapshot();
        REQUIRE(optimistic.track.liked == true);

        {
            std::lock_guard<std::mutex> lk(gateMtx);
            releaseLike = true;
        }
        gateCv.notify_all();

        const auto rolledBack = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return !s.track.liked && !s.errorMessage.empty();
        });
        REQUIRE_FALSE(rolledBack.track.liked);
        REQUIRE(rolledBack.status == yw::StatusCode::NetworkError);
        REQUIRE(rolledBack.errorMessage == "Нет связи с Яндекс Музыкой");
        REQUIRE(rolledBack.revision > optimistic.revision);

        controller.Stop();
        server.Stop();
    }

    SECTION("Failed like rollback for old track does not corrupt newly skipped track") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-like-stale";
            batch.tracks = {
                MakeTrack("t1", "a1", "T1", "A", false),
                MakeTrack("t2", "a2", "T2", "A", true),
                MakeTrack("t3", "a3", "T3", "A", false),
            };
            res.value = std::move(batch);
            return res;
        };

        std::mutex gateMtx;
        std::condition_variable gateCv;
        bool releaseLike = false;
        bool enteredLike = false;
        fake->onSetTrackLiked = [&](std::string_view, std::string_view, bool, const std::atomic<bool>& cancel) {
            {
                std::lock_guard<std::mutex> lk(gateMtx);
                enteredLike = true;
            }
            gateCv.notify_all();
            {
                std::unique_lock<std::mutex> lk(gateMtx);
                gateCv.wait_for(lk, std::chrono::seconds(2), [&]() {
                    return releaseLike || cancel.load(std::memory_order_acquire);
                });
            }
            yw::ApiResult<bool> err;
            err.errorStatus = yw::StatusCode::NetworkError;
            err.errorMessage = "Нет связи с Яндекс Музыкой";
            return err;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(fake->WaitUntil([&]() { return fake->downloadCalls.size() >= 2; }));

        controller.RequestToggleLike();
        {
            std::unique_lock<std::mutex> lk(gateMtx);
            REQUIRE(gateCv.wait_for(lk, std::chrono::seconds(2), [&]() { return enteredLike; }));
        }

        // Skip to t2 (whose liked==true) before t1's like failure resolves
        controller.RequestSkip();
        {
            std::lock_guard<std::mutex> lk(gateMtx);
            releaseLike = true;
        }
        gateCv.notify_all();

        const auto snapT2 = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t2";
        });
        // t2 must keep its own liked=true flag
        REQUIRE(snapT2.track.liked == true);

        controller.Stop();
        server.Stop();
    }
}

TEST_CASE("Dislike_CallsDislikeEndpointAndSkipsTrack", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    auto fake = std::make_shared<SharedFakeState>();
    fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
        yw::ApiResult<yw::WaveBatch> res;
        yw::WaveBatch batch;
        batch.batchId = "b-dislike";
        batch.tracks = {
            MakeTrack("t1", "a1", "Bad Track", "Artist", true),
            MakeTrack("t2", "a2", "Next Track", "Artist", false),
            MakeTrack("t3", "a3", "Third Track", "Artist", false),
        };
        res.value = std::move(batch);
        return res;
    };

    yw::AudioStreamServer server;
    REQUIRE(server.Start(0));

    yw::WaveController controller(
        MakeValidConfig(false),
        std::make_unique<FakeYandexClient>(fake),
        server);
    controller.Start();

    WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
        return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
    });
    REQUIRE(fake->WaitUntil([&]() { return fake->downloadCalls.size() >= 2; }));

    controller.RequestDislike();

    // Immediate optimistic dislike flag before skip completes (or check next track after skip)
    const auto afterSkip = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
        return s.track.id == "t2" && s.status == yw::StatusCode::Ready;
    });
    REQUIRE(afterSkip.track.id == "t2");
    REQUIRE_FALSE(afterSkip.track.disliked);

    REQUIRE(fake->WaitUntil([&]() {
        return !fake->dislikeCalls.empty() &&
               std::any_of(fake->feedbackCalls.begin(), fake->feedbackCalls.end(), [](const FeedbackRecord& f) {
                   return f.type == "skip" && f.trackIdWithAlbum == "t1:a1";
               });
    }));

    {
        std::lock_guard<std::mutex> lock(fake->mutex);
        REQUIRE(fake->dislikeCalls.size() == 1);
        REQUIRE(fake->dislikeCalls[0].uid == "100500");
        REQUIRE(fake->dislikeCalls[0].trackId == "t1");
    }

    controller.Stop();
    server.Stop();
}

TEST_CASE("UpdateWaveSettings_ClearsQueueFetchesFreshBatchAndRollsBackOnError", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("Rejects invalid WaveSettings without network call") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b1";
            batch.tracks = {
                MakeTrack("t1", "a1", "T1", "A"),
                MakeTrack("t2", "a2", "T2", "A"),
            };
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });

        controller.RequestSetWaveSettings(yw::WaveSettings{"bogus", "default", "any"});
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        const auto snap = controller.GetSnapshot();
        REQUIRE(snap.settings == yw::WaveSettings{"all", "default", "any"});
        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            REQUIRE(fake->settingsCalls.empty());
        }

        controller.Stop();
        server.Stop();
    }

    SECTION("Success clears queued old tracks, fetches fresh batch, and plays new tracks next") {
        auto fake = std::make_shared<SharedFakeState>();
        std::atomic<int> waveFetchCount{0};
        fake->onFetchWaveTracks = [&waveFetchCount](std::string_view, const std::atomic<bool>&) {
            const int idx = waveFetchCount.fetch_add(1, std::memory_order_acq_rel);
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            if (idx == 0) {
                batch.batchId = "old-batch";
                batch.tracks = {
                    MakeTrack("old1", "a1", "Old 1", "A"),
                    MakeTrack("old2", "a2", "Old 2", "A"),
                    MakeTrack("old3", "a3", "Old 3", "A"),
                    MakeTrack("old4", "a4", "Old 4", "A"),
                };
            } else {
                batch.batchId = "new-batch";
                batch.tracks = {
                    MakeTrack("new1", "na1", "New 1", "B"),
                    MakeTrack("new2", "na2", "New 2", "B"),
                    MakeTrack("new3", "na3", "New 3", "B"),
                    MakeTrack("new4", "na4", "New 4", "B"),
                };
            }
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "old1" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(fake->WaitUntil([&]() { return fake->downloadCalls.size() >= 2; }));

        const yw::WaveSettings target{"active", "discover", "russian"};
        controller.RequestSetWaveSettings(target);

        REQUIRE(controller.GetSnapshot().settings == target);
        REQUIRE(fake->WaitUntil([&]() {
            return fake->settingsCalls.size() == 1 && fake->fetchWaveCalls.size() >= 2;
        }));
        REQUIRE(fake->WaitUntil([&]() { return fake->downloadCalls.size() >= 3; }));

        controller.RequestSkip();
        const auto afterSkip = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "new1" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(afterSkip.settings == target);

        controller.Stop();
        server.Stop();
    }

    SECTION("Failure restores previous WaveSettings and records errorMessage") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b1";
            batch.tracks = {
                MakeTrack("t1", "a1", "T1", "A"),
                MakeTrack("t2", "a2", "T2", "A"),
                MakeTrack("t3", "a3", "T3", "A"),
            };
            res.value = std::move(batch);
            return res;
        };
        std::mutex gateMtx;
        std::condition_variable gateCv;
        bool releaseSettings = false;
        fake->onUpdateWaveSettings = [&](const yw::WaveSettings&, const std::atomic<bool>& cancel) {
            {
                std::unique_lock<std::mutex> lk(gateMtx);
                gateCv.wait_for(lk, std::chrono::seconds(2), [&]() {
                    return releaseSettings || cancel.load(std::memory_order_acquire);
                });
            }
            yw::ApiResult<bool> err;
            err.errorStatus = yw::StatusCode::NetworkError;
            err.errorMessage = "Нет связи с Яндекс Музыкой";
            err.httpStatus = 500;
            return err;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });

        const yw::WaveSettings prevSettings{"all", "default", "any"};
        controller.RequestSetWaveSettings(yw::WaveSettings{"sad", "favorite", "not-russian"});
        REQUIRE(controller.GetSnapshot().settings == yw::WaveSettings{"sad", "favorite", "not-russian"});

        {
            std::lock_guard<std::mutex> lk(gateMtx);
            releaseSettings = true;
        }
        gateCv.notify_all();

        const auto rolledBack = WaitForSnapshot(controller, [&](const yw::StateSnapshot& s) {
            return s.settings == prevSettings && !s.errorMessage.empty();
        });
        REQUIRE(rolledBack.settings == prevSettings);
        REQUIRE(rolledBack.errorMessage == "Нет связи с Яндекс Музыкой");

        controller.Stop();
        server.Stop();
    }

    SECTION("Clears stale prefetched queue when UpdateWaveSettings succeeds even if FetchWaveTracks fails") {
        auto fake = std::make_shared<SharedFakeState>();
        std::atomic<int> waveFetchCount{0};
        fake->onFetchWaveTracks = [&waveFetchCount](std::string_view, const std::atomic<bool>&) {
            const int idx = waveFetchCount.fetch_add(1, std::memory_order_acq_rel);
            if (idx == 0) {
                yw::ApiResult<yw::WaveBatch> res;
                yw::WaveBatch batch;
                batch.batchId = "old-batch";
                batch.tracks = {
                    MakeTrack("old1", "a1", "Old 1", "A"),
                    MakeTrack("old2", "a2", "Old 2", "A"),
                    MakeTrack("old3", "a3", "Old 3", "A"),
                    MakeTrack("old4", "a4", "Old 4", "A"),
                };
                res.value = std::move(batch);
                return res;
            }
            if (idx == 1) {
                yw::ApiResult<yw::WaveBatch> err;
                err.errorStatus = yw::StatusCode::NetworkError;
                err.errorMessage = "Нет связи с Яндекс Музыкой";
                err.httpStatus = 503;
                return err;
            }
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "new-batch";
            batch.tracks = {
                MakeTrack("new1", "na1", "New 1", "B"),
                MakeTrack("new2", "na2", "New 2", "B"),
                MakeTrack("new3", "na3", "New 3", "B"),
            };
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "old1" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(fake->WaitUntil([&]() { return fake->downloadCalls.size() >= 2; }));

        const yw::WaveSettings target{"active", "discover", "russian"};
        controller.RequestSetWaveSettings(target);

        const auto netErrSnap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.status == yw::StatusCode::NetworkError;
        });
        REQUIRE(netErrSnap.settings == target);

        controller.RequestSkip();
        const auto afterSkip = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "new1" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(afterSkip.settings == target);

        controller.Stop();
        server.Stop();
    }
}

TEST_CASE("CorruptMp3Download_SkipsGracefullyToNextTrack", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("Corrupt startup track 0 logs warning and recovers automatically to track 1") {
        TempLogFile logTmp("corrupt_mp3");
        yw::Logger logger;
        logger.Init(logTmp.file);

        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-corrupt";
            batch.tracks = {
                MakeTrack("bad1", "a1", "Corrupt Track", "Artist"),
                MakeTrack("good2", "a2", "Good Track", "Artist"),
                MakeTrack("good3", "a3", "Third Track", "Artist"),
            };
            res.value = std::move(batch);
            return res;
        };
        fake->onDownloadMp3 = [](std::string_view url, const std::atomic<bool>&) {
            yw::ApiResult<std::vector<uint8_t>> res;
            if (url.find("bad1") != std::string_view::npos) {
                res.value = std::vector<uint8_t>{0x01, 0x02, 0x03, 0x04, 0x05};
            } else {
                res.value = MakeSyntheticMp3Bytes(30, 'G');
            }
            return res;
        };

        yw::AudioStreamServer server(&logger);
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server,
            &logger);
        controller.Start();

        const auto snap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "good2" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(snap.track.title == "Good Track");

        controller.Stop();
        server.Stop();
        logger.Close();

        const std::string logContents = logTmp.ReadAll();
        REQUIRE(logContents.find("[WARN]") != std::string::npos);
    }

    SECTION("DownloadMp3Bytes failure on next track logs warning and skips to following track") {
        TempLogFile logTmp("dl_fail_skip");
        yw::Logger logger;
        logger.Init(logTmp.file);

        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-dl-fail";
            batch.tracks = {
                MakeTrack("t1", "a1", "Track 1", "Artist"),
                MakeTrack("fail2", "a2", "Fail 2", "Artist"),
                MakeTrack("good3", "a3", "Good 3", "Artist"),
            };
            res.value = std::move(batch);
            return res;
        };
        fake->onDownloadMp3 = [](std::string_view url, const std::atomic<bool>&) {
            if (url.find("fail2") != std::string_view::npos) {
                yw::ApiResult<std::vector<uint8_t>> err;
                err.errorStatus = yw::StatusCode::NetworkError;
                err.errorMessage = "Нет связи с Яндекс Музыкой";
                err.httpStatus = 500;
                return err;
            }
            yw::ApiResult<std::vector<uint8_t>> res;
            res.value = MakeSyntheticMp3Bytes(30, 'K');
            return res;
        };

        yw::AudioStreamServer server(&logger);
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server,
            &logger);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "t1" && s.status == yw::StatusCode::Ready;
        });

        controller.RequestSkip();
        const auto snap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "good3" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(snap.track.title == "Good 3");

        controller.Stop();
        server.Stop();
        logger.Close();
        REQUIRE(logTmp.ReadAll().find("[WARN]") != std::string::npos);
    }

    SECTION("Bounded retry prevents infinite loop when all tracks are corrupt") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-all-bad";
            batch.tracks = {
                MakeTrack("bad1", "a1", "Bad 1", "A"),
                MakeTrack("bad2", "a2", "Bad 2", "A"),
                MakeTrack("bad3", "a3", "Bad 3", "A"),
            };
            res.value = std::move(batch);
            return res;
        };
        fake->onDownloadMp3 = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<std::vector<uint8_t>> res;
            res.value = std::vector<uint8_t>{0x10, 0x20, 0x30};
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        const auto errSnap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.status == yw::StatusCode::NetworkError;
        });
        REQUIRE(errSnap.status == yw::StatusCode::NetworkError);
        REQUIRE_FALSE(errSnap.errorMessage.empty());

        const auto stopStart = std::chrono::steady_clock::now();
        controller.Stop();
        const auto elapsed = std::chrono::steady_clock::now() - stopStart;
        REQUIRE(elapsed < std::chrono::milliseconds(1000));

        server.Stop();
    }
}

TEST_CASE("Stop_ShutsDownCleanlyUnderOneSecond", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    auto fake = std::make_shared<SharedFakeState>();
    std::atomic<bool> insideNetworkCall{false};
    fake->onAccountStatus = [&insideNetworkCall](const std::atomic<bool>& cancel) {
        insideNetworkCall.store(true, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!cancel.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        yw::ApiResult<yw::AccountStatus> res;
        res.cancelled = true;
        return res;
    };

    yw::AudioStreamServer server;
    REQUIRE(server.Start(0));

    yw::WaveController controller(
        MakeValidConfig(false),
        std::make_unique<FakeYandexClient>(fake),
        server);
    controller.Start();

    const auto waitStart = std::chrono::steady_clock::now();
    while (!insideNetworkCall.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() - waitStart < std::chrono::seconds(2)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(insideNetworkCall.load(std::memory_order_acquire));

    const auto stopStart = std::chrono::steady_clock::now();
    controller.Stop();
    const auto stopElapsed = std::chrono::steady_clock::now() - stopStart;

    REQUIRE(stopElapsed < std::chrono::milliseconds(1000));
    server.Stop();
}

TEST_CASE("DestroyingWaveControllerWhileStreamServerRuns_IsSafe", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    auto fake = std::make_shared<SharedFakeState>();
    fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
        yw::ApiResult<yw::WaveBatch> res;
        yw::WaveBatch batch;
        batch.batchId = "b-life";
        batch.tracks = {
            MakeTrack("short", "a1", "Short", "Artist"),
            MakeTrack("next", "a2", "Next", "Artist"),
        };
        res.value = std::move(batch);
        return res;
    };
    fake->onDownloadMp3 = [](std::string_view, const std::atomic<bool>&) {
        yw::ApiResult<std::vector<uint8_t>> res;
        res.value = MakeSyntheticMp3Bytes(3, 'L');
        return res;
    };

    yw::AudioStreamServer server;
    REQUIRE(server.Start(0));

    SocketGuard client = ConnectLoopback(server.BoundPort());
    SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    std::vector<uint8_t> streamBuf;
    REQUIRE(ReadHttpHeaderAndAppendBody(client.sock, streamBuf).find("200 OK") != std::string::npos);

    {
        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();
        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "short" && s.status == yw::StatusCode::Ready;
        });
        // Destroy controller while AudioStreamServer continues running and streaming frames
    }

    std::vector<ObservedFrame> silentAfterDestroy;
    REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, silentAfterDestroy, 2, 1000));
    server.Stop();
}

TEST_CASE("TrackCompletion_AndErrorTransitions", "[WaveController]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("Natural track end sends trackFinished feedback and advances to prefetched track") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-end";
            batch.tracks = {
                MakeTrack("short1", "a1", "Short 1", "Artist"),
                MakeTrack("next2", "a2", "Next 2", "Artist"),
                MakeTrack("next3", "a3", "Next 3", "Artist"),
                MakeTrack("next4", "a4", "Next 4", "Artist"),
            };
            res.value = std::move(batch);
            return res;
        };
        fake->onDownloadMp3 = [](std::string_view url, const std::atomic<bool>&) {
            yw::ApiResult<std::vector<uint8_t>> res;
            if (url.find("short1") != std::string_view::npos) {
                res.value = MakeSyntheticMp3Bytes(3, 'S');
            } else {
                res.value = MakeSyntheticMp3Bytes(40, 'N');
            }
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "short1" && s.status == yw::StatusCode::Ready;
        });

        SocketGuard client = ConnectLoopback(server.BoundPort());
        SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        std::vector<uint8_t> streamBuf;
        REQUIRE(ReadHttpHeaderAndAppendBody(client.sock, streamBuf).find("200 OK") != std::string::npos);

        std::vector<ObservedFrame> frames;
        REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, frames, 6, 1500));

        const auto nextSnap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "next2" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(nextSnap.track.title == "Next 2");

        REQUIRE(fake->WaitUntil([&]() {
            return std::any_of(fake->feedbackCalls.begin(), fake->feedbackCalls.end(), [](const FeedbackRecord& f) {
                return f.type == "trackFinished" && f.trackIdWithAlbum == "short1:a1";
            });
        }));

        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            auto it = std::find_if(fake->feedbackCalls.begin(), fake->feedbackCalls.end(), [](const FeedbackRecord& f) {
                return f.type == "trackFinished" && f.trackIdWithAlbum == "short1:a1";
            });
            REQUIRE(it != fake->feedbackCalls.end());
            REQUIRE(it->playedSeconds > 0.0);
        }

        controller.Stop();
        server.Stop();
    }

    SECTION("AuthError sets Russian message and stops hammering API") {
        auto fake = std::make_shared<SharedFakeState>();
        fake->onAccountStatus = [](const std::atomic<bool>&) {
            yw::ApiResult<yw::AccountStatus> err;
            err.errorStatus = yw::StatusCode::AuthError;
            err.errorMessage = "Токен недействителен или истёк";
            err.httpStatus = 401;
            return err;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        const auto snap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.status == yw::StatusCode::AuthError;
        });
        REQUIRE(snap.errorMessage == "Токен недействителен или истёк");

        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        {
            std::lock_guard<std::mutex> lock(fake->mutex);
            REQUIRE(fake->accountStatusCalls == 1);
        }

        controller.Stop();
        server.Stop();
    }

    SECTION("NetworkError transitions to Russian message and recovers with exponential backoff") {
        auto fake = std::make_shared<SharedFakeState>();
        std::atomic<int> attempts{0};
        fake->onAccountStatus = [&attempts](const std::atomic<bool>&) {
            const int attempt = attempts.fetch_add(1, std::memory_order_acq_rel);
            if (attempt < 2) {
                yw::ApiResult<yw::AccountStatus> err;
                err.errorStatus = yw::StatusCode::NetworkError;
                err.errorMessage = "Нет связи с Яндекс Музыкой";
                err.httpStatus = 503;
                return err;
            }
            yw::ApiResult<yw::AccountStatus> ok;
            ok.value = yw::AccountStatus{"100500", true};
            return ok;
        };
        fake->onFetchWaveTracks = [](std::string_view, const std::atomic<bool>&) {
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-recover";
            batch.tracks = {
                MakeTrack("t1", "a1", "Recovered", "Artist"),
                MakeTrack("t2", "a2", "Next", "Artist"),
            };
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        const auto netErr = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.status == yw::StatusCode::NetworkError;
        });
        REQUIRE(netErr.errorMessage == "Нет связи с Яндекс Музыкой");

        const auto recovered = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.status == yw::StatusCode::Ready && s.track.id == "t1";
        });
        REQUIRE(recovered.errorMessage.empty());
        REQUIRE(attempts.load(std::memory_order_acquire) >= 3);

        controller.Stop();
        server.Stop();
    }

    SECTION("Mid-session NetworkError on track transition recovers automatically via backoff") {
        auto fake = std::make_shared<SharedFakeState>();
        std::atomic<int> fetchCount{0};
        fake->onFetchWaveTracks = [&fetchCount](std::string_view, const std::atomic<bool>&) {
            const int n = fetchCount.fetch_add(1, std::memory_order_acq_rel);
            if (n == 0) {
                yw::ApiResult<yw::WaveBatch> res;
                yw::WaveBatch batch;
                batch.batchId = "b-one";
                batch.tracks = { MakeTrack("only1", "a1", "Only 1", "Artist") };
                res.value = std::move(batch);
                return res;
            }
            if (n == 1) {
                yw::ApiResult<yw::WaveBatch> err;
                err.errorStatus = yw::StatusCode::NetworkError;
                err.errorMessage = "Нет связи с Яндекс Музыкой";
                err.httpStatus = 502;
                return err;
            }
            yw::ApiResult<yw::WaveBatch> res;
            yw::WaveBatch batch;
            batch.batchId = "b-two";
            batch.tracks = {
                MakeTrack("rec2", "a2", "Recovered 2", "Artist"),
                MakeTrack("rec3", "a3", "Recovered 3", "Artist"),
            };
            res.value = std::move(batch);
            return res;
        };

        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));

        yw::WaveController controller(
            MakeValidConfig(false),
            std::make_unique<FakeYandexClient>(fake),
            server);
        controller.Start();

        WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "only1" && s.status == yw::StatusCode::Ready;
        });

        controller.RequestSkip();
        const auto errSnap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.status == yw::StatusCode::NetworkError;
        });
        REQUIRE(errSnap.errorMessage == "Нет связи с Яндекс Музыкой");

        const auto recoveredSnap = WaitForSnapshot(controller, [](const yw::StateSnapshot& s) {
            return s.track.id == "rec2" && s.status == yw::StatusCode::Ready;
        });
        REQUIRE(recoveredSnap.errorMessage.empty());

        controller.Stop();
        server.Stop();
    }
}
