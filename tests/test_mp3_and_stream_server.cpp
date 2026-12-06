#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/AudioStreamServer.hpp"
#include "core/Logger.hpp"
#include "core/Mp3FrameSanitizer.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

constexpr size_t kMpeg1_192_44100_FrameSize = 626;
constexpr double kMpeg1_44100_FrameDurationMs = (1152.0 * 1000.0) / 44100.0;
constexpr std::string_view kExpectedHttpHeader =
    "HTTP/1.1 200 OK\r\n"
    "Content-Type: audio/mpeg\r\n"
    "Cache-Control: no-cache\r\n"
    "Connection: close\r\n\r\n";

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

std::vector<uint8_t> MakeMpeg1Layer3Frame(
    uint8_t marker,
    uint8_t sequenceTag,
    uint8_t padding = 0) {
    const size_t size = kMpeg1_192_44100_FrameSize + (padding ? 1u : 0u);
    std::vector<uint8_t> frame(size, marker);
    frame[0] = 0xFF;
    frame[1] = 0xFB; // MPEG-1, Layer III, no CRC
    frame[2] = static_cast<uint8_t>(0xB0 | ((padding & 0x01) << 1)); // 192 kbps, 44100 Hz
    frame[3] = 0x00;
    frame[4] = marker;
    frame[5] = sequenceTag;
    return frame;
}

std::vector<uint8_t> MakeMpeg2Layer364Kbps22050Frame(uint8_t marker) {
    // MPEG-2 (version bits 10), Layer III (01), no CRC (1) -> 0xF3
    // Bitrate index 8 (64 kbps in MPEG-2 L3), sampleRate index 0 (22050 Hz), padding 0 -> 0x80
    constexpr size_t size = (72000u * 64u) / 22050u; // 208 bytes
    std::vector<uint8_t> frame(size, marker);
    frame[0] = 0xFF;
    frame[1] = 0xF3;
    frame[2] = 0x80;
    frame[3] = 0x00;
    return frame;
}

std::vector<uint8_t> MakeSyntheticMp3Bytes(size_t frameCount, uint8_t marker) {
    std::vector<uint8_t> bytes;
    bytes.reserve(frameCount * kMpeg1_192_44100_FrameSize);
    for (size_t i = 0; i < frameCount; ++i) {
        const auto frame = MakeMpeg1Layer3Frame(marker, static_cast<uint8_t>(i & 0xFF));
        bytes.insert(bytes.end(), frame.begin(), frame.end());
    }
    return bytes;
}

std::shared_ptr<const yw::SanitizedTrack> MakeSyntheticTrack(size_t frameCount, uint8_t marker) {
    const auto bytes = MakeSyntheticMp3Bytes(frameCount, marker);
    auto track = std::make_shared<yw::SanitizedTrack>(yw::SanitizeMp3Buffer(bytes));
    REQUIRE(track->frames.size() == frameCount);
    return track;
}

std::vector<uint8_t> MakeId3v2Tag(size_t bodySize, bool withFooter) {
    std::vector<uint8_t> tag;
    tag.reserve(10 + bodySize + (withFooter ? 10 : 0));
    tag.push_back('I');
    tag.push_back('D');
    tag.push_back('3');
    tag.push_back(4); // ID3v2.4
    tag.push_back(0);
    tag.push_back(withFooter ? 0x10 : 0x00);
    tag.push_back(static_cast<uint8_t>((bodySize >> 21) & 0x7F));
    tag.push_back(static_cast<uint8_t>((bodySize >> 14) & 0x7F));
    tag.push_back(static_cast<uint8_t>((bodySize >> 7) & 0x7F));
    tag.push_back(static_cast<uint8_t>(bodySize & 0x7F));
    tag.insert(tag.end(), bodySize, 'X');
    if (withFooter) {
        tag.push_back('3');
        tag.push_back('D');
        tag.push_back('I');
        tag.insert(tag.end(), 7, 0x00);
    }
    return tag;
}

