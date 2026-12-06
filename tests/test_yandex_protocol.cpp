#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "core/Types.hpp"
#include "core/YandexProtocol.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

TEST_CASE("ParseAccountStatus_ExtractsUidAndPlusFlag", "[YandexProtocol]") {
    SECTION("String uid and hasPlus true") {
        constexpr const char* kJson = R"({
            "result": {
                "account": {
                    "uid": "1130000012345678",
                    "login": "cyberpunk_fan"
                },
                "plus": {
                    "hasPlus": true
                }
            }
        })";

        const auto parsed = yw::ParseAccountStatusJson(kJson);
        REQUIRE(parsed.has_value());
        REQUIRE(parsed->uid == "1130000012345678");
        REQUIRE(parsed->hasPlus == true);
    }

    SECTION("Integer uid and missing or false plus defaults to false") {
        constexpr const char* kJsonNoPlus = R"({
            "result": {
                "account": {
                    "uid": 987654321
                }
            }
        })";

        const auto parsedNoPlus = yw::ParseAccountStatusJson(kJsonNoPlus);
        REQUIRE(parsedNoPlus.has_value());
        REQUIRE(parsedNoPlus->uid == "987654321");
        REQUIRE(parsedNoPlus->hasPlus == false);

        constexpr const char* kJsonFalsePlus = R"({
            "result": {
                "account": {
                    "uid": 42
                },
                "plus": {
                    "hasPlus": false
                }
            }
        })";

        const auto parsedFalsePlus = yw::ParseAccountStatusJson(kJsonFalsePlus);
        REQUIRE(parsedFalsePlus.has_value());
        REQUIRE(parsedFalsePlus->uid == "42");
        REQUIRE(parsedFalsePlus->hasPlus == false);
    }

    SECTION("Malformed JSON or missing account/uid returns nullopt") {
        REQUIRE_FALSE(yw::ParseAccountStatusJson("{not valid json").has_value());
        REQUIRE_FALSE(yw::ParseAccountStatusJson("[]").has_value());
        REQUIRE_FALSE(yw::ParseAccountStatusJson(R"({"result": {}})").has_value());
        REQUIRE_FALSE(yw::ParseAccountStatusJson(R"({"result": {"account": {}}})").has_value());
        REQUIRE_FALSE(yw::ParseAccountStatusJson(R"({"result": {"account": {"uid": ""}}})").has_value());
        REQUIRE_FALSE(yw::ParseAccountStatusJson(R"({"result": {"account": {"uid": null}}})").has_value());
    }
}

TEST_CASE("ParseWaveTracks_ExtractsBatchIdAndCyrillicTracks", "[YandexProtocol]") {
    SECTION("Valid sequence with Cyrillic metadata, multi-artist join, and skipped invalid entries") {
        constexpr const char* kJson = R"({
            "result": {
                "batchId": "batch-rotor-001",
                "sequence": [
                    {
                        "type": "track",
                        "track": {
                            "id": "543210",
                            "title": "Группа крови",
                            "durationMs": 284000,
                            "liked": true,
                            "artists": [
                                { "id": 1, "name": "Кино" },
                                { "id": 2, "name": "Виктор Цой" }
                            ],
                            "albums": [
                                { "id": 9001, "title": "Группа крови" },
                                { "id": 9002, "title": "Сборник" }
                            ]
                        }
                    },
                    {
                        "type": "ad",
                        "ad": { "id": "skip-me" }
                    },
                    {
                        "type": "track",
                        "track": {
                            "title": "Missing ID should be skipped"
                        }
                    },
                    {
                        "type": "track",
                        "track": {
                            "id": 777888,
                            "title": "Перемен",
                            "durationMs": 296500,
                            "artists": [
                                { "name": "Кино" }
                            ],
                            "albums": [
                                { "id": "12345" }
                            ]
                        }
                    }
                ]
            }
        })";

        const auto batch = yw::ParseWaveTracksJson(kJson);
        REQUIRE(batch.has_value());
        REQUIRE(batch->batchId == "batch-rotor-001");
        REQUIRE(batch->tracks.size() == 2);

        REQUIRE(batch->tracks[0].id == "543210");
        REQUIRE(batch->tracks[0].albumId == "9001");
        REQUIRE(batch->tracks[0].title == "Группа крови");
        REQUIRE(batch->tracks[0].artist == "Кино, Виктор Цой");
        REQUIRE(batch->tracks[0].durationMs == 284000);
        REQUIRE(batch->tracks[0].liked == true);

        REQUIRE(batch->tracks[1].id == "777888");
        REQUIRE(batch->tracks[1].albumId == "12345");
        REQUIRE(batch->tracks[1].title == "Перемен");
        REQUIRE(batch->tracks[1].artist == "Кино");
        REQUIRE(batch->tracks[1].durationMs == 296500);
        REQUIRE(batch->tracks[1].liked == false);
    }

    SECTION("Malformed JSON or missing sequence returns nullopt") {
        REQUIRE_FALSE(yw::ParseWaveTracksJson("not json").has_value());
        REQUIRE_FALSE(yw::ParseWaveTracksJson(R"({"result": {"batchId": "b1"}})").has_value());
        REQUIRE_FALSE(yw::ParseWaveTracksJson(R"({"result": {"batchId": "b1", "sequence": "bad"}})").has_value());
    }
}

