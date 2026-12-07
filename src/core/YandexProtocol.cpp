#include "core/YandexProtocol.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yw {
namespace {

constexpr std::string_view kDownloadUrlSalt = "XGRlBW9FXlekgbPrRHuSiA";
constexpr std::string_view kFeedbackFrom = "cyberpunk2077-yandex-wave";

struct AlgHandleGuard {
    BCRYPT_ALG_HANDLE handle{nullptr};
    ~AlgHandleGuard() {
        if (handle != nullptr) {
            BCryptCloseAlgorithmProvider(handle, 0);
        }
    }
    AlgHandleGuard() = default;
    AlgHandleGuard(const AlgHandleGuard&) = delete;
    AlgHandleGuard& operator=(const AlgHandleGuard&) = delete;
};

struct HashHandleGuard {
    BCRYPT_HASH_HANDLE handle{nullptr};
    ~HashHandleGuard() {
        if (handle != nullptr) {
            BCryptDestroyHash(handle);
        }
    }
    HashHandleGuard() = default;
    HashHandleGuard(const HashHandleGuard&) = delete;
    HashHandleGuard& operator=(const HashHandleGuard&) = delete;
};

std::string ExtractIdString(const nlohmann::json& value) {
    if (value.is_string()) {
        return value.get_ref<const std::string&>();
    }
    if (value.is_number_unsigned()) {
        return std::to_string(value.get<uint64_t>());
    }
    if (value.is_number_integer()) {
        return std::to_string(value.get<int64_t>());
    }
    return {};
}

uint32_t ExtractUint32(const nlohmann::json& obj, const char* key, uint32_t fallback = 0) {
    const auto it = obj.find(key);
    if (it == obj.end()) {
        return fallback;
    }
    if (it->is_number_unsigned()) {
        const uint64_t val = it->get<uint64_t>();
        if (val <= std::numeric_limits<uint32_t>::max()) {
            return static_cast<uint32_t>(val);
        }
        return std::numeric_limits<uint32_t>::max();
    }
    if (it->is_number_integer()) {
        const int64_t val = it->get<int64_t>();
        if (val >= 0) {
            const uint64_t uval = static_cast<uint64_t>(val);
            if (uval <= std::numeric_limits<uint32_t>::max()) {
                return static_cast<uint32_t>(uval);
            }
            return std::numeric_limits<uint32_t>::max();
        }
    }
    return fallback;
}

bool IsAsciiWhitespace(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::optional<std::string> ExtractXmlTagText(std::string_view xml, std::string_view tagName) {
    size_t searchPos = 0;
    while (searchPos < xml.size()) {
        const size_t ltPos = xml.find('<', searchPos);
        if (ltPos == std::string_view::npos) {
            return std::nullopt;
        }
        const size_t nameStart = ltPos + 1;
        if (nameStart + tagName.size() >= xml.size()) {
            return std::nullopt;
        }
        if (xml.substr(nameStart, tagName.size()) != tagName) {
            searchPos = nameStart;
            continue;
        }
        const char afterName = xml[nameStart + tagName.size()];
        if (afterName != '>' && !IsAsciiWhitespace(afterName)) {
            searchPos = nameStart;
            continue;
        }

        const size_t openEnd = xml.find('>', nameStart + tagName.size());
        if (openEnd == std::string_view::npos) {
            return std::nullopt;
        }
        if (openEnd > nameStart && xml[openEnd - 1] == '/') {
            return std::nullopt;
        }

        const size_t contentStart = openEnd + 1;
        const std::string closePrefix = "</" + std::string(tagName);
        size_t closePos = contentStart;
        while (true) {
            closePos = xml.find(closePrefix, closePos);
            if (closePos == std::string_view::npos) {
                return std::nullopt;
            }
            const size_t afterCloseName = closePos + closePrefix.size();
            if (afterCloseName < xml.size() &&
                (xml[afterCloseName] == '>' || IsAsciiWhitespace(xml[afterCloseName]))) {
                const size_t closeEnd = xml.find('>', afterCloseName);
                if (closeEnd == std::string_view::npos) {
                    return std::nullopt;
                }
                const std::string_view value = xml.substr(contentStart, closePos - contentStart);
                if (value.empty()) {
                    return std::nullopt;
                }
                return std::string(value);
            }
            closePos = afterCloseName;
        }
    }
    return std::nullopt;
}

template <size_t N>
bool ContainsValue(std::string_view needle, const std::array<std::string_view, N>& allowed) {
    return std::find(allowed.begin(), allowed.end(), needle) != allowed.end();
}

} // namespace

std::optional<AccountStatus> ParseAccountStatusJson(std::string_view json) {
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return std::nullopt;
        }