std::vector<uint8_t> MakeId3v1Tag() {
    std::vector<uint8_t> tag(128, 'Y');
    tag[0] = 'T';
    tag[1] = 'A';
    tag[2] = 'G';
    return tag;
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
        return -2; // timeout or select error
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
    uint8_t seq{0};
    bool isSilent{false};
};

std::vector<ObservedFrame> PopCompleteFrames(std::vector<uint8_t>& streamBuf) {
    std::vector<ObservedFrame> out;
    size_t pos = 0;
    while (pos + kMpeg1_192_44100_FrameSize <= streamBuf.size()) {
        REQUIRE(streamBuf[pos] == 0xFF);
        REQUIRE(streamBuf[pos + 1] == 0xFB);
        REQUIRE((streamBuf[pos + 2] & 0xFC) == 0xB0);
        const bool allZero = std::all_of(
            streamBuf.begin() + static_cast<ptrdiff_t>(pos + 4),
            streamBuf.begin() + static_cast<ptrdiff_t>(pos + kMpeg1_192_44100_FrameSize),
            [](uint8_t b) { return b == 0x00; });

        ObservedFrame f;
        f.marker = streamBuf[pos + 4];
        f.seq = streamBuf[pos + 5];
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
    auto poppedInitial = PopCompleteFrames(streamBuf);
    outFrames.insert(outFrames.end(), poppedInitial.begin(), poppedInitial.end());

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

} // namespace

TEST_CASE("SanitizeMp3Buffer_StripsId3v2PrefixAndId3v1Suffix", "[Mp3FrameSanitizer]") {
    SECTION("Strips leading ID3v2 tag and trailing ID3v1 tag, preserving exact MPEG frames") {
        const auto id3v2 = MakeId3v2Tag(256, false);
        const auto framesBytes = MakeSyntheticMp3Bytes(4, 'A');
        const auto id3v1 = MakeId3v1Tag();

        std::vector<uint8_t> input;
        input.insert(input.end(), id3v2.begin(), id3v2.end());
        input.insert(input.end(), framesBytes.begin(), framesBytes.end());
        input.insert(input.end(), id3v1.begin(), id3v1.end());

        const yw::SanitizedTrack track = yw::SanitizeMp3Buffer(input);

        REQUIRE(track.frames.size() == 4);
        REQUIRE(track.rawFrames == framesBytes);
        REQUIRE(track.rawFrames.size() == 4 * kMpeg1_192_44100_FrameSize);

        for (size_t i = 0; i < 4; ++i) {
            REQUIRE(track.frames[i].offset == i * kMpeg1_192_44100_FrameSize);
            REQUIRE(track.frames[i].size == kMpeg1_192_44100_FrameSize);
            REQUIRE(track.frames[i].sampleRate == 44100);
            REQUIRE(track.frames[i].bitrateKbps == 192);
            REQUIRE_THAT(
                track.frames[i].durationMs,
                Catch::Matchers::WithinAbs(kMpeg1_44100_FrameDurationMs, 1e-4));
        }
        REQUIRE_THAT(
            track.totalDurationSec,
            Catch::Matchers::WithinAbs((4.0 * kMpeg1_44100_FrameDurationMs) / 1000.0, 1e-6));
    }

    SECTION("Strips consecutive ID3v2 tags including footer flag 0x10 and handles padding bit") {
        const auto id3v2WithFooter = MakeId3v2Tag(128, true);
        const auto id3v2Second = MakeId3v2Tag(32, false);
        const auto f0 = MakeMpeg1Layer3Frame('P', 0, 1); // 627 bytes
        const auto f1 = MakeMpeg1Layer3Frame('P', 1, 0); // 626 bytes

        std::vector<uint8_t> input;
        input.insert(input.end(), id3v2WithFooter.begin(), id3v2WithFooter.end());
        input.insert(input.end(), id3v2Second.begin(), id3v2Second.end());
        input.insert(input.end(), f0.begin(), f0.end());
        input.insert(input.end(), f1.begin(), f1.end());

        const yw::SanitizedTrack track = yw::SanitizeMp3Buffer(input);
        REQUIRE(track.frames.size() == 2);
        REQUIRE(track.frames[0].offset == 0);
        REQUIRE(track.frames[0].size == 627);
        REQUIRE(track.frames[1].offset == 627);
        REQUIRE(track.frames[1].size == 626);
        REQUIRE(track.rawFrames.size() == 1253);
    }

    SECTION("MakeSilentMp3Frame produces valid MPEG-1 Layer III frame") {
        const auto silent = yw::MakeSilentMp3Frame();
        REQUIRE(silent.size() == kMpeg1_192_44100_FrameSize);
        REQUIRE(silent[0] == 0xFF);
        REQUIRE(silent[1] == 0xFB);

        const auto sanitized = yw::SanitizeMp3Buffer(silent);
        REQUIRE(sanitized.frames.size() == 1);
        REQUIRE(sanitized.frames[0].size == kMpeg1_192_44100_FrameSize);
        REQUIRE(sanitized.frames[0].sampleRate == 44100);
        REQUIRE(sanitized.frames[0].bitrateKbps == 192);

        const auto silent48k = yw::MakeSilentMp3Frame(48000, 192);
        REQUIRE(silent48k.size() == 576);
        const auto sanitized48k = yw::SanitizeMp3Buffer(silent48k);
        REQUIRE(sanitized48k.frames.size() == 1);
        REQUIRE(sanitized48k.frames[0].sampleRate == 48000);
    }
}

TEST_CASE("SanitizeMp3Buffer_HandlesTruncatedOrGarbagePayload", "[Mp3FrameSanitizer]") {
    SECTION("Empty or pure garbage with false sync yields empty sanitized track") {
        REQUIRE(yw::SanitizeMp3Buffer({}).frames.empty());

        std::vector<uint8_t> garbage(512, 0x33);
        // Inject a false sync inside garbage that does not land on another valid frame or EOF
        garbage[10] = 0xFF;
        garbage[11] = 0xFB;
        garbage[12] = 0xB0;
        garbage[13] = 0x00;

        const auto result = yw::SanitizeMp3Buffer(garbage);
        REQUIRE(result.frames.empty());
        REQUIRE(result.rawFrames.empty());
        REQUIRE(result.totalDurationSec == 0.0);
    }

    SECTION("Skips leading garbage with false sync and drops truncated trailing frame") {
        std::vector<uint8_t> leadingGarbage(700, 0x22);
        leadingGarbage[15] = 0xFF;
        leadingGarbage[16] = 0xFB;
        leadingGarbage[17] = 0xB0;
        leadingGarbage[18] = 0x00;

        const auto validFrames = MakeSyntheticMp3Bytes(3, 'G');
        auto truncatedFrame = MakeMpeg1Layer3Frame('T', 99);
        truncatedFrame.resize(300);

        std::vector<uint8_t> input;
        input.insert(input.end(), leadingGarbage.begin(), leadingGarbage.end());
        input.insert(input.end(), validFrames.begin(), validFrames.end());
        input.insert(input.end(), truncatedFrame.begin(), truncatedFrame.end());

        const auto track = yw::SanitizeMp3Buffer(input);
        REQUIRE(track.frames.size() == 3);
        REQUIRE(track.rawFrames == validFrames);
    }

    SECTION("Supports MPEG-2 Layer III frames") {
        const auto f0 = MakeMpeg2Layer364Kbps22050Frame('M');
        const auto f1 = MakeMpeg2Layer364Kbps22050Frame('M');
        std::vector<uint8_t> input;
        input.insert(input.end(), f0.begin(), f0.end());
        input.insert(input.end(), f1.begin(), f1.end());

        const auto track = yw::SanitizeMp3Buffer(input);
        REQUIRE(track.frames.size() == 2);
        REQUIRE(track.frames[0].size == 208);
        REQUIRE(track.frames[0].sampleRate == 22050);
        REQUIRE(track.frames[0].bitrateKbps == 64);
        REQUIRE_THAT(
            track.frames[0].durationMs,
            Catch::Matchers::WithinAbs((576.0 * 1000.0) / 22050.0, 1e-4));
    }
}

TEST_CASE("StreamServer_ServesValidHttpAudioMpegHeaderOnLoopback", "[AudioStreamServer]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    yw::AudioStreamServer server;
    auto track = MakeSyntheticTrack(6, 'A');
    std::atomic<int> endedCount{0};
    server.LoadTrack(track, [&]() { endedCount.fetch_add(1, std::memory_order_release); });

    REQUIRE(server.Start(0));
    REQUIRE(server.IsRunning());
    REQUIRE(server.BoundPort() != 0);

    SocketGuard client = ConnectLoopback(server.BoundPort());
    SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");

    std::vector<uint8_t> streamBuf;
    const std::string header = ReadHttpHeaderAndAppendBody(client.sock, streamBuf);
    REQUIRE(header == kExpectedHttpHeader);
    REQUIRE(header.find("ICY") == std::string::npos);

    std::vector<ObservedFrame> frames;
    REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, frames, 6, 1500));
    for (size_t i = 0; i < 6; ++i) {
        REQUIRE_FALSE(frames[i].isSilent);
        REQUIRE(frames[i].marker == 'A');
        REQUIRE(frames[i].seq == static_cast<uint8_t>(i));
    }

    // Track end callback fires after final frame
    const auto cbDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (endedCount.load(std::memory_order_acquire) == 0 &&
           std::chrono::steady_clock::now() < cbDeadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    REQUIRE(endedCount.load(std::memory_order_acquire) == 1);

    // Non-stream paths receive 404 without killing server
    SocketGuard badClient = ConnectLoopback(server.BoundPort());
    SendString(badClient.sock, "GET /wrong-path HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
    std::vector<uint8_t> badBody;
    const std::string badHeader = ReadHttpHeaderAndAppendBody(badClient.sock, badBody);
    REQUIRE(badHeader.find("404") != std::string::npos);

    server.Stop();
    REQUIRE_FALSE(server.IsRunning());
    REQUIRE(server.BoundPort() == 0);
}

TEST_CASE("StreamServer_PauseHoldsTrackPosition_AndResumeContinues", "[AudioStreamServer]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    yw::AudioStreamServer server;
    auto track = MakeSyntheticTrack(30, 'A');
    server.LoadTrack(track, nullptr);
    REQUIRE(server.Start(0));

    SocketGuard client = ConnectLoopback(server.BoundPort());
    SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

    std::vector<uint8_t> streamBuf;
    REQUIRE(ReadHttpHeaderAndAppendBody(client.sock, streamBuf) == kExpectedHttpHeader);

    std::vector<ObservedFrame> prePauseFrames;
    REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, prePauseFrames, 4, 1000));
    REQUIRE(server.CurrentPlayedSeconds() > 0.0);

    server.SetPaused(true);
    REQUIRE(server.IsPaused());
    const double pausedPos = server.CurrentPlayedSeconds();

    // Receive frames for ~220ms while paused: silent frames must be emitted and position must hold
    std::vector<ObservedFrame> duringPauseFrames;
    REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, duringPauseFrames, 6, 1000));
    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    const double posStillPaused = server.CurrentPlayedSeconds();
    REQUIRE(posStillPaused == pausedPos);

    // Drain any queued frames during pause and collect silent frames
    ReadAtLeastFrames(client.sock, streamBuf, duringPauseFrames, duringPauseFrames.size() + 4, 500);
    const size_t silentCount = static_cast<size_t>(std::count_if(
        duringPauseFrames.begin(),
        duringPauseFrames.end(),
        [](const ObservedFrame& f) { return f.isSilent; }));
    REQUIRE(silentCount >= 2);

    server.SetPaused(false);
    REQUIRE_FALSE(server.IsPaused());

    // Continue reading until we see track 'A' frames resume
    std::vector<ObservedFrame> postResumeFrames;
    const auto resumeDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    std::vector<ObservedFrame> resumedTrackFrames;
    while (resumedTrackFrames.size() < 4 && std::chrono::steady_clock::now() < resumeDeadline) {
        std::vector<ObservedFrame> batch;
        if (!ReadAtLeastFrames(client.sock, streamBuf, batch, 1, 200)) {
            break;
        }
        for (const auto& f : batch) {
            postResumeFrames.push_back(f);
            if (!f.isSilent) {
                resumedTrackFrames.push_back(f);
            }
        }
    }

    REQUIRE(resumedTrackFrames.size() >= 4);
    REQUIRE(server.CurrentPlayedSeconds() > pausedPos);

    // Collect all non-silent frames seen across the session and confirm exact sequential continuity
    std::vector<uint8_t> allTrackSeqs;
    for (const auto& f : prePauseFrames) {
        if (!f.isSilent) {
            REQUIRE(f.marker == 'A');
            allTrackSeqs.push_back(f.seq);
        }
    }
    for (const auto& f : duringPauseFrames) {
        if (!f.isSilent) {
            REQUIRE(f.marker == 'A');
            allTrackSeqs.push_back(f.seq);
        }
    }
    for (const auto& f : resumedTrackFrames) {
        REQUIRE(f.marker == 'A');
        allTrackSeqs.push_back(f.seq);
    }

    REQUIRE(allTrackSeqs.size() >= 8);
    for (size_t i = 0; i < allTrackSeqs.size(); ++i) {
        REQUIRE(allTrackSeqs[i] == static_cast<uint8_t>(i));
    }

    server.Stop();
}

