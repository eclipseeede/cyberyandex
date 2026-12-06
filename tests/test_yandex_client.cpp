#include <catch2/catch_test_macros.hpp>

#include "core/IYandexClient.hpp"
#include "core/Logger.hpp"
#include "core/Types.hpp"
#include "core/YandexMusicClient.hpp"
#include "core/YandexProtocol.hpp"

#include <nlohmann/json.hpp>
#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

class MockHttpBackend final : public yw::IHttpBackend {
public:
    using Handler = std::function<yw::HttpResponse(const yw::HttpRequest&, const std::atomic<bool>&)>;

    std::vector<yw::HttpRequest> requests;
    Handler handler;

    yw::HttpResponse Send(const yw::HttpRequest& req, const std::atomic<bool>& cancelFlag) override {
        requests.push_back(req);
        if (handler) {
            return handler(req, cancelFlag);
        }
        return {};
    }
};

std::vector<uint8_t> ToBytes(std::string_view text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

std::string FindHeaderValue(const yw::HttpRequest& req, std::string_view key) {
    for (const auto& [k, v] : req.headers) {
        if (k == key) {
            return v;
        }
    }
    return {};
}

bool HasHeader(const yw::HttpRequest& req, std::string_view key) {
    for (const auto& [k, v] : req.headers) {
        if (k == key) {
            return true;
        }
    }
    return false;
}

struct TempLogFile {
    std::filesystem::path dir;
    std::filesystem::path file;

    explicit TempLogFile(const std::string& name) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() / "yandex_wave_tests" /
              (name + "_" + std::to_string(stamp));
        file = dir / "client.log";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }

    ~TempLogFile() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    TempLogFile(const TempLogFile&) = delete;
    TempLogFile& operator=(const TempLogFile&) = delete;
};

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
    ~SocketGuard() {
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
        }
    }
    SocketGuard() = default;
    explicit SocketGuard(SOCKET s) : sock(s) {}
    SocketGuard(const SocketGuard&) = delete;
    SocketGuard& operator=(const SocketGuard&) = delete;
};

} // namespace