        const auto resultIt = root.find("result");
        if (resultIt == root.end() || !resultIt->is_object()) {
            return std::nullopt;
        }

        const auto accountIt = resultIt->find("account");
        if (accountIt == resultIt->end() || !accountIt->is_object()) {
            return std::nullopt;
        }

        const auto uidIt = accountIt->find("uid");
        if (uidIt == accountIt->end()) {
            return std::nullopt;
        }

        AccountStatus status;
        status.uid = ExtractIdString(*uidIt);
        if (status.uid.empty()) {
            return std::nullopt;
        }

        if (const auto plusIt = resultIt->find("plus");
            plusIt != resultIt->end() && plusIt->is_object()) {
            if (const auto hasPlusIt = plusIt->find("hasPlus");
                hasPlusIt != plusIt->end() && hasPlusIt->is_boolean()) {
                status.hasPlus = hasPlusIt->get<bool>();
            }
        }

        return status;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<WaveBatch> ParseWaveTracksJson(std::string_view json) {
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return std::nullopt;
        }

        const auto resultIt = root.find("result");
        if (resultIt == root.end() || !resultIt->is_object()) {
            return std::nullopt;
        }

        const auto seqIt = resultIt->find("sequence");
        if (seqIt == resultIt->end() || !seqIt->is_array()) {
            return std::nullopt;
        }

        WaveBatch batch;
        if (const auto batchIdIt = resultIt->find("batchId");
            batchIdIt != resultIt->end() && batchIdIt->is_string()) {
            batch.batchId = batchIdIt->get_ref<const std::string&>();
        }

        for (const auto& item : *seqIt) {
            if (!item.is_object()) {
                continue;
            }
            const auto trackIt = item.find("track");
            if (trackIt == item.end() || !trackIt->is_object()) {
                continue;
            }
            const auto& trackObj = *trackIt;

            const auto idIt = trackObj.find("id");
            if (idIt == trackObj.end()) {
                continue;
            }

            TrackInfo track;
            track.id = ExtractIdString(*idIt);
            if (track.id.empty()) {
                continue;
            }

            if (const auto albumsIt = trackObj.find("albums");
                albumsIt != trackObj.end() && albumsIt->is_array() && !albumsIt->empty()) {
                const auto& firstAlbum = (*albumsIt)[0];
                if (firstAlbum.is_object()) {
                    if (const auto albumIdIt = firstAlbum.find("id"); albumIdIt != firstAlbum.end()) {
                        track.albumId = ExtractIdString(*albumIdIt);
                    }
                }
            }

            if (const auto titleIt = trackObj.find("title");
                titleIt != trackObj.end() && titleIt->is_string()) {
                track.title = titleIt->get_ref<const std::string&>();
            }

            if (const auto artistsIt = trackObj.find("artists");
                artistsIt != trackObj.end() && artistsIt->is_array()) {
                for (const auto& artistObj : *artistsIt) {
                    if (!artistObj.is_object()) {
                        continue;
                    }
                    const auto nameIt = artistObj.find("name");
                    if (nameIt == artistObj.end() || !nameIt->is_string()) {
                        continue;
                    }
                    const std::string& name = nameIt->get_ref<const std::string&>();
                    if (name.empty()) {
                        continue;
                    }
                    if (!track.artist.empty()) {
                        track.artist.append(", ");
                    }
                    track.artist.append(name);
                }
            }

            track.durationMs = ExtractUint32(trackObj, "durationMs", 0);

            if (const auto likedIt = trackObj.find("liked");
                likedIt != trackObj.end() && likedIt->is_boolean()) {
                track.liked = likedIt->get<bool>();
            }

            batch.tracks.push_back(std::move(track));
        }