TEST_CASE("SelectBestMp3Entry_SkipsPreviewsAndPrefersTargetBitrate", "[YandexProtocol]") {
    constexpr const char* kDownloadJson = R"({
        "result": [
            {
                "codec": "mp3",
                "bitrateInKbps": 192,
                "preview": true,
                "downloadInfoUrl": "https://storage.example/preview192"
            },
            {
                "codec": "flac",
                "bitrateInKbps": 1000,
                "preview": false,
                "downloadInfoUrl": "https://storage.example/flac"
            },
            {
                "codec": "mp3",
                "bitrateInKbps": 320,
                "preview": false,
                "downloadInfoUrl": "https://storage.example/mp3_320"
            },
            {
                "codec": "mp3",
                "bitrateInKbps": 192,
                "preview": false,
                "downloadInfoUrl": ""
            },
            {
                "codec": "mp3",
                "bitrateInKbps": 192,
                "preview": false,
                "downloadInfoUrl": "https://storage.example/mp3_192"
            },
            {
                "codec": "mp3",
                "bitrateInKbps": 128,
                "preview": false,
                "downloadInfoUrl": "https://storage.example/mp3_128"
            }
        ]
    })";

    const auto entries = yw::ParseDownloadInfoJson(kDownloadJson);
    REQUIRE(entries.size() == 6);

    SECTION("Prefers exact target bitrate 192 over 320 and ignores preview and empty URL") {
        const auto chosen = yw::SelectBestMp3Entry(entries, 192);
        REQUIRE(chosen.has_value());
        REQUIRE(chosen->bitrateInKbps == 192);
        REQUIRE(chosen->preview == false);
        REQUIRE(chosen->downloadInfoUrl == "https://storage.example/mp3_192");
    }

    SECTION("Falls back to highest bitrate <= preferred when exact target is absent") {
        const std::vector<yw::DownloadInfoEntry> noExact = {
            { "mp3", 128, false, "https://storage.example/mp3_128" },
            { "mp3", 320, false, "https://storage.example/mp3_320" },
        };

        const auto chosen = yw::SelectBestMp3Entry(noExact, 192);
        REQUIRE(chosen.has_value());
        REQUIRE(chosen->bitrateInKbps == 128);
        REQUIRE(chosen->downloadInfoUrl == "https://storage.example/mp3_128");
    }

    SECTION("Falls back to highest available non-preview mp3 when all exceed preferred") {
        const std::vector<yw::DownloadInfoEntry> allHigher = {
            { "mp3", 128, false, "https://storage.example/mp3_128" },
            { "mp3", 320, false, "https://storage.example/mp3_320" },
        };

        const auto chosen = yw::SelectBestMp3Entry(allHigher, 64);
        REQUIRE(chosen.has_value());
        REQUIRE(chosen->bitrateInKbps == 320);
        REQUIRE(chosen->downloadInfoUrl == "https://storage.example/mp3_320");
    }

    SECTION("Returns nullopt when no eligible mp3 entries exist") {
        const std::vector<yw::DownloadInfoEntry> ineligible = {
            { "mp3", 192, true, "https://storage.example/preview" },
            { "aac", 256, false, "https://storage.example/aac" },
            { "mp3", 320, false, "" },
        };
        REQUIRE_FALSE(yw::SelectBestMp3Entry(ineligible, 192).has_value());
        REQUIRE(yw::ParseDownloadInfoJson("invalid json").empty());
    }
}