TEST_CASE("AuthHeaders_AreAttachedToApiCalls_ButNotCdnDownloads", "[YandexClient]") {
    TempLogFile logTmp("client_auth_headers");
    yw::Logger logger;
    logger.Init(logTmp.file);

    auto backend = std::make_shared<MockHttpBackend>();
    const std::string token = "y0_SECRET_CLIENT_TOKEN_999";
    yw::YandexMusicClient client(token, backend, &logger);
    std::atomic<bool> cancel{false};

    SECTION("API calls attach OAuth, device, client, and Accept headers and settings2=true on wave tracks") {
        backend->handler = [](const yw::HttpRequest& req, const std::atomic<bool>&) -> yw::HttpResponse {
            if (req.url == "https://api.music.yandex.net/account/status") {
                return { 200, ToBytes(R"({"result":{"account":{"uid":"100500"},"plus":{"hasPlus":true}}})"), false, false, {} };
            }
            if (req.url == "https://api.music.yandex.net/rotor/station/user:onyourwave/tracks?settings2=true") {
                return { 200, ToBytes(R"({"result":{"batchId":"b-0","sequence":[{"type":"track","track":{"id":"776","title":"Первый","durationMs":180000,"artists":[{"name":"Артист"}],"albums":[{"id":"98"}]}}]}})"), false, false, {} };
            }
            if (req.url == "https://api.music.yandex.net/rotor/station/user:onyourwave/tracks?settings2=true&queue=555") {
                return { 200, ToBytes(R"({"result":{"batchId":"b-1","sequence":[{"type":"track","track":{"id":"777","title":"Трек","durationMs":180000,"artists":[{"name":"Артист"}],"albums":[{"id":"99"}]}}]}})"), false, false, {} };
            }
            if (req.url == "https://api.music.yandex.net/rotor/station/user:onyourwave/feedback?batch-id=b-1") {
                return { 200, ToBytes(R"({"result":"ok"})"), false, false, {} };
            }
            return { 404, {}, false, false, {} };
        };

        const auto status = client.GetAccountStatus(cancel);
        REQUIRE(status.Ok());
        REQUIRE(status.value->uid == "100500");
        REQUIRE(status.value->hasPlus == true);

        const auto initialTracks = client.FetchWaveTracks("", cancel);
        REQUIRE(initialTracks.Ok());
        REQUIRE(initialTracks.value->batchId == "b-0");
        REQUIRE(initialTracks.value->tracks.size() == 1);
        REQUIRE(initialTracks.value->tracks[0].id == "776");

        const auto tracks = client.FetchWaveTracks("555", cancel);
        REQUIRE(tracks.Ok());
        REQUIRE(tracks.value->batchId == "b-1");
        REQUIRE(tracks.value->tracks.size() == 1);
        REQUIRE(tracks.value->tracks[0].id == "777");

        const auto fb = client.SendFeedback("trackFinished", "777:99", "b-1", 42.5, cancel);
        REQUIRE(fb.Ok());
        REQUIRE(*fb.value == true);

        REQUIRE(backend->requests.size() == 4);
        for (const auto& req : backend->requests) {
            REQUIRE(FindHeaderValue(req, "Authorization") == "OAuth " + token);
            REQUIRE(FindHeaderValue(req, "X-Yandex-Music-Device") ==
                    "Os=Windows; OsVersion=10.0; Manufacturer=Unknown; Model=Unknown; ClientName=YaMusicDesktop; ClientVersion=5.0.0");
            REQUIRE(FindHeaderValue(req, "X-Yandex-Music-Client") == "YandexMusicAndroid/24023621");
            REQUIRE(FindHeaderValue(req, "Accept") == "application/json;charset=utf-8");
        }

        REQUIRE(backend->requests[0].method == "GET");
        REQUIRE(backend->requests[1].method == "GET");
        REQUIRE(backend->requests[2].method == "GET");
        REQUIRE(backend->requests[3].method == "POST");
        REQUIRE(backend->requests[3].contentType == "application/json");
        const auto fbJson = nlohmann::json::parse(backend->requests[3].body, nullptr, false);
        REQUIRE(fbJson.is_object());
        REQUIRE(fbJson.at("type") == "trackFinished");
        REQUIRE(fbJson.at("trackId") == "777:99");
        REQUIRE(fbJson.at("batchId") == "b-1");
        REQUIRE(fbJson.at("from") == "cyberpunk2077-yandex-wave");
    }

    SECTION("ResolveTrackMp3Url and DownloadMp3Bytes do not leak OAuth header to storage CDN") {
        backend->handler = [](const yw::HttpRequest& req, const std::atomic<bool>&) -> yw::HttpResponse {
            if (req.url == "https://api.music.yandex.net/tracks/543210/download-info") {
                return {
                    200,
                    ToBytes(R"({"result":[{"codec":"mp3","bitrateInKbps":192,"preview":false,"downloadInfoUrl":"https://storage.yandex.net/download-info/543210/xml"}]})"),
                    false,
                    false,
                    {}
                };
            }
            if (req.url == "https://storage.yandex.net/download-info/543210/xml") {
                return {
                    200,
                    ToBytes("<download-info><host>s123vla.storage.yandex.net</host><path>/rm/12345/67890.mp3</path><ts>00061234abcd</ts><s>secret_sig</s></download-info>"),
                    false,
                    false,
                    {}
                };
            }
            if (req.url == "https://s123vla.storage.yandex.net/get-mp3/2d9047b38c24b67784951183f47bfbee/00061234abcd/rm/12345/67890.mp3") {
                return { 200, { 0xFF, 0xFB, 0xB0, 0x00 }, false, false, {} };
            }
            return { 404, {}, false, false, {} };
        };

        const auto mp3Url = client.ResolveTrackMp3Url("543210", 192, cancel);
        REQUIRE(mp3Url.Ok());
        REQUIRE(*mp3Url.value ==
                "https://s123vla.storage.yandex.net/get-mp3/"
                "2d9047b38c24b67784951183f47bfbee/00061234abcd/rm/12345/67890.mp3");

        const auto bytes = client.DownloadMp3Bytes(*mp3Url.value, cancel);
        REQUIRE(bytes.Ok());
        REQUIRE(bytes.value == std::vector<uint8_t>{ 0xFF, 0xFB, 0xB0, 0x00 });

        REQUIRE(backend->requests.size() == 3);
        REQUIRE(FindHeaderValue(backend->requests[0], "Authorization") == "OAuth " + token);
        REQUIRE(FindHeaderValue(backend->requests[0], "X-Yandex-Music-Client") == "YandexMusicAndroid/24023621");
        REQUIRE_FALSE(HasHeader(backend->requests[1], "Authorization"));
        REQUIRE_FALSE(HasHeader(backend->requests[1], "X-Yandex-Music-Client"));
        REQUIRE_FALSE(HasHeader(backend->requests[2], "Authorization"));
        REQUIRE_FALSE(HasHeader(backend->requests[2], "X-Yandex-Music-Client"));
    }

    SECTION("Manifest host lookalike does not receive OAuth header") {
        backend->handler = [](const yw::HttpRequest& req, const std::atomic<bool>&) -> yw::HttpResponse {
            if (req.url == "https://api.music.yandex.net/tracks/543210/download-info") {
                return {
                    200,
                    ToBytes(R"({"result":[{"codec":"mp3","bitrateInKbps":192,"preview":false,"downloadInfoUrl":"https://api.music.yandex.net.evil.example/info.xml"}]})"),
                    false,
                    false,
                    {}
                };
            }
            if (req.url == "https://api.music.yandex.net.evil.example/info.xml") {
                return {
                    200,
                    ToBytes("<download-info><host>s123vla.storage.yandex.net</host><path>/rm/12345/67890.mp3</path><ts>00061234abcd</ts><s>secret_sig</s></download-info>"),
                    false,
                    false,
                    {}
                };
            }
            return { 404, {}, false, false, {} };
        };

        const auto mp3Url = client.ResolveTrackMp3Url("543210", 192, cancel);
        REQUIRE(mp3Url.Ok());
        REQUIRE(backend->requests.size() == 2);
        REQUIRE(FindHeaderValue(backend->requests[0], "Authorization") == "OAuth " + token);
        REQUIRE_FALSE(HasHeader(backend->requests[1], "Authorization"));
    }

    SECTION("Plaintext http:// and URL userinfo@ bypasses do not receive OAuth header") {
        const std::vector<std::string> bypassUrls = {
            "http://api.music.yandex.net/info.xml",
            "https://api.music.yandex.net:443@evil.com/info.xml",
            "https://api.music.yandex.net@evil.com/info.xml",
            "https://user:pass@api.music.yandex.net/info.xml",
        };

        for (const auto& manifestUrl : bypassUrls) {
            backend->requests.clear();
            backend->handler = [&manifestUrl](const yw::HttpRequest& req, const std::atomic<bool>&) -> yw::HttpResponse {
                if (req.url == "https://api.music.yandex.net/tracks/543210/download-info") {
                    return {
                        200,
                        ToBytes(R"({"result":[{"codec":"mp3","bitrateInKbps":192,"preview":false,"downloadInfoUrl":")" + manifestUrl + R"("}]})"),
                        false,
                        false,
                        {}
                    };
                }
                if (req.url == manifestUrl) {
                    return {
                        200,
                        ToBytes("<download-info><host>s123vla.storage.yandex.net</host><path>/rm/12345/67890.mp3</path><ts>00061234abcd</ts><s>secret_sig</s></download-info>"),
                        false,
                        false,
                        {}
                    };
                }
                return { 404, {}, false, false, {} };
            };

            const auto mp3Url = client.ResolveTrackMp3Url("543210", 192, cancel);
            REQUIRE(mp3Url.Ok());
            REQUIRE(backend->requests.size() == 2);
            REQUIRE(FindHeaderValue(backend->requests[0], "Authorization") == "OAuth " + token);
            REQUIRE_FALSE(HasHeader(backend->requests[1], "Authorization"));
        }
    }

    SECTION("Genuine HTTPS api.music.yandex.net manifest receives OAuth header") {
        backend->handler = [](const yw::HttpRequest& req, const std::atomic<bool>&) -> yw::HttpResponse {
            if (req.url == "https://api.music.yandex.net/tracks/543210/download-info") {
                return {
                    200,
                    ToBytes(R"({"result":[{"codec":"mp3","bitrateInKbps":192,"preview":false,"downloadInfoUrl":"https://API.MUSIC.YANDEX.NET:443/download-info/xml"}]})"),
                    false,
                    false,
                    {}
                };
            }
            if (req.url == "https://API.MUSIC.YANDEX.NET:443/download-info/xml") {
                return {
                    200,
                    ToBytes("<download-info><host>s123vla.storage.yandex.net</host><path>/rm/12345/67890.mp3</path><ts>00061234abcd</ts><s>secret_sig</s></download-info>"),
                    false,
                    false,
                    {}
                };
            }
            return { 404, {}, false, false, {} };
        };

        const auto mp3Url = client.ResolveTrackMp3Url("543210", 192, cancel);
        REQUIRE(mp3Url.Ok());
        REQUIRE(backend->requests.size() == 2);
        REQUIRE(FindHeaderValue(backend->requests[0], "Authorization") == "OAuth " + token);
        REQUIRE(FindHeaderValue(backend->requests[1], "Authorization") == "OAuth " + token);
    }

    logger.Close();
    std::ifstream in(logTmp.file, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    REQUIRE(ss.str().find(token) == std::string::npos);
}

TEST_CASE("Http401Or403_ReturnsAuthErrorWithRussianMessage", "[YandexClient]") {
    auto backend = std::make_shared<MockHttpBackend>();
    yw::YandexMusicClient client("y0_BAD_TOKEN", backend);
    std::atomic<bool> cancel{false};

    SECTION("HTTP 401 maps to AuthError") {
        backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
            return { 401, ToBytes(R"({"error":"unauthorized"})"), false, false, {} };
        };

        const auto res = client.GetAccountStatus(cancel);
        REQUIRE_FALSE(res.Ok());
        REQUIRE_FALSE(res.value.has_value());
        REQUIRE(res.errorStatus == yw::StatusCode::AuthError);
        REQUIRE(res.errorMessage == "Токен недействителен или истёк");
        REQUIRE(res.httpStatus == 401);
        REQUIRE_FALSE(res.cancelled);
    }

    SECTION("HTTP 403 maps to AuthError") {
        backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
            return { 403, ToBytes(R"({"error":"forbidden"})"), false, false, {} };
        };

        const auto res = client.FetchWaveTracks("", cancel);
        REQUIRE_FALSE(res.Ok());
        REQUIRE_FALSE(res.value.has_value());
        REQUIRE(res.errorStatus == yw::StatusCode::AuthError);
        REQUIRE(res.errorMessage == "Токен недействителен или истёк");
        REQUIRE(res.httpStatus == 403);
        REQUIRE_FALSE(res.cancelled);
    }
}

TEST_CASE("AccountWithoutPlus_ReturnsClearError", "[YandexClient]") {
    auto backend = std::make_shared<MockHttpBackend>();
    yw::YandexMusicClient client("y0_VALID_NO_PLUS", backend);
    std::atomic<bool> cancel{false};

    backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
        return {
            200,
            ToBytes(R"({"result":{"account":{"uid":"98765"},"plus":{"hasPlus":false}}})"),
            false,
            false,
            {}
        };
    };

    const auto res = client.GetAccountStatus(cancel);
    REQUIRE_FALSE(res.Ok());
    REQUIRE_FALSE(res.value.has_value());
    REQUIRE(res.errorStatus == yw::StatusCode::AuthError);
    REQUIRE(res.errorMessage == "Для «Моей волны» требуется подписка Яндекс Плюс");
    REQUIRE(res.httpStatus == 200);
}

TEST_CASE("Http429Or500_ReturnsNetworkErrorWithoutThrowing", "[YandexClient]") {
    auto backend = std::make_shared<MockHttpBackend>();
    yw::YandexMusicClient client("y0_TOKEN", backend);
    std::atomic<bool> cancel{false};

    SECTION("HTTP 429 rate limit") {
        backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
            return { 429, {}, false, false, {} };
        };

        yw::ApiResult<yw::WaveBatch> res;
        REQUIRE_NOTHROW(res = client.FetchWaveTracks("", cancel));
        REQUIRE_FALSE(res.Ok());
        REQUIRE(res.errorStatus == yw::StatusCode::NetworkError);
        REQUIRE(res.errorMessage == "Нет связи с Яндекс Музыкой");
        REQUIRE(res.httpStatus == 429);
    }

    SECTION("HTTP 500 server error") {
        backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
            return { 500, {}, false, false, {} };
        };

        yw::ApiResult<std::vector<uint8_t>> res;
        REQUIRE_NOTHROW(res = client.DownloadMp3Bytes("https://storage.yandex.net/track.mp3", cancel));
        REQUIRE_FALSE(res.Ok());
        REQUIRE(res.errorStatus == yw::StatusCode::NetworkError);
        REQUIRE(res.errorMessage == "Нет связи с Яндекс Музыкой");
        REQUIRE(res.httpStatus == 500);
    }

    SECTION("Low-level networkError") {
        backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
            return { 0, {}, true, false, "WinHttpSendRequest failed: 12002" };
        };

        yw::ApiResult<yw::AccountStatus> res;
        REQUIRE_NOTHROW(res = client.GetAccountStatus(cancel));
        REQUIRE_FALSE(res.Ok());
        REQUIRE(res.errorStatus == yw::StatusCode::NetworkError);
        REQUIRE(res.errorMessage == "Нет связи с Яндекс Музыкой");
        REQUIRE(res.httpStatus == 0);
    }
}