        return batch;
    } catch (...) {
        return std::nullopt;
    }
}

std::vector<DownloadInfoEntry> ParseDownloadInfoJson(std::string_view json) {
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return {};
        }

        const auto resultIt = root.find("result");
        if (resultIt == root.end() || !resultIt->is_array()) {
            return {};
        }

        std::vector<DownloadInfoEntry> entries;
        entries.reserve(resultIt->size());

        for (const auto& item : *resultIt) {
            if (!item.is_object()) {
                continue;
            }
            DownloadInfoEntry entry;
            if (const auto codecIt = item.find("codec");
                codecIt != item.end() && codecIt->is_string()) {
                entry.codec = codecIt->get_ref<const std::string&>();
            }
            entry.bitrateInKbps = ExtractUint32(item, "bitrateInKbps", 0);
            if (const auto previewIt = item.find("preview");
                previewIt != item.end() && previewIt->is_boolean()) {
                entry.preview = previewIt->get<bool>();
            }
            if (const auto urlIt = item.find("downloadInfoUrl");
                urlIt != item.end() && urlIt->is_string()) {
                entry.downloadInfoUrl = urlIt->get_ref<const std::string&>();
            }
            entries.push_back(std::move(entry));
        }

        return entries;
    } catch (...) {
        return {};
    }
}

std::optional<DownloadInfoEntry> SelectBestMp3Entry(
    const std::vector<DownloadInfoEntry>& entries,
    uint32_t preferredBitrateKbps) {
    const DownloadInfoEntry* bestBelowOrEqual = nullptr;
    const DownloadInfoEntry* bestOverall = nullptr;

    for (const auto& entry : entries) {
        if (entry.preview || entry.codec != "mp3" || entry.downloadInfoUrl.empty()) {
            continue;
        }

        if (entry.bitrateInKbps == preferredBitrateKbps) {
            return entry;
        }

        if (entry.bitrateInKbps <= preferredBitrateKbps) {
            if (bestBelowOrEqual == nullptr ||
                entry.bitrateInKbps > bestBelowOrEqual->bitrateInKbps) {
                bestBelowOrEqual = &entry;
            }
        }

        if (bestOverall == nullptr || entry.bitrateInKbps > bestOverall->bitrateInKbps) {
            bestOverall = &entry;
        }
    }

    if (bestBelowOrEqual != nullptr) {
        return *bestBelowOrEqual;
    }
    if (bestOverall != nullptr) {
        return *bestOverall;
    }
    return std::nullopt;
}

std::optional<DownloadXmlManifest> ParseDownloadManifestXml(std::string_view xml) {
    auto host = ExtractXmlTagText(xml, "host");
    auto path = ExtractXmlTagText(xml, "path");
    auto ts = ExtractXmlTagText(xml, "ts");
    auto s = ExtractXmlTagText(xml, "s");

    if (!host.has_value() || !path.has_value() || !ts.has_value() || !s.has_value()) {
        return std::nullopt;
    }

    DownloadXmlManifest manifest;
    manifest.host = std::move(*host);
    manifest.path = std::move(*path);
    manifest.ts = std::move(*ts);
    manifest.s = std::move(*s);
    return manifest;
}