TEST_CASE("ParseDownloadManifestXml_AndBuildDirectMp3Url_MatchesKnownMd5Vector", "[YandexProtocol]") {
    SECTION("Standard MD5 vectors via BCrypt") {
        REQUIRE(yw::ComputeMd5Hex("") == "d41d8cd98f00b204e9800998ecf8427e");
        REQUIRE(yw::ComputeMd5Hex("abc") == "900150983cd24fb0d6963f7d28e17f72");
        REQUIRE(yw::ComputeMd5Hex("XGRlBW9FXlekgbPrRHuSiArm/12345/67890.mp3secret_sig") ==
                "2d9047b38c24b67784951183f47bfbee");
    }

    SECTION("XML manifest with leading slash in path") {
        constexpr const char* kXml =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<download-info>"
            "<host>s123vla.storage.yandex.net</host>"
            "<path>/rm/12345/67890.mp3</path>"
            "<ts>00061234abcd</ts>"
            "<region>-1</region>"
            "<s>secret_sig</s>"
            "</download-info>";

        const auto manifest = yw::ParseDownloadManifestXml(kXml);
        REQUIRE(manifest.has_value());
        REQUIRE(manifest->host == "s123vla.storage.yandex.net");
        REQUIRE(manifest->path == "/rm/12345/67890.mp3");
        REQUIRE(manifest->ts == "00061234abcd");
        REQUIRE(manifest->s == "secret_sig");

        const std::string url = yw::BuildDirectMp3Url(*manifest);
        REQUIRE(url ==
                "https://s123vla.storage.yandex.net/get-mp3/"
                "2d9047b38c24b67784951183f47bfbee/00061234abcd/rm/12345/67890.mp3");
    }

    SECTION("XML manifest without leading slash in path produces identical signed URL") {
        constexpr const char* kXml =
            "<download-info>"
            "<host>s123vla.storage.yandex.net</host>"
            "<path>rm/12345/67890.mp3</path>"
            "<ts>00061234abcd</ts>"
            "<s>secret_sig</s>"
            "</download-info>";

        const auto manifest = yw::ParseDownloadManifestXml(kXml);
        REQUIRE(manifest.has_value());
        REQUIRE(yw::BuildDirectMp3Url(*manifest) ==
                "https://s123vla.storage.yandex.net/get-mp3/"
                "2d9047b38c24b67784951183f47bfbee/00061234abcd/rm/12345/67890.mp3");
    }

    SECTION("Missing or empty required tag returns nullopt") {
        REQUIRE_FALSE(yw::ParseDownloadManifestXml(
            "<download-info><host>h</host><path>/p</path><ts>1</ts></download-info>").has_value());
        REQUIRE_FALSE(yw::ParseDownloadManifestXml(
            "<download-info><host>h</host><path></path><ts>1</ts><s>s</s></download-info>").has_value());
        REQUIRE_FALSE(yw::ParseDownloadManifestXml(
            "<download-info><host></host><path>/p</path><ts>1</ts><s>s</s></download-info>").has_value());
        REQUIRE_FALSE(yw::ParseDownloadManifestXml(
            "<download-info><host>h</host><path>/p</path><ts></ts><s>s</s></download-info>").has_value());
        REQUIRE_FALSE(yw::ParseDownloadManifestXml("").has_value());
    }
}