TEST_CASE("CancelFlagSet_AbortsImmediately", "[YandexClient]") {
    auto backend = std::make_shared<MockHttpBackend>();
    yw::YandexMusicClient client("y0_TOKEN", backend);

    SECTION("Pre-cancelled flag makes zero backend requests") {
        std::atomic<bool> cancel{true};
        const auto res = client.GetAccountStatus(cancel);
        REQUIRE_FALSE(res.Ok());
        REQUIRE(res.cancelled);
        REQUIRE(backend->requests.empty());
    }

    SECTION("Cancel set mid-flight aborts ResolveTrackMp3Url before manifest request") {
        std::atomic<bool> cancel{false};
        backend->handler = [&cancel](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
            cancel.store(true, std::memory_order_release);
            return {
                200,
                ToBytes(R"({"result":[{"codec":"mp3","bitrateInKbps":192,"preview":false,"downloadInfoUrl":"https://storage.yandex.net/info.xml"}]})"),
                false,
                false,
                {}
            };
        };

        const auto res = client.ResolveTrackMp3Url("543210", 192, cancel);
        REQUIRE_FALSE(res.Ok());
        REQUIRE(res.cancelled);
        REQUIRE(backend->requests.size() == 1);
    }

    SECTION("Backend returning cancelled response aborts without follow-up requests") {
        std::atomic<bool> cancel{false};
        backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
            return { 0, {}, false, true, {} };
        };

        const auto res = client.ResolveTrackMp3Url("543210", 192, cancel);
        REQUIRE_FALSE(res.Ok());
        REQUIRE(res.cancelled);
        REQUIRE(backend->requests.size() == 1);
    }
}

