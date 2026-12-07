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

        if (const auto it = json.find("mood_energy"); it != json.end() && it->is_string()) {
            const std::string val = TrimAsciiWhitespace(it->get_ref<const std::string&>());
            if (!val.empty()) {
                config.defaultWaveSettings.moodEnergy = val;
            }
        }
        if (const auto it = json.find("diversity"); it != json.end() && it->is_string()) {
            const std::string val = TrimAsciiWhitespace(it->get_ref<const std::string&>());
            if (!val.empty()) {
                config.defaultWaveSettings.diversity = val;
            }
        }
        if (const auto it = json.find("language"); it != json.end() && it->is_string()) {
            const std::string val = TrimAsciiWhitespace(it->get_ref<const std::string&>());
            if (!val.empty()) {
                config.defaultWaveSettings.language = val;
            }
        }
        if (const auto it = json.find("combat_radio_mode"); it != json.end() && it->is_boolean()) {
            config.combatRadioMode = it->get<bool>();
        }
        if (const auto it = json.find("source_type"); it != json.end() && it->is_string()) {
            const std::string val = TrimAsciiWhitespace(it->get_ref<const std::string&>());
            if (val == "wave" || val == "likes" || val == "playlist") {
                config.sourceType = val;
            }
        }
        if (const auto it = json.find("playlist_owner_uid"); it != json.end() && it->is_string()) {
            config.playlistOwnerUid = TrimAsciiWhitespace(it->get_ref<const std::string&>());
        }
        if (const auto it = json.find("playlist_kind"); it != json.end() && it->is_string()) {
            config.playlistKind = TrimAsciiWhitespace(it->get_ref<const std::string&>());
        }
        if (const auto it = json.find("playlist_title"); it != json.end() && it->is_string()) {
            config.playlistTitle = TrimAsciiWhitespace(it->get_ref<const std::string&>());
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

std::string ExtractOAuthToken(std::string_view rawInput) {
    std::string text = TrimAsciiWhitespace(rawInput);
    if (text.empty()) {
        return {};
    }

    // Strip wrapping quotes if the user copied JSON/string literal text.
    if (text.size() >= 2 &&
        ((text.front() == '"' && text.back() == '"') ||
         (text.front() == '\'' && text.back() == '\''))) {
        text = TrimAsciiWhitespace(std::string_view(text).substr(1, text.size() - 2));
    }

    // Extract from OAuth redirect URL fragment/query: ...#access_token=...&...
    constexpr std::string_view kKey = "access_token=";
    if (const size_t pos = text.find(kKey); pos != std::string::npos) {
        std::string_view tail = std::string_view(text).substr(pos + kKey.size());
        const size_t endPos = tail.find_first_of("&# \t\r\n\"'");
        if (endPos != std::string_view::npos) {
            tail = tail.substr(0, endPos);
        }
        text = TrimAsciiWhitespace(tail);
    } else if (text.find("://") != std::string::npos) {
        // User copied a URL without access_token=.
        return {};
    }

    // Strip optional "OAuth " prefix if copied from an Authorization header.
    constexpr std::string_view kOAuthPrefix = "OAuth ";
    if (text.size() > kOAuthPrefix.size() &&
        std::string_view(text).substr(0, kOAuthPrefix.size()) == kOAuthPrefix) {
        text = TrimAsciiWhitespace(std::string_view(text).substr(kOAuthPrefix.size()));
    }

    if (text.size() < 16 || text.size() > 512) {
        return {};
    }
    for (unsigned char ch : text) {
        if (ch <= 0x20 || ch >= 0x7F || ch == '"' || ch == '\'' || ch == '<' || ch == '>') {
            return {};
        }
    }
    return text;
}

std::string MaskOAuthToken(std::string_view token) {
    if (token.empty()) {
        return {};
    }
    if (token.size() <= 10) {
        return "****";
    }
    std::string out;
    out.reserve(13);
    out.append(token.substr(0, 6));
    out.append("...");
    out.append(token.substr(token.size() - 4));
    return out;
}

bool SaveOAuthTokenToFile(
    const std::filesystem::path& path,
    std::string_view token,
    std::string& outError) {
    outError.clear();
    const std::string cleanToken = ExtractOAuthToken(token);
    if (cleanToken.empty()) {
        outError = "Некорректный формат токена";
        return false;
    }

    try {
        nlohmann::json root = nlohmann::json::object();
        std::error_code ec;
        if (std::filesystem::exists(path, ec) && !ec &&
            !std::filesystem::is_directory(path, ec)) {
            std::ifstream existing(path, std::ios::binary);
            if (existing.is_open()) {
                std::string content(
                    (std::istreambuf_iterator<char>(existing)),
                    std::istreambuf_iterator<char>());
                StripUtf8Bom(content);
                auto parsed = nlohmann::json::parse(content, nullptr, false);
                if (!parsed.is_discarded() && parsed.is_object()) {
                    root = std::move(parsed);
                }
            }
        }

        root["oauth_token"] = cleanToken;
        if (!root.contains("stream_port")) {
            root["stream_port"] = 47321;
        }
        if (!root.contains("preferred_bitrate_kbps")) {
            root["preferred_bitrate_kbps"] = 192;
        }
        if (!root.contains("pause_when_inactive")) {
            root["pause_when_inactive"] = true;
        }
        if (!root.contains("station_name")) {
            root["station_name"] = "Моя волна";
        }

        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }

        std::filesystem::path tmpPath = path;
        tmpPath += L".tmp";
        {
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                outError = "Не удалось записать config.json";
                return false;
            }
            const std::string dumped = root.dump(2) + "\n";
            out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
            out.flush();
            if (!out.good()) {
                outError = "Ошибка записи config.json";
                return false;
            }
        }

        std::filesystem::rename(tmpPath, path, ec);
        if (ec) {
            std::filesystem::remove(path, ec);
            ec.clear();
            std::filesystem::rename(tmpPath, path, ec);
            if (ec) {
                std::error_code cleanupEc;
                std::filesystem::remove(tmpPath, cleanupEc);
                outError = "Не удалось обновить config.json";
                return false;
            }
        }
        return true;
    } catch (...) {
        outError = "Ошибка сохранения config.json";
        return false;
    }
}