TEST_CASE("BuildFeedbackPayloadJson_AndSettings2PayloadJson", "[YandexProtocol]") {
    SECTION("Feedback payload for trackFinished includes trackId, batchId, totalPlayedSeconds") {
        const std::string raw = yw::BuildFeedbackPayloadJson(
            "trackFinished",
            "543210:9001",
            "batch-rotor-001",
            142.5,
            "2026-12-06T20:00:00Z");

        const auto j = nlohmann::json::parse(raw, nullptr, false);
        REQUIRE(j.is_object());
        REQUIRE(j.at("type") == "trackFinished");
        REQUIRE(j.at("timestamp") == "2026-12-06T20:00:00Z");
        REQUIRE(j.at("from") == "cyberpunk2077-yandex-wave");
        REQUIRE(j.at("trackId") == "543210:9001");
        REQUIRE(j.at("batchId") == "batch-rotor-001");
        REQUIRE_THAT(j.at("totalPlayedSeconds").get<double>(),
                     Catch::Matchers::WithinAbs(142.5, 1e-9));
    }

    SECTION("Feedback payload for skip includes totalPlayedSeconds") {
        const std::string raw = yw::BuildFeedbackPayloadJson(
            "skip",
            "543210:9001",
            "batch-rotor-001",
            12.25,
            "2026-12-06T20:01:00Z");

        const auto j = nlohmann::json::parse(raw, nullptr, false);
        REQUIRE(j.is_object());
        REQUIRE(j.at("type") == "skip");
        REQUIRE_THAT(j.at("totalPlayedSeconds").get<double>(),
                     Catch::Matchers::WithinAbs(12.25, 1e-9));
    }

    SECTION("Feedback payload for radioStarted omits empty trackId/batchId and totalPlayedSeconds") {
        const std::string raw = yw::BuildFeedbackPayloadJson(
            "radioStarted",
            "",
            "",
            0.0,
            "2026-12-06T19:59:00Z");

        const auto j = nlohmann::json::parse(raw, nullptr, false);
        REQUIRE(j.is_object());
        REQUIRE(j.at("type") == "radioStarted");
        REQUIRE(j.at("timestamp") == "2026-12-06T19:59:00Z");
        REQUIRE(j.at("from") == "cyberpunk2077-yandex-wave");
        REQUIRE_FALSE(j.contains("trackId"));
        REQUIRE_FALSE(j.contains("batchId"));
        REQUIRE_FALSE(j.contains("totalPlayedSeconds"));
    }

    SECTION("Settings2 payload encodes moodEnergy, diversity, language") {
        const yw::WaveSettings settings{ "active", "discover", "not-russian" };
        const std::string raw = yw::BuildSettings2PayloadJson(settings);
        const auto j = nlohmann::json::parse(raw, nullptr, false);

        REQUIRE(j.is_object());
        REQUIRE(j.size() == 3);
        REQUIRE(j.at("moodEnergy") == "active");
        REQUIRE(j.at("diversity") == "discover");
        REQUIRE(j.at("language") == "not-russian");
    }

    SECTION("IsValidWaveSettings validates allowed enums") {
        REQUIRE(yw::IsValidWaveSettings({ "all", "default", "any" }));
        REQUIRE(yw::IsValidWaveSettings({ "active", "favorite", "russian" }));
        REQUIRE(yw::IsValidWaveSettings({ "fun", "popular", "not-russian" }));
        REQUIRE(yw::IsValidWaveSettings({ "calm", "discover", "any" }));
        REQUIRE(yw::IsValidWaveSettings({ "sad", "default", "russian" }));

        REQUIRE_FALSE(yw::IsValidWaveSettings({ "happy", "default", "any" }));
        REQUIRE_FALSE(yw::IsValidWaveSettings({ "all", "unknown", "any" }));
        REQUIRE_FALSE(yw::IsValidWaveSettings({ "all", "default", "english" }));
        REQUIRE_FALSE(yw::IsValidWaveSettings({ "", "default", "any" }));
    }
}