TEST_CASE("StreamServer_LoadTrackDuringPlayback_SwitchesImmediately", "[AudioStreamServer]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("External LoadTrack swaps track immediately at next frame boundary") {
        yw::AudioStreamServer server;
        auto trackA = MakeSyntheticTrack(40, 'A');
        auto trackB = MakeSyntheticTrack(20, 'B');
        server.LoadTrack(trackA, nullptr);
        REQUIRE(server.Start(0));

        SocketGuard client = ConnectLoopback(server.BoundPort());
        SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        std::vector<uint8_t> streamBuf;
        REQUIRE(ReadHttpHeaderAndAppendBody(client.sock, streamBuf) == kExpectedHttpHeader);

        std::vector<ObservedFrame> initialFrames;
        REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, initialFrames, 4, 1000));
        REQUIRE(initialFrames[0].marker == 'A');

        server.LoadTrack(trackB, nullptr);
        REQUIRE(server.CurrentPlayedSeconds() < 0.08);

        std::vector<ObservedFrame> bFrames;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (bFrames.size() < 4 && std::chrono::steady_clock::now() < deadline) {
            std::vector<ObservedFrame> batch;
            if (!ReadAtLeastFrames(client.sock, streamBuf, batch, 1, 200)) {
                break;
            }
            for (const auto& f : batch) {
                if (!f.isSilent && f.marker == 'B') {
                    bFrames.push_back(f);
                }
            }
        }

        REQUIRE(bFrames.size() >= 4);
        for (size_t i = 0; i < 4; ++i) {
            REQUIRE(bFrames[i].seq == static_cast<uint8_t>(i));
        }

        server.Stop();
    }

    SECTION("onTrackEnded callback can safely call LoadTrack without deadlocking") {
        yw::AudioStreamServer server;
        auto trackA = MakeSyntheticTrack(3, 'A');
        auto trackC = MakeSyntheticTrack(5, 'C');

        std::atomic<bool> callbackRan{false};
        server.LoadTrack(trackA, [&]() {
            callbackRan.store(true, std::memory_order_release);
            server.LoadTrack(trackC, nullptr);
        });
        REQUIRE(server.Start(0));

        SocketGuard client = ConnectLoopback(server.BoundPort());
        SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        std::vector<uint8_t> streamBuf;
        REQUIRE(ReadHttpHeaderAndAppendBody(client.sock, streamBuf) == kExpectedHttpHeader);

        std::vector<ObservedFrame> allFrames;
        REQUIRE(ReadAtLeastFrames(client.sock, streamBuf, allFrames, 8, 1500));
        REQUIRE(callbackRan.load(std::memory_order_acquire));

        REQUIRE(allFrames[0].marker == 'A');
        REQUIRE(allFrames[1].marker == 'A');
        REQUIRE(allFrames[2].marker == 'A');
        REQUIRE(allFrames[3].marker == 'C');
        REQUIRE(allFrames[3].seq == 0);
        REQUIRE(allFrames[4].marker == 'C');
        REQUIRE(allFrames[4].seq == 1);

        server.Stop();
    }
}