std::string ComputeMd5Hex(std::string_view input) {
    AlgHandleGuard alg;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(
            &alg.handle, BCRYPT_MD5_ALGORITHM, nullptr, 0))) {
        return {};
    }

    DWORD hashObjectSize = 0;
    DWORD dataLen = 0;
    if (!BCRYPT_SUCCESS(BCryptGetProperty(
            alg.handle,
            BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&hashObjectSize),
            sizeof(hashObjectSize),
            &dataLen,
            0))) {
        return {};
    }

    DWORD hashLength = 0;
    if (!BCRYPT_SUCCESS(BCryptGetProperty(
            alg.handle,
            BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&hashLength),
            sizeof(hashLength),
            &dataLen,
            0)) ||
        hashLength != 16) {
        return {};
    }

    std::vector<UCHAR> hashObject(hashObjectSize);
    HashHandleGuard hash;
    if (!BCRYPT_SUCCESS(BCryptCreateHash(
            alg.handle,
            &hash.handle,
            hashObject.data(),
            hashObjectSize,
            nullptr,
            0,
            0))) {
        return {};
    }

    size_t offset = 0;
    constexpr size_t kMaxChunk = static_cast<size_t>(std::numeric_limits<ULONG>::max());
    while (offset < input.size()) {
        const ULONG chunkSize = static_cast<ULONG>(std::min(kMaxChunk, input.size() - offset));
        auto* chunkPtr = const_cast<PUCHAR>(
            reinterpret_cast<const UCHAR*>(input.data() + offset));
        if (!BCRYPT_SUCCESS(BCryptHashData(hash.handle, chunkPtr, chunkSize, 0))) {
            return {};
        }
        offset += chunkSize;
    }

    std::array<UCHAR, 16> digest{};
    if (!BCRYPT_SUCCESS(BCryptFinishHash(
            hash.handle, digest.data(), static_cast<ULONG>(digest.size()), 0))) {
        return {};
    }

    constexpr char kHexDigits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(digest.size() * 2);
    for (UCHAR byte : digest) {
        hex.push_back(kHexDigits[(byte >> 4) & 0x0F]);
        hex.push_back(kHexDigits[byte & 0x0F]);
    }
    return hex;
}

std::string BuildDirectMp3Url(const DownloadXmlManifest& manifest) {
    std::string_view trimmedPath = manifest.path;
    if (!trimmedPath.empty() && trimmedPath.front() == '/') {
        trimmedPath.remove_prefix(1);
    }

    std::string signInput;
    signInput.reserve(kDownloadUrlSalt.size() + trimmedPath.size() + manifest.s.size());
    signInput.append(kDownloadUrlSalt);
    signInput.append(trimmedPath);
    signInput.append(manifest.s);

    const std::string sign = ComputeMd5Hex(signInput);

    std::string url;
    url.reserve(8 + manifest.host.size() + 9 + sign.size() + 1 + manifest.ts.size() + 1 +
                trimmedPath.size());
    url.append("https://");
    url.append(manifest.host);
    url.append("/get-mp3/");
    url.append(sign);
    url.push_back('/');
    url.append(manifest.ts);
    url.push_back('/');
    url.append(trimmedPath);
    return url;
}

std::string BuildFeedbackPayloadJson(
    std::string_view type,
    std::string_view trackIdWithAlbum,
    std::string_view batchId,
    double totalPlayedSeconds,
    std::string_view isoTimestamp) {
    try {
        nlohmann::json payload = {
            {"type", type},
            {"timestamp", isoTimestamp},
            {"from", kFeedbackFrom},
        };
        if (!trackIdWithAlbum.empty()) {
            payload["trackId"] = trackIdWithAlbum;
        }
        if (!batchId.empty()) {
            payload["batchId"] = batchId;
        }
        if (type == "trackFinished" || type == "skip") {
            payload["totalPlayedSeconds"] = totalPlayedSeconds;
        }
        return payload.dump();
    } catch (...) {
        return "{}";
    }
}

std::string BuildSettings2PayloadJson(const WaveSettings& settings) {
    try {
        nlohmann::json payload = {
            {"moodEnergy", settings.moodEnergy},
            {"diversity", settings.diversity},
            {"language", settings.language},
        };
        return payload.dump();
    } catch (...) {
        return "{}";
    }
}