TEST_CASE("UpdateWaveSettings_PostsToSettings2Endpoint", "[YandexClient]") {
    auto backend = std::make_shared<MockHttpBackend>();
    yw::YandexMusicClient client("y0_TOKEN", backend);
    std::atomic<bool> cancel{false};

    backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
        return { 200, ToBytes(R"({"result":"ok"})"), false, false, {} };
    };

    SECTION("Valid settings post to settings2 with JSON body") {
        const yw::WaveSettings settings{ "active", "discover", "not-russian" };
        const auto res = client.UpdateWaveSettings(settings, cancel);

        REQUIRE(res.Ok());
        REQUIRE(*res.value == true);
        REQUIRE(backend->requests.size() == 1);
        const auto& req = backend->requests[0];
        REQUIRE(req.method == "POST");
        REQUIRE(req.url == "https://api.music.yandex.net/rotor/station/user:onyourwave/settings2");
        REQUIRE(req.contentType == "application/json");
        const auto body = nlohmann::json::parse(req.body, nullptr, false);
        REQUIRE(body.is_object());
        REQUIRE(body.at("moodEnergy") == "active");
        REQUIRE(body.at("diversity") == "discover");
        REQUIRE(body.at("language") == "not-russian");
    }

    SECTION("Invalid settings are rejected without network call") {
        const yw::WaveSettings invalid{ "bad-mood", "default", "any" };
        const auto res = client.UpdateWaveSettings(invalid, cancel);

        REQUIRE_FALSE(res.Ok());
        REQUIRE(backend->requests.empty());
    }
}