TEST_CASE("StreamServer_ClientDisconnectAndReconnect_RecoversCleanly", "[AudioStreamServer]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    yw::AudioStreamServer server;
    auto track = MakeSyntheticTrack(60, 'A');
    server.LoadTrack(track, nullptr);
    REQUIRE(server.Start(0));

    uint8_t lastSeenSeq = 0;
    {
        SocketGuard client1 = ConnectLoopback(server.BoundPort());
        SendString(client1.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        std::vector<uint8_t> buf1;
        REQUIRE(ReadHttpHeaderAndAppendBody(client1.sock, buf1) == kExpectedHttpHeader);

        std::vector<ObservedFrame> frames1;
        REQUIRE(ReadAtLeastFrames(client1.sock, buf1, frames1, 4, 1000));
        REQUIRE(frames1.back().marker == 'A');
        lastSeenSeq = frames1.back().seq;
    } // client1 disconnects

    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    // Reconnect with /stream path (without .mp3)
    SocketGuard client2 = ConnectLoopback(server.BoundPort());
    SendString(client2.sock, "GET /stream HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

    std::vector<uint8_t> buf2;
    REQUIRE(ReadHttpHeaderAndAppendBody(client2.sock, buf2) == kExpectedHttpHeader);

    std::vector<ObservedFrame> frames2;
    REQUIRE(ReadAtLeastFrames(client2.sock, buf2, frames2, 4, 1000));
    REQUIRE_FALSE(frames2[0].isSilent);
    REQUIRE(frames2[0].marker == 'A');
    REQUIRE(frames2[0].seq > lastSeenSeq);

    // Connect client3 while client2 is still open: server replaces old client cleanly
    SocketGuard client3 = ConnectLoopback(server.BoundPort());
    SendString(client3.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

    std::vector<uint8_t> buf3;
    REQUIRE(ReadHttpHeaderAndAppendBody(client3.sock, buf3) == kExpectedHttpHeader);

    std::vector<ObservedFrame> frames3;
    REQUIRE(ReadAtLeastFrames(client3.sock, buf3, frames3, 3, 1000));
    REQUIRE_FALSE(frames3[0].isSilent);
    REQUIRE(frames3[0].marker == 'A');

    // Old client2 must observe EOF / disconnect promptly
    char drain[1024];
    const auto drainDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    bool oldClientClosed = false;
    while (std::chrono::steady_clock::now() < drainDeadline) {
        const int n = RecvSomeWithTimeout(client2.sock, drain, sizeof(drain), 100);
        if (n == 0 || n == -1) {
            oldClientClosed = true;
            break;
        }
    }
    REQUIRE(oldClientClosed);

    const auto stopStart = std::chrono::steady_clock::now();
    server.Stop();
    const auto stopElapsed = std::chrono::steady_clock::now() - stopStart;

    REQUIRE(stopElapsed < std::chrono::milliseconds(1000));
    REQUIRE_FALSE(server.IsRunning());
    REQUIRE(server.BoundPort() == 0);
}

TEST_CASE("StreamServer_IdleStartStop_CompletesPromptlyWithoutClients", "[AudioStreamServer]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    for (int iteration = 0; iteration < 25; ++iteration) {
        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));
        REQUIRE(server.IsRunning());
        REQUIRE(server.BoundPort() != 0);

        const auto stopStart = std::chrono::steady_clock::now();
        server.Stop();
        const auto stopElapsed = std::chrono::steady_clock::now() - stopStart;

        REQUIRE(stopElapsed < std::chrono::milliseconds(1000));
        REQUIRE_FALSE(server.IsRunning());
        REQUIRE(server.BoundPort() == 0);
    }

    // Destructor must also stop cleanly when idle with no explicit Stop() call
    const auto dtorStart = std::chrono::steady_clock::now();
    {
        yw::AudioStreamServer server;
        REQUIRE(server.Start(0));
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    const auto dtorElapsed = std::chrono::steady_clock::now() - dtorStart;
    REQUIRE(dtorElapsed < std::chrono::milliseconds(1000));
}

TEST_CASE("StreamServer_FailedOrAbortedSend_DoesNotInvokeOnTrackEnded", "[AudioStreamServer]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    SECTION("Client disconnect before final frame preserves remaining frames and defers onTrackEnded") {
        yw::AudioStreamServer server;
        auto track = MakeSyntheticTrack(8, 'A');
        std::atomic<int> endedCount{0};
        server.SetPaused(true);
        server.LoadTrack(track, [&]() { endedCount.fetch_add(1, std::memory_order_release); });
        REQUIRE(server.Start(0));

        {
            SocketGuard client1 = ConnectLoopback(server.BoundPort());
            SendString(client1.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

            std::vector<uint8_t> buf1;
            REQUIRE(ReadHttpHeaderAndAppendBody(client1.sock, buf1) == kExpectedHttpHeader);

            // Drain initial burst as silent frames while paused so playback pacing is 1x
            std::vector<ObservedFrame> silentBatch;
            REQUIRE(ReadAtLeastFrames(client1.sock, buf1, silentBatch, 6, 1000));

            server.SetPaused(false);

            // Read 2 real frames (indices 0 and 1), then hard-abort client1 before track finishes
            std::vector<ObservedFrame> receivedA;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            while (receivedA.size() < 2 && std::chrono::steady_clock::now() < deadline) {
                std::vector<ObservedFrame> batch;
                if (!ReadAtLeastFrames(client1.sock, buf1, batch, 1, 200)) {
                    break;
                }
                for (const auto& f : batch) {
                    if (!f.isSilent) {
                        receivedA.push_back(f);
                    }
                }
            }
            REQUIRE(receivedA.size() >= 2);
            REQUIRE(endedCount.load(std::memory_order_acquire) == 0);

            linger abortLinger{};
            abortLinger.l_onoff = 1;
            abortLinger.l_linger = 0;
            setsockopt(
                client1.sock,
                SOL_SOCKET,
                SO_LINGER,
                reinterpret_cast<const char*>(&abortLinger),
                sizeof(abortLinger));
        } // client1 hard-aborted before final frame

        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        REQUIRE(endedCount.load(std::memory_order_acquire) == 0);

        // New client reconnects and receives remaining frames through the end, firing onTrackEnded once
        SocketGuard client2 = ConnectLoopback(server.BoundPort());
        SendString(client2.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        std::vector<uint8_t> buf2;
        REQUIRE(ReadHttpHeaderAndAppendBody(client2.sock, buf2) == kExpectedHttpHeader);

        std::vector<ObservedFrame> frames2;
        const auto cbDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (endedCount.load(std::memory_order_acquire) == 0 &&
               std::chrono::steady_clock::now() < cbDeadline) {
            ReadAtLeastFrames(client2.sock, buf2, frames2, frames2.size() + 1, 100);
        }
        REQUIRE(endedCount.load(std::memory_order_acquire) == 1);
        REQUIRE(frames2.size() >= 2);

        server.Stop();
    }

    SECTION("Stop aborts stalled send without firing onTrackEnded") {
        yw::AudioStreamServer server;
        auto track = MakeSyntheticTrack(1, 'S');
        std::atomic<int> endedCount{0};
        server.SetPaused(true);
        server.LoadTrack(track, [&]() { endedCount.fetch_add(1, std::memory_order_release); });
        REQUIRE(server.Start(0));

        SocketGuard client = ConnectLoopback(server.BoundPort());
        SendString(client.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        std::vector<uint8_t> buf;
        REQUIRE(ReadHttpHeaderAndAppendBody(client.sock, buf) == kExpectedHttpHeader);

        // Close client abruptly before unpausing and immediately stop server
        linger abortLinger{};
        abortLinger.l_onoff = 1;
        abortLinger.l_linger = 0;
        setsockopt(
            client.sock,
            SOL_SOCKET,
            SO_LINGER,
            reinterpret_cast<const char*>(&abortLinger),
            sizeof(abortLinger));
        client.Reset();

        server.SetPaused(false);
        server.Stop();

        REQUIRE(endedCount.load(std::memory_order_acquire) == 0);
    }

    SECTION("Client replacement mid-track aborts old stream without firing premature onTrackEnded") {
        yw::AudioStreamServer server;
        auto track = MakeSyntheticTrack(8, 'R');
        std::atomic<int> endedCount{0};
        server.SetPaused(true);
        server.LoadTrack(track, [&]() { endedCount.fetch_add(1, std::memory_order_release); });
        REQUIRE(server.Start(0));

        SocketGuard client1 = ConnectLoopback(server.BoundPort());
        SendString(client1.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        std::vector<uint8_t> buf1;
        REQUIRE(ReadHttpHeaderAndAppendBody(client1.sock, buf1) == kExpectedHttpHeader);

        std::vector<ObservedFrame> silentBatch;
        REQUIRE(ReadAtLeastFrames(client1.sock, buf1, silentBatch, 6, 1000));

        server.SetPaused(false);

        std::vector<ObservedFrame> frames1;
        const auto d1 = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
        while (frames1.size() < 2 && std::chrono::steady_clock::now() < d1) {
            std::vector<ObservedFrame> batch;
            if (!ReadAtLeastFrames(client1.sock, buf1, batch, 1, 200)) {
                break;
            }
            for (const auto& f : batch) {
                if (!f.isSilent) {
                    frames1.push_back(f);
                }
            }
        }
        REQUIRE(frames1.size() >= 2);
        REQUIRE(endedCount.load(std::memory_order_acquire) == 0);

        SocketGuard client2 = ConnectLoopback(server.BoundPort());
        SendString(client2.sock, "GET /stream.mp3 HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");

        std::vector<uint8_t> buf2;
        REQUIRE(ReadHttpHeaderAndAppendBody(client2.sock, buf2) == kExpectedHttpHeader);

        std::vector<ObservedFrame> frames2;
        const auto d2 = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (endedCount.load(std::memory_order_acquire) == 0 &&
               std::chrono::steady_clock::now() < d2) {
            ReadAtLeastFrames(client2.sock, buf2, frames2, frames2.size() + 1, 100);
        }
        REQUIRE(endedCount.load(std::memory_order_acquire) == 1);
        REQUIRE_FALSE(frames2.empty());
        REQUIRE(frames2.front().marker == 'R');

        server.Stop();
    }
}
