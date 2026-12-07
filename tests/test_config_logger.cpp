#include <catch2/catch_test_macros.hpp>

#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/Types.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

struct TempDir {
    std::filesystem::path path;

    explicit TempDir(const std::string& name) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / "yandex_wave_tests" /
               (name + "_" + std::to_string(stamp));
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

void WriteUtf8File(const std::filesystem::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
}

std::string ReadUtf8File(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

TEST_CASE("MissingConfigFile_ReturnsMissingTokenStatus", "[Config]") {
    TempDir tmp("missing_config");
    const auto missingPath = tmp.path / "nonexistent" / "config.json";

    const yw::ConfigLoadResult result = yw::LoadConfigFromFile(missingPath);

    REQUIRE_FALSE(result.ok);
    REQUIRE(result.status == yw::StatusCode::MissingToken);
    REQUIRE(result.errorMessage == "Нужен OAuth-токен в config.json");
    REQUIRE(result.config.streamPort == 47321);
    REQUIRE(result.config.preferredBitrateKbps == 192);
    REQUIRE(result.config.pauseWhenInactive == true);
    REQUIRE(result.config.stationName == "Моя волна");
}

TEST_CASE("MalformedJson_DoesNotThrowAndReturnsError", "[Config]") {
    TempDir tmp("malformed_json");
    const auto cfgPath = tmp.path / "config.json";

    SECTION("Syntactically invalid JSON") {
        WriteUtf8File(cfgPath, "{ bad json ::: [");

        yw::ConfigLoadResult result;
        REQUIRE_NOTHROW(result = yw::LoadConfigFromFile(cfgPath));
        REQUIRE_FALSE(result.ok);
        REQUIRE_FALSE(result.errorMessage.empty());
        REQUIRE(result.config.streamPort == 47321);
    }

    SECTION("Non-object JSON root") {
        WriteUtf8File(cfgPath, "[1, 2, 3]");

        yw::ConfigLoadResult result;
        REQUIRE_NOTHROW(result = yw::LoadConfigFromFile(cfgPath));
        REQUIRE_FALSE(result.ok);
        REQUIRE_FALSE(result.errorMessage.empty());
    }
}

TEST_CASE("ValidConfig_ParsesAllFieldsAndDefaults", "[Config]") {
    TempDir tmp("valid_config");
    const auto cfgPath = tmp.path / "config.json";

    SECTION("Custom fields override defaults") {
        WriteUtf8File(cfgPath, R"({
            "oauth_token": "y0_TEST_TOKEN_ABC",
            "stream_port": 48123,
            "preferred_bitrate_kbps": 320,
            "pause_when_inactive": false,
            "station_name": "Ночной город"
        })");

        const yw::ConfigLoadResult result = yw::LoadConfigFromFile(cfgPath);

        REQUIRE(result.ok);
        REQUIRE(result.status == yw::StatusCode::Ready);
        REQUIRE(result.errorMessage.empty());
        REQUIRE(result.config.oauthToken == "y0_TEST_TOKEN_ABC");
        REQUIRE(result.config.streamPort == 48123);
        REQUIRE(result.config.preferredBitrateKbps == 320);
        REQUIRE(result.config.pauseWhenInactive == false);
        REQUIRE(result.config.stationName == "Ночной город");
    }

    SECTION("Omitted optional fields fall back to defaults") {
        WriteUtf8File(cfgPath, R"({
            "oauth_token": "y0_MINIMAL_TOKEN"
        })");

        const yw::ConfigLoadResult result = yw::LoadConfigFromFile(cfgPath);

        REQUIRE(result.ok);
        REQUIRE(result.status == yw::StatusCode::Ready);
        REQUIRE(result.config.oauthToken == "y0_MINIMAL_TOKEN");
        REQUIRE(result.config.streamPort == 47321);
        REQUIRE(result.config.preferredBitrateKbps == 192);
        REQUIRE(result.config.pauseWhenInactive == true);
        REQUIRE(result.config.stationName == "Моя волна");
    }

    SECTION("Out-of-range stream_port is clamped to [1024, 65535]") {
        WriteUtf8File(cfgPath, R"({
            "oauth_token": "y0_PORT_LOW",
            "stream_port": 80
        })");
        REQUIRE(yw::LoadConfigFromFile(cfgPath).config.streamPort == 1024);

        WriteUtf8File(cfgPath, R"({
            "oauth_token": "y0_PORT_HIGH",
            "stream_port": 70000
        })");
        REQUIRE(yw::LoadConfigFromFile(cfgPath).config.streamPort == 65535);
    }
}