TEST_CASE("LikeUnlikeDislike_CallsExpectedUserEndpoints", "[YandexClient]") {
    auto backend = std::make_shared<MockHttpBackend>();
    yw::YandexMusicClient client("y0_TOKEN", backend);
    std::atomic<bool> cancel{false};

    backend->handler = [](const yw::HttpRequest&, const std::atomic<bool>&) -> yw::HttpResponse {
        return { 200, ToBytes(R"({"result":"ok"})"), false, false, {} };
    };

    const auto likeRes = client.SetTrackLiked("113001", "543210", true, cancel);
    REQUIRE(likeRes.Ok());
    REQUIRE(*likeRes.value == true);

    const auto unlikeRes = client.SetTrackLiked("113001", "543210", false, cancel);
    REQUIRE(unlikeRes.Ok());
    REQUIRE(*unlikeRes.value == true);

    const auto dislikeRes = client.AddTrackDislike("113001", "543210", cancel);
    REQUIRE(dislikeRes.Ok());
    REQUIRE(*dislikeRes.value == true);

    REQUIRE(backend->requests.size() == 3);

    REQUIRE(backend->requests[0].method == "POST");
    REQUIRE(backend->requests[0].url == "https://api.music.yandex.net/users/113001/likes/tracks/add-multiple");
    REQUIRE(backend->requests[0].contentType == "application/x-www-form-urlencoded");
    REQUIRE(backend->requests[0].body == "track-ids=543210");

    REQUIRE(backend->requests[1].method == "POST");
    REQUIRE(backend->requests[1].url == "https://api.music.yandex.net/users/113001/likes/tracks/remove");
    REQUIRE(backend->requests[1].contentType == "application/x-www-form-urlencoded");
    REQUIRE(backend->requests[1].body == "track-ids=543210");

    REQUIRE(backend->requests[2].method == "POST");
    REQUIRE(backend->requests[2].url == "https://api.music.yandex.net/users/113001/dislikes/tracks/add-multiple");
    REQUIRE(backend->requests[2].contentType == "application/x-www-form-urlencoded");
    REQUIRE(backend->requests[2].body == "track-ids=543210");
}