bool SaveUserPreferencesToFile(
    const std::filesystem::path& path,
    const Config& config,
    std::string& outError) {
    outError.clear();
    if (path.empty()) {
        outError = "Путь к config.json пуст";
        return false;
    }

    try {
        nlohmann::json root = nlohmann::json::object();
        std::error_code ec;
        if (std::filesystem::exists(path, ec) && !ec &&
            !std::filesystem::is_directory(path, ec)) {
            std::ifstream existing(path, std::ios::binary);
            if (existing.is_open()) {
                std::string content(
                    (std::istreambuf_iterator<char>(existing)),
                    std::istreambuf_iterator<char>());
                StripUtf8Bom(content);
                auto parsed = nlohmann::json::parse(content, nullptr, false);
                if (!parsed.is_discarded() && parsed.is_object()) {
                    root = std::move(parsed);
                }
            }
        }

        if (!root.contains("oauth_token")) {
            root["oauth_token"] = config.oauthToken;
        }
        if (!root.contains("stream_port")) {
            root["stream_port"] = config.streamPort;
        }
        root["preferred_bitrate_kbps"] = config.preferredBitrateKbps;
        if (!root.contains("pause_when_inactive")) {
            root["pause_when_inactive"] = config.pauseWhenInactive;
        }
        if (!root.contains("station_name")) {
            root["station_name"] = config.stationName;
        }
        root["mood_energy"] = config.defaultWaveSettings.moodEnergy;
        root["diversity"] = config.defaultWaveSettings.diversity;
        root["language"] = config.defaultWaveSettings.language;
        root["combat_radio_mode"] = config.combatRadioMode;
        root["source_type"] = config.sourceType;
        root["playlist_owner_uid"] = config.playlistOwnerUid;
        root["playlist_kind"] = config.playlistKind;
        root["playlist_title"] = config.playlistTitle;

        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }

        std::filesystem::path tmpPath = path;
        tmpPath += L".prefs.tmp";
        {
            std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                outError = "Не удалось записать config.json";
                return false;
            }
            const std::string dumped = root.dump(2) + "\n";
            out.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
            out.flush();
            if (!out.good()) {
                outError = "Ошибка записи config.json";
                return false;
            }
        }

        std::filesystem::rename(tmpPath, path, ec);
        if (ec) {
            std::filesystem::remove(path, ec);
            ec.clear();
            std::filesystem::rename(tmpPath, path, ec);
            if (ec) {
                std::error_code cleanupEc;
                std::filesystem::remove(tmpPath, cleanupEc);
                outError = "Не удалось обновить config.json";
                return false;
            }
        }
        return true;
    } catch (...) {
        outError = "Ошибка сохранения настроек в config.json";
        return false;
    }
}

} // namespace yw