TEST_CASE("EmptyToken_ReturnsMissingToken", "[Config]") {
    TempDir tmp("empty_token");
    const auto cfgPath = tmp.path / "config.json";

    SECTION("Empty string token") {
        WriteUtf8File(cfgPath, R"({
            "oauth_token": "",
            "stream_port": 47321
        })");

        const yw::ConfigLoadResult result = yw::LoadConfigFromFile(cfgPath);

        REQUIRE_FALSE(result.ok);
        REQUIRE(result.status == yw::StatusCode::MissingToken);
        REQUIRE(result.errorMessage == "Нужен OAuth-токен в config.json");
    }

    SECTION("Whitespace-only token") {
        WriteUtf8File(cfgPath, R"({
            "oauth_token": "   \t\n  "
        })");

        const yw::ConfigLoadResult result = yw::LoadConfigFromFile(cfgPath);

        REQUIRE_FALSE(result.ok);
        REQUIRE(result.status == yw::StatusCode::MissingToken);
        REQUIRE(result.errorMessage == "Нужен OAuth-токен в config.json");
    }
}

TEST_CASE("Logger_ScrubsOAuthTokenFromOutput", "[Logger]") {
    TempDir tmp("logger_scrub");
    const auto logPath = tmp.path / "logs" / "YandexWave.log";
    const std::string secret = "y0_SECRET_TOKEN_12345";

    {
        yw::Logger logger;
        logger.Init(logPath);
        logger.SetSecretToScrub(secret);
        logger.Info("Starting YandexWave with token y0_SECRET_TOKEN_12345");
        logger.Warn("Retry auth header OAuth y0_SECRET_TOKEN_12345 and repeat y0_SECRET_TOKEN_12345");
        logger.Error("Auth failed for token y0_SECRET_TOKEN_12345; станция Моя волна");
        logger.Flush();
        logger.Close();
    }

    const std::string content = ReadUtf8File(logPath);
    REQUIRE_FALSE(content.empty());
    REQUIRE(content.find(secret) == std::string::npos);
    REQUIRE(content.find("[REDACTED]") != std::string::npos);
    REQUIRE(content.find("[INFO]") != std::string::npos);
    REQUIRE(content.find("[WARN]") != std::string::npos);
    REQUIRE(content.find("[ERROR]") != std::string::npos);
    REQUIRE(content.find("станция Моя волна") != std::string::npos);

    const auto first = content.find("OAuth [REDACTED] and repeat [REDACTED]");
    REQUIRE(first != std::string::npos);
}

TEST_CASE("ExtractOAuthToken_ParsesRawAndRedirectUrl", "[Config]") {
    REQUIRE(yw::ExtractOAuthToken("y0_AgAAAA_valid_token_123456") == "y0_AgAAAA_valid_token_123456");
    REQUIRE(yw::ExtractOAuthToken("  \"y0_AgAAAA_valid_token_123456\"  ") == "y0_AgAAAA_valid_token_123456");
    REQUIRE(yw::ExtractOAuthToken("OAuth y0_AgAAAA_valid_token_123456") == "y0_AgAAAA_valid_token_123456");
    REQUIRE(
        yw::ExtractOAuthToken(
            "https://music.yandex.ru/#access_token=y0_AgAAAA_from_url_98765&token_type=bearer&expires_in=31536000") ==
        "y0_AgAAAA_from_url_98765");
    REQUIRE(yw::ExtractOAuthToken("https://music.yandex.ru/home").empty());
    REQUIRE(yw::ExtractOAuthToken("short").empty());
    REQUIRE(yw::MaskOAuthToken("y0_AgAAAA_valid_token_123456") == "y0_AgA...3456");
}

TEST_CASE("SaveOAuthTokenToFile_PreservesExistingFields", "[Config]") {
    TempDir tmp("save_token");
    const auto cfgPath = tmp.path / "config.json";
    WriteUtf8File(cfgPath, R"({
        "oauth_token": "old_token_1234567890",
        "stream_port": 48000,
        "preferred_bitrate_kbps": 320,
        "pause_when_inactive": false
    })");

    std::string err;
    REQUIRE(yw::SaveOAuthTokenToFile(
        cfgPath,
        "https://music.yandex.ru/#access_token=y0_NEW_SAVED_TOKEN_9999&token_type=bearer",
        err));
    REQUIRE(err.empty());

    const auto loaded = yw::LoadConfigFromFile(cfgPath);
    REQUIRE(loaded.ok);
    REQUIRE(loaded.config.oauthToken == "y0_NEW_SAVED_TOKEN_9999");
    REQUIRE(loaded.config.streamPort == 48000);
    REQUIRE(loaded.config.preferredBitrateKbps == 320);
    REQUIRE(loaded.config.pauseWhenInactive == false);
}
