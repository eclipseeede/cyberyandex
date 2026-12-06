#include "core/Config.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace yw {
namespace {

constexpr std::string_view kMissingTokenMessage = "Нужен OAuth-токен в config.json";
constexpr std::string_view kInvalidJsonMessage = "Некорректный JSON в config.json";
constexpr std::string_view kReadErrorMessage = "Не удалось прочитать config.json";

constexpr int64_t kMinStreamPort = 1024;
constexpr int64_t kMaxStreamPort = 65535;
constexpr uint64_t kMaxBitrateKbps = 10000;

std::string TrimAsciiWhitespace(std::string_view sv) {
    constexpr std::string_view kWhitespace = " \t\r\n";
    const size_t first = sv.find_first_not_of(kWhitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    const size_t last = sv.find_last_not_of(kWhitespace);
    return std::string(sv.substr(first, last - first + 1));
}

void StripUtf8Bom(std::string& text) {
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
}

ConfigLoadResult MakeErrorResult(StatusCode status, std::string_view message, Config config = {}) {
    ConfigLoadResult result;
    result.ok = false;
    result.config = std::move(config);
    result.status = status;
    result.errorMessage = std::string(message);
    return result;
}

} // namespace

ConfigLoadResult LoadConfigFromFile(const std::filesystem::path& path) {
    try {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || ec) {
            return MakeErrorResult(StatusCode::MissingToken, kMissingTokenMessage);
        }
        if (std::filesystem::is_directory(path, ec) || ec) {
            return MakeErrorResult(StatusCode::MissingToken, kReadErrorMessage);
        }

        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            return MakeErrorResult(StatusCode::MissingToken, kReadErrorMessage);
        }

        std::string content(
            (std::istreambuf_iterator<char>(file)),
            std::istreambuf_iterator<char>());
        if (file.bad()) {
            return MakeErrorResult(StatusCode::MissingToken, kReadErrorMessage);
        }

        StripUtf8Bom(content);

        const auto json = nlohmann::json::parse(content, nullptr, false);
        if (json.is_discarded() || !json.is_object()) {
            return MakeErrorResult(StatusCode::MissingToken, kInvalidJsonMessage);
        }

        Config config;

        if (const auto it = json.find("oauth_token"); it != json.end() && it->is_string()) {
            config.oauthToken = TrimAsciiWhitespace(it->get_ref<const std::string&>());
        }

        if (const auto it = json.find("stream_port"); it != json.end() && it->is_number_integer()) {
            int64_t rawPort = kMinStreamPort;
            if (it->is_number_unsigned()) {
                const uint64_t unsignedPort = it->get<uint64_t>();
                rawPort = unsignedPort > static_cast<uint64_t>(kMaxStreamPort)
                              ? kMaxStreamPort
                              : static_cast<int64_t>(unsignedPort);
            } else {
                rawPort = it->get<int64_t>();
            }
            config.streamPort = static_cast<uint16_t>(
                std::clamp<int64_t>(rawPort, kMinStreamPort, kMaxStreamPort));
        }

        if (const auto it = json.find("preferred_bitrate_kbps");
            it != json.end() && it->is_number_integer()) {
            if (it->is_number_unsigned()) {
                const uint64_t bitrate = it->get<uint64_t>();
                if (bitrate > 0 && bitrate <= kMaxBitrateKbps) {
                    config.preferredBitrateKbps = static_cast<uint32_t>(bitrate);
                }
            } else {
                const int64_t bitrate = it->get<int64_t>();
                if (bitrate > 0 && static_cast<uint64_t>(bitrate) <= kMaxBitrateKbps) {
                    config.preferredBitrateKbps = static_cast<uint32_t>(bitrate);
                }
            }
        }

        if (const auto it = json.find("pause_when_inactive");
            it != json.end() && it->is_boolean()) {
            config.pauseWhenInactive = it->get<bool>();
        }

        if (const auto it = json.find("station_name"); it != json.end() && it->is_string()) {
            const std::string stationName = TrimAsciiWhitespace(it->get_ref<const std::string&>());
            if (!stationName.empty()) {
                config.stationName = stationName;
            }
        }

        if (config.oauthToken.empty()) {
            return MakeErrorResult(StatusCode::MissingToken, kMissingTokenMessage, std::move(config));
        }

        ConfigLoadResult result;
        result.ok = true;
        result.config = std::move(config);
        result.status = StatusCode::Ready;
        return result;
    } catch (const nlohmann::json::exception&) {
        return MakeErrorResult(StatusCode::MissingToken, kInvalidJsonMessage);
    } catch (...) {
        return MakeErrorResult(StatusCode::MissingToken, kReadErrorMessage);
    }
}

} // namespace yw