bool IsValidWaveSettings(const WaveSettings& settings) {
    constexpr std::array<std::string_view, 5> kAllowedMoodEnergy = {
        "all", "active", "fun", "calm", "sad"
    };
    constexpr std::array<std::string_view, 4> kAllowedDiversity = {
        "default", "favorite", "popular", "discover"
    };
    constexpr std::array<std::string_view, 3> kAllowedLanguage = {
        "any", "russian", "not-russian"
    };

    return ContainsValue(settings.moodEnergy, kAllowedMoodEnergy) &&
           ContainsValue(settings.diversity, kAllowedDiversity) &&
           ContainsValue(settings.language, kAllowedLanguage);
}

namespace {

std::optional<TrackInfo> ParseSingleTrackObject(const nlohmann::json& trackObj) {
    if (!trackObj.is_object()) {
        return std::nullopt;
    }
    const auto idIt = trackObj.find("id");
    if (idIt == trackObj.end()) {
        return std::nullopt;
    }
    TrackInfo track;
    track.id = ExtractIdString(*idIt);
    if (track.id.empty()) {
        return std::nullopt;
    }

    if (const auto albumsIt = trackObj.find("albums");
        albumsIt != trackObj.end() && albumsIt->is_array() && !albumsIt->empty()) {
        const auto& firstAlbum = (*albumsIt)[0];
        if (firstAlbum.is_object()) {
            if (const auto albumIdIt = firstAlbum.find("id"); albumIdIt != firstAlbum.end()) {
                track.albumId = ExtractIdString(*albumIdIt);
            }
        }
    }

    if (const auto titleIt = trackObj.find("title");
        titleIt != trackObj.end() && titleIt->is_string()) {
        track.title = titleIt->get_ref<const std::string&>();
    }

    if (const auto artistsIt = trackObj.find("artists");
        artistsIt != trackObj.end() && artistsIt->is_array()) {
        for (const auto& artistObj : *artistsIt) {
            if (!artistObj.is_object()) {
                continue;
            }
            const auto nameIt = artistObj.find("name");
            if (nameIt == artistObj.end() || !nameIt->is_string()) {
                continue;
            }
            const std::string& name = nameIt->get_ref<const std::string&>();
            if (name.empty()) {
                continue;
            }
            if (!track.artist.empty()) {
                track.artist.append(", ");
            }
            track.artist.append(name);
        }
    }

    if (const auto durIt = trackObj.find("durationMs"); durIt != trackObj.end()) {
        track.durationMs = ExtractUint32(*durIt, 0);
    }
    return track;
}

} // namespace

std::vector<std::string> ParseLikedTrackIdsJson(std::string_view json) {
    std::vector<std::string> out;
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return out;
        }
        const auto resIt = root.find("result");
        if (resIt == root.end() || !resIt->is_object()) {
            return out;
        }
        const auto libIt = resIt->find("library");
        if (libIt == resIt->end() || !libIt->is_object()) {
            return out;
        }
        const auto tracksIt = libIt->find("tracks");
        if (tracksIt == libIt->end() || !tracksIt->is_array()) {
            return out;
        }
        out.reserve(tracksIt->size());
        for (const auto& item : *tracksIt) {
            if (!item.is_object()) {
                continue;
            }
            const auto idIt = item.find("id");
            if (idIt == item.end()) {
                continue;
            }
            std::string id = ExtractIdString(*idIt);
            if (!id.empty()) {
                out.push_back(std::move(id));
            }
        }
    } catch (...) {
    }
    return out;
}

std::vector<TrackInfo> ParseTracksListJson(std::string_view json) {
    std::vector<TrackInfo> out;
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return out;
        }
        const auto resIt = root.find("result");
        if (resIt == root.end() || !resIt->is_array()) {
            return out;
        }
        out.reserve(resIt->size());
        for (const auto& item : *resIt) {
            auto parsed = ParseSingleTrackObject(item);
            if (parsed.has_value()) {
                out.push_back(std::move(*parsed));
            }
        }
    } catch (...) {
    }
    return out;
}