TEST_CASE("WinHttpBackend_HandlesLoopbackHttpAndCancellation", "[WinHttpBackend]") {
    WsaGuard wsa;
    REQUIRE(wsa.initialized);

    yw::WinHttpBackend backend;

    SECTION("Pre-cancelled flag returns immediately") {
        yw::HttpRequest req;
        req.url = "http://127.0.0.1:1/never";
        std::atomic<bool> cancel{true};
        const auto start = std::chrono::steady_clock::now();
        const auto resp = backend.Send(req, cancel);
        const auto elapsed = std::chrono::steady_clock::now() - start;

        REQUIRE(resp.cancelled);
        REQUIRE(elapsed < std::chrono::milliseconds(500));
    }

    SECTION("Loopback HTTP GET with query string returns status and body") {
        SocketGuard listenSock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        REQUIRE(listenSock.sock != INVALID_SOCKET);

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        REQUIRE(bind(listenSock.sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        REQUIRE(listen(listenSock.sock, 1) == 0);

        int addrLen = sizeof(addr);
        REQUIRE(getsockname(listenSock.sock, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
        const uint16_t port = ntohs(addr.sin_port);

        std::string capturedRequest;
        std::thread serverThread([&]() {
            SocketGuard clientSock(accept(listenSock.sock, nullptr, nullptr));
            if (clientSock.sock == INVALID_SOCKET) {
                return;
            }
            char buf[2048]{};
            const int received = recv(clientSock.sock, buf, sizeof(buf), 0);
            if (received > 0) {
                capturedRequest.assign(buf, static_cast<size_t>(received));
            }
            const std::string body = "{\"ok\":true,\"n\":1}";
            const std::string hdr =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: " + std::to_string(body.size()) + "\r\n"
                "Connection: close\r\n\r\n" + body;
            send(clientSock.sock, hdr.data(), static_cast<int>(hdr.size()), 0);
        });

        yw::HttpRequest req;
        req.method = "GET";
        req.url = "http://127.0.0.1:" + std::to_string(port) + "/rotor/tracks?queue=123";
        req.headers = { {"X-Test-Header", "hello"} };
        std::atomic<bool> cancel{false};

        const auto resp = backend.Send(req, cancel);
        serverThread.join();

        REQUIRE_FALSE(resp.networkError);
        REQUIRE_FALSE(resp.cancelled);
        REQUIRE(resp.statusCode == 200);
        REQUIRE(std::string(resp.body.begin(), resp.body.end()) == "{\"ok\":true,\"n\":1}");
        REQUIRE(capturedRequest.find("GET /rotor/tracks?queue=123 HTTP/1.1") != std::string::npos);
        REQUIRE(capturedRequest.find("X-Test-Header: hello") != std::string::npos);
    }

    SECTION("Loopback HTTP POST transmits Content-Type and body") {
        SocketGuard listenSock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        REQUIRE(listenSock.sock != INVALID_SOCKET);

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        REQUIRE(bind(listenSock.sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        REQUIRE(listen(listenSock.sock, 1) == 0);

        int addrLen = sizeof(addr);
        REQUIRE(getsockname(listenSock.sock, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
        const uint16_t port = ntohs(addr.sin_port);

        std::string capturedRequest;
        std::thread serverThread([&]() {
            SocketGuard clientSock(accept(listenSock.sock, nullptr, nullptr));
            if (clientSock.sock == INVALID_SOCKET) {
                return;
            }
            char buf[4096]{};
            int total = 0;
            while (total < static_cast<int>(sizeof(buf)) - 1) {
                const int n = recv(clientSock.sock, buf + total, static_cast<int>(sizeof(buf)) - 1 - total, 0);
                if (n <= 0) {
                    break;
                }
                total += n;
                std::string_view view(buf, static_cast<size_t>(total));
                if (view.find("{\"mood\":\"active\"}") != std::string_view::npos) {
                    break;
                }
            }
            capturedRequest.assign(buf, static_cast<size_t>(total));
            const std::string hdr =
                "HTTP/1.1 200 OK\r\n"
                "Content-Length: 2\r\n"
                "Connection: close\r\n\r\nok";
            send(clientSock.sock, hdr.data(), static_cast<int>(hdr.size()), 0);
        });

        yw::HttpRequest req;
        req.method = "POST";
        req.url = "http://127.0.0.1:" + std::to_string(port) + "/settings2";
        req.contentType = "application/json";
        req.body = "{\"mood\":\"active\"}";
        std::atomic<bool> cancel{false};

        const auto resp = backend.Send(req, cancel);
        serverThread.join();

        REQUIRE_FALSE(resp.networkError);
        REQUIRE_FALSE(resp.cancelled);
        REQUIRE(resp.statusCode == 200);
        REQUIRE(std::string(resp.body.begin(), resp.body.end()) == "ok");
        REQUIRE(capturedRequest.find("POST /settings2 HTTP/1.1") != std::string::npos);
        REQUIRE(capturedRequest.find("Content-Type: application/json") != std::string::npos);
        REQUIRE(capturedRequest.find("{\"mood\":\"active\"}") != std::string::npos);
    }

    SECTION("Cancelling mid-flight aborts stalled HTTP server promptly") {
        SocketGuard listenSock(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        REQUIRE(listenSock.sock != INVALID_SOCKET);

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        REQUIRE(bind(listenSock.sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        REQUIRE(listen(listenSock.sock, 1) == 0);

        int addrLen = sizeof(addr);
        REQUIRE(getsockname(listenSock.sock, reinterpret_cast<sockaddr*>(&addr), &addrLen) == 0);
        const uint16_t port = ntohs(addr.sin_port);

        std::atomic<bool> stopServer{false};
        std::thread serverThread([&]() {
            SocketGuard clientSock(accept(listenSock.sock, nullptr, nullptr));
            if (clientSock.sock == INVALID_SOCKET) {
                return;
            }
            char buf[1024]{};
            recv(clientSock.sock, buf, sizeof(buf), 0);
            while (!stopServer.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        });

        std::atomic<bool> cancel{false};
        std::thread canceller([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            cancel.store(true, std::memory_order_release);
        });

        yw::HttpRequest req;
        req.method = "GET";
        req.url = "http://127.0.0.1:" + std::to_string(port) + "/stalled";
        req.timeoutMs = 8000;

        const auto start = std::chrono::steady_clock::now();
        const auto resp = backend.Send(req, cancel);
        const auto elapsed = std::chrono::steady_clock::now() - start;

        stopServer.store(true, std::memory_order_release);
        canceller.join();
        serverThread.join();

        REQUIRE(resp.cancelled);
        REQUIRE(elapsed < std::chrono::milliseconds(1500));
    }
}