std::vector<PlaylistSummary> ParseUserPlaylistsJson(std::string_view json) {
    std::vector<PlaylistSummary> out;
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return out;
        }
        const auto resIt = root.find("result");
        if (resIt == root.end() || !resIt->is_array()) {
            return out;
        }
        for (const auto& item : *resIt) {
            if (!item.is_object()) {
                continue;
            }
            const auto kindIt = item.find("kind");
            const auto titleIt = item.find("title");
            if (kindIt == item.end() || titleIt == item.end() || !titleIt->is_string()) {
                continue;
            }
            PlaylistSummary p;
            if (const auto ownerIt = item.find("owner"); ownerIt != item.end() && ownerIt->is_object()) {
                if (const auto uidIt = ownerIt->find("uid"); uidIt != ownerIt->end()) {
                    p.ownerUid = ExtractIdString(*uidIt);
                }
            }
            if (p.ownerUid.empty()) {
                if (const auto uidIt = item.find("uid"); uidIt != item.end()) {
                    p.ownerUid = ExtractIdString(*uidIt);
                }
            }
            p.kind = ExtractIdString(*kindIt);
            p.title = titleIt->get_ref<const std::string&>();
            if (const auto cntIt = item.find("trackCount"); cntIt != item.end()) {
                p.trackCount = static_cast<int32_t>(ExtractUint32(*cntIt, 0));
            }
            if (!p.kind.empty() && !p.title.empty() && p.trackCount > 0) {
                out.push_back(std::move(p));
            }
        }
    } catch (...) {
    }
    return out;
}

std::vector<PlaylistSummary> ParseLikedPlaylistsJson(std::string_view json) {
    std::vector<PlaylistSummary> out;
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return out;
        }
        const auto resIt = root.find("result");
        if (resIt == root.end() || !resIt->is_array()) {
            return out;
        }
        for (const auto& entry : *resIt) {
            if (!entry.is_object()) {
                continue;
            }
            const auto plIt = entry.find("playlist");
            const nlohmann::json& item = (plIt != entry.end() && plIt->is_object()) ? *plIt : entry;
            const auto kindIt = item.find("kind");
            const auto titleIt = item.find("title");
            if (kindIt == item.end() || titleIt == item.end() || !titleIt->is_string()) {
                continue;
            }
            PlaylistSummary p;
            if (const auto ownerIt = item.find("owner"); ownerIt != item.end() && ownerIt->is_object()) {
                if (const auto uidIt = ownerIt->find("uid"); uidIt != ownerIt->end()) {
                    p.ownerUid = ExtractIdString(*uidIt);
                }
            }
            if (p.ownerUid.empty()) {
                if (const auto uidIt = item.find("uid"); uidIt != item.end()) {
                    p.ownerUid = ExtractIdString(*uidIt);
                }
            }
            p.kind = ExtractIdString(*kindIt);
            p.title = titleIt->get_ref<const std::string&>();
            if (const auto cntIt = item.find("trackCount"); cntIt != item.end()) {
                p.trackCount = static_cast<int32_t>(ExtractUint32(*cntIt, 0));
            }
            if (!p.kind.empty() && !p.title.empty() && p.trackCount > 0) {
                out.push_back(std::move(p));
            }
        }
    } catch (...) {
    }
    return out;
}

std::vector<TrackInfo> ParsePlaylistTracksJson(std::string_view json) {
    std::vector<TrackInfo> out;
    try {
        const auto root = nlohmann::json::parse(json, nullptr, false);
        if (root.is_discarded() || !root.is_object()) {
            return out;
        }
        const auto resIt = root.find("result");
        if (resIt == root.end() || !resIt->is_object()) {
            return out;
        }
        const auto tracksIt = resIt->find("tracks");
        if (tracksIt == resIt->end() || !tracksIt->is_array()) {
            return out;
        }
        out.reserve(tracksIt->size());
        for (const auto& item : *tracksIt) {
            if (!item.is_object()) {
                continue;
            }
            const auto trackIt = item.find("track");
            const nlohmann::json& obj = (trackIt != item.end() && trackIt->is_object()) ? *trackIt : item;
            auto parsed = ParseSingleTrackObject(obj);
            if (parsed.has_value()) {
                out.push_back(std::move(*parsed));
            }
        }
    } catch (...) {
    }
    return out;
}

} // namespace yw
