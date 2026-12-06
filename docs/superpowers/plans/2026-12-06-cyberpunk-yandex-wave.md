# Cyberpunk 2077 «Яндекс Музыка — Моя волна» Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a native RED4ext C++20 mod for Cyberpunk 2077 that registers Yandex Music «Моя волна» as a first-class in-game radio station (via RadioExt + custom `.archive` icon) with an in-menu native Redscript/Codeware control panel (mouse + keyboard/gamepad, slow-mo on focus) and zero external companion process.

**Architecture:** All networking, Yandex Rotor API orchestration, and local loopback MP3 streaming (`127.0.0.1:<port>/stream.mp3`) live inside a single in-process RED4ext plugin (`YandexWave.dll`) split into a pure testable C++ core library (`yandex_wave_core`) and a thin `RedLib` RTTI bridge (`YandexWaveBridge`). `RadioExt` handles native car/Radioport audio and dialogue ducking, a ~50-line headless CET Lua adapter syncs active-station state from `RadioExt` and registers driving hotkeys, and `Redscript + Codeware` renders the docked native UI panel inside `VehicleRadioPopupGameController` plus track-change HUD toasts.

**Tech Stack:** C++20 (CMake + MSVC), `RED4ext.SDK`, `RedLib`, `nlohmann/json`, Windows `WinHTTP` + `WinSock2` + `BCrypt`, `Catch2` (or lightweight CTest harness), `Redscript` + `Codeware`, `Cyber Engine Tweaks` (headless Lua adapter only), `RadioExt`, `WolvenKit.CLI` (`.xbm` + `.inkatlas` -> `.archive`), Python 3 (one-time OAuth helper).

**Spec:** [2026-12-06-cyberpunk-yandex-wave-design.md](file:///c:/Users/Vadim/Desktop/google/docs/superpowers/specs/2026-12-06-cyberpunk-yandex-wave-design.md)

## Global Constraints

- Platform: Windows x64, pinned to the exact Cyberpunk 2077 build installed on the author's PC (read from `Cyberpunk2077.exe` in Task 1 before pinning `RED4ext.SDK`, `RedLib`, `Codeware`, and Redscript signatures).
- Player mod dependencies: `RED4ext`, `redscript`, `Codeware`, `RadioExt`, and `Cyber Engine Tweaks` (RadioExt's own prerequisite). No external companion daemon, no CET ImGui, no file-based IPC, no `RedHttpClient`, no external `libcurl`/`OpenSSL` DLLs.
- Zero game crashes or main-thread stalls: every WinHTTP call, MP3 download, and WinSock operation runs strictly on background threads; every RTTI method exported to Redscript catches all exceptions and returns immediately.
- Clean shutdown: `EMainReason::Unload` cancels in-flight HTTP/socket operations and joins all worker threads within a bounded timeout (<= 2 s) so `Cyberpunk2077.exe` never hangs on exit.
- Secret hygiene: `oauth_token` lives only in local `red4ext/plugins/YandexWave/config.json`, is excluded via `.gitignore` and release packaging, and is never written to logs in plain text.
- Loopback audio compatibility: `metadata.json` binds explicitly to `http://127.0.0.1:<port>/stream.mp3` (never `localhost`); the stream emits `Content-Type: audio/mpeg` with raw MPEG audio frames (ID3v2/ID3v1 stripped).
- Cyrillic rendering: all in-game track titles, artists, statuses, and labels render via native Cyberpunk `inkWidget` (`raj.inkfontfamily`).
- Standard Nexus Mods / Vortex / MO2 install layout: `archive/pc/mod/YandexWave.archive`, `red4ext/plugins/YandexWave/`, `r6/scripts/YandexWave/`, `bin/x64/plugins/cyber_engine_tweaks/mods/YandexWave/init.lua`, and `bin/x64/plugins/cyber_engine_tweaks/mods/radioExt/radios/YandexWave/metadata.json`.

## Review Focus

1. **Stuck slow-motion or stuck mouse cursor on unexpected radio popup dismissal** (e.g., combat hit, cutscene, vehicle exit, or `Esc` while the «Моя волна» panel has focus) -> `OnUninitialize` and focus-exit paths must unconditionally clear time dilation and restore cursor/input context (verified in Task 9).
2. **Rapid consecutive Skip / Dislike spam** (pressing Skip 5 times within 1 second) -> must coalesce skips cleanly, send at most one `skip` feedback per track ID, and never corrupt stream state (pinned by test in Task 5).
3. **ID3v2-padded, garbage-prefixed, or truncated MP3 payloads from Yandex CDN** -> `Mp3FrameSanitizer` must strip arbitrary ID3v2/v1 headers, emit only valid MPEG frames, and recover cleanly to the next track when a payload has zero valid frames (pinned by tests in Task 4 & Task 5).
4. **FMOD disconnecting and reconnecting to `127.0.0.1:<port>/stream.mp3`** (Radioport toggle or switching stations back and forth) -> `AudioStreamServer` must accept reconnects cleanly without socket leaks or deadlocks and resume from the paused track position (pinned by test in Task 4).
5. **Missing/malformed `config.json`, empty token, or HTTP 401/403 token expiration** -> must never throw uncaught exceptions, never log the token string, and expose exact Russian status text (`Нужен OAuth-токен в config.json` / `Токен недействителен или истёк`) via `YandexWaveBridge` (pinned by tests in Task 1 & Task 3).

---

## File Structure Overview

```text
.
├── CMakeLists.txt
├── .gitignore
├── README.md
├── assets/
│   └── icon/
│       └── yandex_wave_icon.png
├── src/
│   ├── core/
│   │   ├── Config.hpp / Config.cpp                 # config.json parsing, defaults, token redaction
│   │   ├── Logger.hpp / Logger.cpp                 # thread-safe file logger with secret scrubbing
│   │   ├── Types.hpp                               # WaveSettings, TrackInfo, StateSnapshot, StatusCode
│   │   ├── YandexProtocol.hpp / YandexProtocol.cpp # JSON/XML parsers, MD5 get-mp3 signer, payload builders
│   │   ├── IYandexClient.hpp                       # abstract client interface for WaveController testing
│   │   ├── YandexMusicClient.hpp / .cpp            # WinHTTP HTTPS client + backoff + cancellation
│   │   ├── Mp3FrameSanitizer.hpp / .cpp            # ID3 stripper, MPEG frame parser, pacing & silence frames
│   │   ├── AudioStreamServer.hpp / .cpp            # WinSock2 127.0.0.1 HTTP MP3 server
│   │   └── WaveController.hpp / .cpp               # serialized worker, prefetch queue, pause/resume, feedback
│   └── plugin/
│       ├── YandexWaveBridge.hpp / .cpp             # RedLib RTTI_DEFINE_CLASS wrapper over WaveController
│       └── main.cpp                                # RED4ext Query/Supports/Main Load/Unload lifecycle
├── tests/
│   ├── test_main.cpp
│   ├── test_config_logger.cpp
│   ├── test_yandex_protocol.cpp
│   ├── test_yandex_client.cpp
│   ├── test_mp3_and_stream_server.cpp
│   └── test_wave_controller.cpp
├── mod/
│   ├── red4ext/plugins/YandexWave/config.example.json
│   ├── bin/x64/plugins/cyber_engine_tweaks/mods/radioExt/radios/YandexWave/metadata.json
│   ├── bin/x64/plugins/cyber_engine_tweaks/mods/YandexWave/init.lua
│   └── r6/scripts/YandexWave/
│       ├── YandexWaveBridge.reds                   # native class decl + Russian label helpers
│       ├── YandexWaveRadioPanel.reds               # docked panel in VehicleRadioPopupGameController
│       └── YandexWaveHudToast.reds                 # 4.5s track-change & hotkey HUD banner
└── tools/
    ├── build_icon_archive.ps1                      # builds YandexWave.archive via WolvenKit.CLI
    ├── get_yandex_token.py                         # one-time OAuth token helper (never needed during play)
    └── package_release.ps1                         # packages clean Nexus/Vortex zip (excludes config.json)
```

---

### Task 1: Environment Probe, Repo Scaffolding, Config & Secret-Safe Logger

**Files:**
- Create: `.gitignore`
- Create: `CMakeLists.txt`
- Create: `mod/red4ext/plugins/YandexWave/config.example.json`
- Create: `src/core/Types.hpp`
- Create: `src/core/Config.hpp`, `src/core/Config.cpp`
- Create: `src/core/Logger.hpp`, `src/core/Logger.cpp`
- Test: `tests/test_main.cpp`, `tests/test_config_logger.cpp`

**Interfaces:**
- Consumes: `nlohmann/json` (via CMake `FetchContent`), `Catch2` (via `FetchContent`).
- Produces:
  - `yw::StatusCode` enum (`Ready`, `Loading`, `MissingToken`, `AuthError`, `NetworkError`, `Paused`)
  - `yw::WaveSettings { std::string moodEnergy{"all"}; std::string diversity{"default"}; std::string language{"any"}; }`
  - `yw::TrackInfo { std::string id; std::string albumId; std::string title; std::string artist; uint32_t durationMs{0}; bool liked{false}; bool disliked{false}; }`
  - `yw::StateSnapshot { uint64_t revision{0}; yw::TrackInfo track; yw::WaveSettings settings; yw::StatusCode status{StatusCode::Loading}; std::string errorMessage; bool stationActive{false}; }`
  - `yw::Config { std::string oauthToken; uint16_t streamPort{47321}; uint32_t preferredBitrateKbps{192}; bool pauseWhenInactive{true}; std::string stationName{"Моя волна"}; }`
  - `yw::ConfigLoadResult yw::LoadConfigFromFile(const std::filesystem::path& path)`
  - `yw::Logger` (`Init(path)`, `SetSecretToScrub(secret)`, `Info/Warn/Error(msg)`, `Flush()`)

- [ ] **Step 1: Verify local Cyberpunk 2077 installation version and build toolchain**

Run PowerShell to detect:
1. Installed Cyberpunk 2077 path and `Cyberpunk2077.exe` `FileVersionInfo.ProductVersion` (e.g., `2.21` / `2.3x`) plus installed `RED4ext`, `Codeware`, `RadioExt`, `CET` versions.
2. MSVC (`cl.exe`), `cmake`, `git`, and `WolvenKit.CLI` availability; record the detected Cyberpunk patch version in `CMakeLists.txt` comments and install/locate missing build tools before continuing.

Expected: Exact Cyberpunk 2077 version number confirmed; CMake + MSVC C++20 compiler runnable from shell.

- [ ] **Step 2: Initialize git repo and write `.gitignore` + `CMakeLists.txt` + `config.example.json`**

- `.gitignore` excludes `build/`, `dist/`, `**/config.json`, `*.log`, `.vs/`, `out/`.
- `CMakeLists.txt` defines:
  - `yandex_wave_core` (STATIC, C++20, UTF-8 `/utf-8`, links `winhttp`, `ws2_32`, `bcrypt`, `nlohmann_json::nlohmann_json`).
  - Option `YANDEX_WAVE_BUILD_PLUGIN` (OFF by default until Task 6 wires `RED4ext.SDK` + `RedLib`, ON for DLL build).
  - `yandex_wave_tests` (links `yandex_wave_core`, `Catch2::Catch2WithMain`), registered with `ctest`.
- `mod/red4ext/plugins/YandexWave/config.example.json` contains exact keys: `oauth_token` (`""`), `stream_port` (`47321`), `preferred_bitrate_kbps` (`192`), `pause_when_inactive` (`true`), `station_name` (`"Моя волна"`).

- [ ] **Step 3: Write failing tests in `tests/test_config_logger.cpp`**

Test cases (covering Review Focus #5):
- `MissingConfigFile_ReturnsMissingTokenStatus`: loading a nonexistent path returns `ok == false`, `status == StatusCode::MissingToken`, `errorMessage == "Нужен OAuth-токен в config.json"`, and default `streamPort == 47321`.
- `MalformedJson_DoesNotThrowAndReturnsError`: invalid JSON returns `ok == false` without throwing.
- `ValidConfig_ParsesAllFieldsAndDefaults`: parses custom port, token, bitrate, `pause_when_inactive: false`.
- `EmptyToken_ReturnsMissingToken`: valid JSON with `oauth_token: ""` yields `StatusCode::MissingToken` and `"Нужен OAuth-токен в config.json"`.
- `Logger_ScrubsOAuthTokenFromOutput`: logging a string containing `y0_SECRET_TOKEN_12345` writes `[REDACTED]` to the log file and never writes the token substring.

- [ ] **Step 4: Run tests to verify failure**

Run: `cmake -B build -S . -G "Visual Studio 17 2022" -A x64; cmake --build build --target yandex_wave_tests; ctest --test-dir build --output-on-failure`
Expected: FAIL (missing `Config.hpp`/`Logger.hpp` symbols).

- [ ] **Step 5: Implement `src/core/Types.hpp`, `src/core/Config.*`, and `src/core/Logger.*`**

- `LoadConfigFromFile` catches all `nlohmann::json::exception` and filesystem errors, clamps `streamPort` to `[1024, 65535]` (default `47321`), and validates non-empty `oauthToken`.
- `Logger` replaces every occurrence of the registered secret string with `[REDACTED]` under a mutex before writing timestamped UTF-8 lines.

- [ ] **Step 6: Run tests to verify pass**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build --output-on-failure`
Expected: All 5 test cases in `test_config_logger` PASS.

- [ ] **Step 7: Commit**

```powershell
git add .gitignore CMakeLists.txt mod/red4ext/plugins/YandexWave/config.example.json src/core/Types.hpp src/core/Config.hpp src/core/Config.cpp src/core/Logger.hpp src/core/Logger.cpp tests/test_main.cpp tests/test_config_logger.cpp
git commit -m "feat: scaffold CMake project, core types, config loader, and secret-scrubbing logger"
```

---

### Task 2: Yandex Music Protocol Parsers, Payload Builders & MD5 MP3 Signer

**Files:**
- Create: `src/core/YandexProtocol.hpp`, `src/core/YandexProtocol.cpp`
- Test: `tests/test_yandex_protocol.cpp`

**Interfaces:**
- Consumes: `yw::TrackInfo`, `yw::WaveSettings` from `src/core/Types.hpp`.
- Produces:
  - `yw::AccountStatus { std::string uid; bool hasPlus{false}; }`
  - `yw::WaveBatch { std::string batchId; std::vector<yw::TrackInfo> tracks; }`
  - `yw::DownloadInfoEntry { std::string codec; uint32_t bitrateInKbps{0}; bool preview{false}; std::string downloadInfoUrl; }`
  - `yw::DownloadXmlManifest { std::string host; std::string path; std::string ts; std::string s; }`
  - `std::optional<yw::AccountStatus> yw::ParseAccountStatusJson(std::string_view json)`
  - `std::optional<yw::WaveBatch> yw::ParseWaveTracksJson(std::string_view json)`
  - `std::vector<yw::DownloadInfoEntry> yw::ParseDownloadInfoJson(std::string_view json)`
  - `std::optional<yw::DownloadInfoEntry> yw::SelectBestMp3Entry(const std::vector<yw::DownloadInfoEntry>& entries, uint32_t preferredBitrateKbps)`
  - `std::optional<yw::DownloadXmlManifest> yw::ParseDownloadManifestXml(std::string_view xml)`
  - `std::string yw::ComputeMd5Hex(std::string_view input)` (Windows `BCrypt` MD5)
  - `std::string yw::BuildDirectMp3Url(const yw::DownloadXmlManifest& manifest)`
  - `std::string yw::BuildFeedbackPayloadJson(std::string_view type, std::string_view trackIdWithAlbum, std::string_view batchId, double totalPlayedSeconds, std::string_view isoTimestamp)`
  - `std::string yw::BuildSettings2PayloadJson(const yw::WaveSettings& settings)`
  - `bool yw::IsValidWaveSettings(const yw::WaveSettings& settings)`

- [ ] **Step 1: Write failing tests in `tests/test_yandex_protocol.cpp`**

Test cases:
- `ParseAccountStatus_ExtractsUidAndPlusFlag`: verifies `uid` and `plus.hasPlus == true` (and `false` when absent).
- `ParseWaveTracks_ExtractsBatchIdAndCyrillicTracks`: parses real-shape Rotor response with Russian artist/title (`"Кино"`, `"Группа крови"`), multiple artists joined by `", "`, `albumId`, `durationMs`, and skips entries with missing `track`.
- `SelectBestMp3Entry_SkipsPreviewsAndPrefersTargetBitrate`: ignores `preview: true` and non-`mp3` codecs; picks `mp3/192` over `320` when preferred is `192`, falls back to highest non-preview `mp3` if preferred bitrate missing.
- `ParseDownloadManifestXml_AndBuildDirectMp3Url_MatchesKnownMd5Vector`: verifies exact Yandex signing algorithm:
  - `salt = "XGRlBW9FXlekgbPrRHuSiA"`
  - `trimmed_path` drops leading `'/'` if present
  - `sign = md5_hex(salt + trimmed_path + s)`
  - `url = "https://" + host + "/get-mp3/" + sign + "/" + ts + "/" + trimmed_path`
  - Assert exact expected lowercase hex MD5 and full URL against a precomputed vector, both with and without leading `'/'` in `<path>`.
- `BuildFeedbackPayloadJson_AndSettings2PayloadJson`: verifies exact keys (`type`, `timestamp`, `trackId`, `totalPlayedSeconds`, `from`, and `moodEnergy`, `diversity`, `language`) and rejects invalid enum values via `IsValidWaveSettings` (allowed sets: `moodEnergy` in `all|active|fun|calm|sad`, `diversity` in `default|favorite|popular|discover`, `language` in `any|russian|not-russian`).

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build -R Protocol --output-on-failure`
Expected: FAIL (missing `YandexProtocol` implementation).

- [ ] **Step 3: Implement `src/core/YandexProtocol.hpp` and `src/core/YandexProtocol.cpp`**

Use `BCryptOpenAlgorithmProvider(BCRYPT_MD5_ALGORITHM)` for `ComputeMd5Hex`, `nlohmann::json` (with `allow_exceptions = false`) for all JSON parsing, and focused tag extraction (`<host>`, `<path>`, `<ts>`, `<s>`) for the tiny Yandex XML manifest.

- [ ] **Step 4: Run tests to verify pass**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build --output-on-failure`
Expected: All `YandexProtocol` tests PASS.

- [ ] **Step 5: Commit**

```powershell
git add src/core/YandexProtocol.hpp src/core/YandexProtocol.cpp tests/test_yandex_protocol.cpp
git commit -m "feat: add Yandex Music Rotor JSON/XML parsers and MD5 MP3 URL signer"
```

---

### Task 3: WinHTTP Yandex Music Client with Backoff & Cancellation

**Files:**
- Create: `src/core/IYandexClient.hpp`
- Create: `src/core/YandexMusicClient.hpp`, `src/core/YandexMusicClient.cpp`
- Test: `tests/test_yandex_client.cpp`

**Interfaces:**
- Consumes: `src/core/YandexProtocol.hpp`, `src/core/Logger.hpp`, `src/core/Types.hpp`.
- Produces:
  - `yw::ApiResult<T> { std::optional<T> value; yw::StatusCode errorStatus{StatusCode::Ready}; std::string errorMessage; int httpStatus{0}; }`
  - `yw::IHttpBackend` (seam for deterministic unit tests): `HttpResponse Send(const HttpRequest& req, const std::atomic<bool>& cancelFlag)`
  - `yw::WinHttpBackend : public yw::IHttpBackend` (real Windows `WinHTTP` HTTPS implementation with connect/send/receive timeouts = 8000 ms, gzip decompression option `WINHTTP_OPTION_DECOMPRESSION`, and abort-on-cancel)
  - `yw::IYandexClient`:
    - `ApiResult<AccountStatus> GetAccountStatus(const std::atomic<bool>& cancel)`
    - `ApiResult<WaveBatch> FetchWaveTracks(std::string_view lastTrackId, const std::atomic<bool>& cancel)`
    - `ApiResult<std::string> ResolveTrackMp3Url(std::string_view trackId, uint32_t preferredBitrateKbps, const std::atomic<bool>& cancel)`
    - `ApiResult<std::vector<uint8_t>> DownloadMp3Bytes(std::string_view url, const std::atomic<bool>& cancel)`
    - `ApiResult<bool> SendFeedback(std::string_view type, std::string_view trackIdWithAlbum, std::string_view batchId, double playedSeconds, const std::atomic<bool>& cancel)`
    - `ApiResult<bool> SetTrackLiked(std::string_view uid, std::string_view trackId, bool liked, const std::atomic<bool>& cancel)`
    - `ApiResult<bool> AddTrackDislike(std::string_view uid, std::string_view trackId, const std::atomic<bool>& cancel)`
    - `ApiResult<bool> UpdateWaveSettings(const WaveSettings& settings, const std::atomic<bool>& cancel)`
  - `yw::YandexMusicClient : public yw::IYandexClient`

- [ ] **Step 1: Write failing tests in `tests/test_yandex_client.cpp`**

Test cases (using a mock `IHttpBackend`, covering Review Focus #5):
- `AuthHeaders_AreAttachedToApiCalls_ButNotCdnDownloads`: verifies `Authorization: OAuth <token>` and `X-Yandex-Music-Device` are sent to `api.music.yandex.net`, and NOT leaked to storage CDN host on `DownloadMp3Bytes`.
- `Http401Or403_ReturnsAuthErrorWithRussianMessage`: returns `StatusCode::AuthError` and `"Токен недействителен или истёк"`.
- `AccountWithoutPlus_ReturnsClearError`: `hasPlus == false` returns `StatusCode::AuthError` and `"Для «Моей волны» требуется подписка Яндекс Плюс"`.
- `Http429Or500_ReturnsNetworkErrorWithoutThrowing`: returns `StatusCode::NetworkError` and `"Нет связи с Яндекс Музыкой"`.
- `CancelFlagSet_AbortsImmediately`: returns early with cancellation result without making follow-up requests.
- `UpdateWaveSettings_PostsToSettings2Endpoint`: verifies exact path `/rotor/station/user:onyourwave/settings2` and JSON body.
- `LikeUnlikeDislike_CallsExpectedUserEndpoints`: verifies `/users/{uid}/likes/tracks/add-multiple`, `/users/{uid}/likes/tracks/remove`, `/users/{uid}/dislikes/tracks/add-multiple`.

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build -R Client --output-on-failure`
Expected: FAIL (missing `YandexMusicClient`).

- [ ] **Step 3: Implement `IYandexClient.hpp` and `YandexMusicClient.{hpp,cpp}`**

- Implement `WinHttpBackend` using WinHTTP handles wrapped in RAII guards, setting `WINHTTP_DECOMPRESSION_FLAG_GZIP`, 8 s timeouts, and closing the request handle when `cancelFlag` triggers.
- Implement `YandexMusicClient` delegating JSON/XML parsing to `YandexProtocol` and logging sanitized error codes via `Logger`.

- [ ] **Step 4: Run tests to verify pass**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build --output-on-failure`
Expected: All `YandexMusicClient` tests PASS.

- [ ] **Step 5: Commit**

```powershell
git add src/core/IYandexClient.hpp src/core/YandexMusicClient.hpp src/core/YandexMusicClient.cpp tests/test_yandex_client.cpp
git commit -m "feat: add WinHTTP Yandex Music client with cancellation and auth error handling"
```

---

### Task 4: MP3 Frame Sanitizer & Real-Time Loopback Streamer (`127.0.0.1`)

**Files:**
- Create: `src/core/Mp3FrameSanitizer.hpp`, `src/core/Mp3FrameSanitizer.cpp`
- Create: `src/core/AudioStreamServer.hpp`, `src/core/AudioStreamServer.cpp`
- Test: `tests/test_mp3_and_stream_server.cpp`

**Interfaces:**
- Consumes: `src/core/Logger.hpp`.
- Produces:
  - `yw::Mp3Frame { size_t offset; size_t size; uint32_t sampleRate; uint32_t bitrateKbps; double durationMs; }`
  - `yw::SanitizedTrack { std::vector<uint8_t> rawFrames; std::vector<yw::Mp3Frame> frames; double totalDurationSec{0.0}; }`
  - `yw::SanitizedTrack yw::SanitizeMp3Buffer(const std::vector<uint8_t>& input)`
  - `std::vector<uint8_t> yw::MakeSilentMp3Frame(uint32_t sampleRate = 44100, uint32_t bitrateKbps = 192)`
  - `yw::AudioStreamServer`:
    - `bool Start(uint16_t port)` (binds strictly to `127.0.0.1:<port>`, supports `port == 0` in tests and exposes `uint16_t BoundPort() const`)
    - `void Stop()` (closes listener & client sockets, joins server thread <= 1 s)
    - `void LoadTrack(std::shared_ptr<const yw::SanitizedTrack> track, std::function<void()> onTrackEnded)` (replaces active track immediately at next frame boundary, resets playback position to 0)
    - `void SetPaused(bool paused)` (when `true`, emits silent MPEG frames without advancing current track frame index or `playedSeconds`)
    - `double CurrentPlayedSeconds() const`

- [ ] **Step 1: Write failing tests in `tests/test_mp3_and_stream_server.cpp`**

Helper constructs valid synthetic MPEG-1 Layer III 192 kbps / 44100 Hz frames (each 626 bytes, ~26.12 ms).
Test cases (covering Review Focus #3 and #4):
- `SanitizeMp3Buffer_StripsId3v2PrefixAndId3v1Suffix`: wraps 5 synthetic frames in a 2048-byte ID3v2.3 header + 128-byte `TAG` footer; asserts `frames.size() == 5`, `rawFrames` starts with `0xFF 0xFB`, and no ID3 bytes remain.
- `SanitizeMp3Buffer_HandlesTruncatedOrGarbagePayload`: garbage-only buffer returns `frames.empty() == true` without crashing; truncated final frame is dropped cleanly while preceding valid frames survive.
- `StreamServer_ServesValidHttpAudioMpegHeaderOnLoopback`: starts server on `127.0.0.1:0`, connects via real WinSock2 TCP client, sends `GET /stream.mp3 HTTP/1.1`, asserts response starts with `HTTP/1.1 200 OK`, includes `Content-Type: audio/mpeg`, and streams valid `0xFF 0xFB` frames.
- `StreamServer_PauseHoldsTrackPosition_AndResumeContinues`: loads track, pauses after first few frames, reads bytes during pause (verifying silent frames arrive while `CurrentPlayedSeconds()` stays frozen), unpauses, verifies track resumes and invokes `onTrackEnded` on completion.
- `StreamServer_LoadTrackDuringPlayback_SwitchesImmediately`: switches to a second distinct track mid-stream and verifies new track bytes appear immediately at a frame boundary.
- `StreamServer_ClientDisconnectAndReconnect_RecoversCleanly`: drops first TCP client abruptly, opens a second TCP client to `/stream.mp3`, asserts second client receives valid HTTP 200 + frames without error, and `Stop()` completes in < 1000 ms.

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build -R Mp3 --output-on-failure`
Expected: FAIL (missing `Mp3FrameSanitizer` and `AudioStreamServer`).

- [ ] **Step 3: Implement `Mp3FrameSanitizer.{hpp,cpp}` and `AudioStreamServer.{hpp,cpp}`**

- `SanitizeMp3Buffer` parses ID3v2 synchsafe size header (`"ID3"`), scans for valid MPEG-1/2 Layer III sync headers (`0xFFE0`), computes exact frame byte length (`floor(144 * bitrate / sampleRate) + padding` for MPEG-1 Layer III), validates next sync word, drops trailing `TAG` (ID3v1), and records exact frame index + duration.
- `AudioStreamServer` paces writes using `std::chrono::steady_clock` with a small ~150 ms initial burst (for fast FMOD startup) then 1x real-time pacing so skip latency stays minimal; replaces any prior client socket cleanly when FMOD reconnects.

- [ ] **Step 4: Run tests to verify pass**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build --output-on-failure`
Expected: All `Mp3FrameSanitizer` and `AudioStreamServer` tests PASS.

- [ ] **Step 5: Commit**

```powershell
git add src/core/Mp3FrameSanitizer.hpp src/core/Mp3FrameSanitizer.cpp src/core/AudioStreamServer.hpp src/core/AudioStreamServer.cpp tests/test_mp3_and_stream_server.cpp
git commit -m "feat: add MP3 frame sanitizer and paced 127.0.0.1 loopback audio stream server"
```

---

### Task 5: Wave Session Orchestrator (`WaveController`)

**Files:**
- Create: `src/core/WaveController.hpp`, `src/core/WaveController.cpp`
- Test: `tests/test_wave_controller.cpp`

**Interfaces:**
- Consumes: `yw::IYandexClient`, `yw::AudioStreamServer`, `yw::SanitizeMp3Buffer`, `yw::Config`, `yw::Logger`, `yw::Types`.
- Produces:
  - `yw::WaveController(yw::Config config, std::unique_ptr<yw::IYandexClient> client, yw::AudioStreamServer& streamServer)`
  - `void Start()` / `void Stop()` (bounded clean shutdown <= 1.5 s)
  - `yw::StateSnapshot GetSnapshot() const` (lock-minimal copy)
  - Non-blocking commands pushed to serialized worker queue:
    - `void RequestSkip()`
    - `void RequestToggleLike()`
    - `void RequestDislike()`
    - `void RequestSetWaveSettings(const yw::WaveSettings& settings)`
    - `void SetStationActive(bool active)`

- [ ] **Step 1: Write failing tests in `tests/test_wave_controller.cpp`**

Using a thread-safe `FakeYandexClient` returning synthetic MP3 buffers and recording every API call (covering Review Focus #2 and #3):
- `Startup_AuthenticatesFetchesTracksAndPrefetchesNext`: verifies `GetAccountStatus`, `FetchWaveTracks`, `SendFeedback("radioStarted")`, `SendFeedback("trackStarted")`, and `GetSnapshot()` exposes track 1 title/artist with `StatusCode::Ready` (or `Paused` if `pauseWhenInactive && !stationActive`).
- `SetStationActive_PausesAndResumesPlayback`: toggling `false` pauses `AudioStreamServer` and freezes played seconds; toggling `true` resumes playback without refetching or losing the current track.
- `RapidSkipSpam_CoalescesSkipsAndNeverDuplicatesFeedback`: calling `RequestSkip()` 5 times in a tight loop sends at most ONE `skip` feedback per track ID, advances cleanly without deadlock, and never drops state consistency.
- `ToggleLike_UpdatesOptimisticallyAndRollsBackOnFailure`: updates `snapshot.track.liked` immediately; when `FakeYandexClient::SetTrackLiked` fails, reverts `liked` and records error status.
- `Dislike_CallsDislikeEndpointAndSkipsTrack`: sends `AddTrackDislike` + `skip` feedback and advances immediately to the next prefetched track.
- `UpdateWaveSettings_ClearsQueueFetchesFreshBatchAndRollsBackOnError`: verifies `UpdateWaveSettings` resets queue & loads new wave batch on success, and restores previous `WaveSettings` + sets error message on API failure.
- `CorruptMp3Download_SkipsGracefullyToNextTrack`: when track 1 returns garbage bytes (`SanitizeMp3Buffer` empty), controller automatically advances to track 2 without crashing or stalling.
- `Stop_ShutsDownCleanlyUnderOneSecond`: `Stop()` returns promptly even when a fake call is waiting on `cancel`.

- [ ] **Step 2: Run tests to verify failure**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build -R WaveController --output-on-failure`
Expected: FAIL (missing `WaveController`).

- [ ] **Step 3: Implement `src/core/WaveController.hpp` and `src/core/WaveController.cpp`**

- Maintain a single dedicated worker thread consuming an event queue (`Skip`, `ToggleLike`, `Dislike`, `SetSettings`, `TrackEnded`, `StationActiveChanged`, `RetryTimer`).
- Keep `StateSnapshot` guarded by a short-lived `std::mutex` and bump `revision` on every state change.
- Track `lastSkippedTrackId` and a 350 ms skip coalesce window so rapid skips cannot emit duplicate `skip` events for the same track.
- Prefetch the next track's MP3 bytes in the background whenever queue depth >= 2, and request the next batch when remaining tracks <= 2.

- [ ] **Step 4: Run tests to verify pass**

Run: `cmake --build build --target yandex_wave_tests; ctest --test-dir build --output-on-failure`
Expected: ALL C++ core tests (`test_config_logger`, `test_yandex_protocol`, `test_yandex_client`, `test_mp3_and_stream_server`, `test_wave_controller`) PASS.

- [ ] **Step 5: Commit**

```powershell
git add src/core/WaveController.hpp src/core/WaveController.cpp tests/test_wave_controller.cpp
git commit -m "feat: implement WaveController with prefetch queue, debounce, rollback, and pause/resume"
```

---

### Task 6: RED4ext + RedLib Native C++ Plugin (`YandexWave.dll`)

**Files:**
- Modify: `CMakeLists.txt` (enable `YandexWave` SHARED target linked against pinned `RED4ext.SDK` + `RedLib`)
- Create: `src/plugin/YandexWaveBridge.hpp`, `src/plugin/YandexWaveBridge.cpp`
- Create: `src/plugin/main.cpp`

**Interfaces:**
- Consumes: `yw::Config`, `yw::Logger`, `yw::AudioStreamServer`, `yw::YandexMusicClient`, `yw::WaveController`, `RED4ext.SDK`, `RedLib`.
- Produces (native Redscript class `YandexWaveBridge` registered via `RTTI_DEFINE_CLASS`):
  - `static uint64_t GetStateRevision()`
  - `static Red::CString GetTrackTitle()`
  - `static Red::CString GetTrackArtist()`
  - `static bool IsLiked()`
  - `static bool IsDisliked()`
  - `static Red::CString GetMoodEnergy()`
  - `static Red::CString GetDiversity()`
  - `static Red::CString GetLanguage()`
  - `static int32_t GetStatusCode()` (`0=Ready, 1=Loading, 2=MissingToken, 3=AuthError, 4=NetworkError, 5=Paused`)
  - `static Red::CString GetErrorMessage()`
  - `static bool IsStationActive()`
  - `static void Skip()`
  - `static void ToggleLike()`
  - `static void Dislike()`
  - `static void SetWaveSettings(Red::CString mood, Red::CString diversity, Red::CString language)`
  - `static void SetStationActive(bool active)`

- [ ] **Step 1: Pin `RED4ext.SDK` and `RedLib` in `CMakeLists.txt` matching the Cyberpunk 2077 version detected in Task 1**

Add `FetchContent` entries for `RED4ext.SDK` and `psiberx/cp2077-red-lib` at the commit/tag compatible with the host Cyberpunk 2077 build; configure `YandexWave` as `SHARED` (`YandexWave.dll`), linking `yandex_wave_core`, `RED4ext.SDK`, and `RedLib`.

- [ ] **Step 2: Implement `src/plugin/YandexWaveBridge.{hpp,cpp}` and `src/plugin/main.cpp`**

- `YandexWaveBridge` inherits `Red::IScriptable` and registers static RTTI methods via `RTTI_DEFINE_CLASS(YandexWaveBridge, ...)`. Every method wraps its body in `try { ... } catch (...)` so no exception ever crosses into REDengine.
- `main.cpp` implements `Query` (plugin name `"YandexWave"`, version `0.1.0`, runtime `RED4EXT_RUNTIME_INDEPENDENT`), `Supports` (`RED4EXT_API_VERSION_LATEST`), and `Main`:
  - `EMainReason::Load`: resolves plugin directory from `GetModuleFileNameW`, initializes `Logger` (`YandexWave.log`), loads `config.json`, calls `Red::TypeInfoRegistrar::RegisterDiscovered()`, starts `AudioStreamServer` and `WaveController` (if token missing, keeps bridge alive returning `StatusCode::MissingToken` so UI shows the Russian prompt cleanly).
  - `EMainReason::Unload`: stops `WaveController`, stops `AudioStreamServer`, flushes `Logger`.

- [ ] **Step 3: Build `YandexWave.dll` and verify exports**

Run: `cmake -B build -S . -DYANDEX_WAVE_BUILD_PLUGIN=ON; cmake --build build --config Release --target YandexWave yandex_wave_tests; ctest --test-dir build -C Release --output-on-failure`
Then run `dumpbin /EXPORTS build\Release\YandexWave.dll` (or Python `pefile`/script check).
Expected: `YandexWave.dll` compiles cleanly with 0 errors, exports `Main`, `Query`, `Supports`, and all unit tests PASS.

- [ ] **Step 4: Commit**

```powershell
git add CMakeLists.txt src/plugin/YandexWaveBridge.hpp src/plugin/YandexWaveBridge.cpp src/plugin/main.cpp
git commit -m "feat: add RED4ext + RedLib native plugin entrypoint and YandexWaveBridge RTTI API"
```

---

### Task 7: Custom Station Icon `.archive` & RadioExt Station Metadata

**Files:**
- Create: `assets/icon/yandex_wave_icon.png` (512x512 transparent Cyberpunk-styled wave icon)
- Create: `tools/build_icon_archive.ps1`
- Create: `mod/bin/x64/plugins/cyber_engine_tweaks/mods/radioExt/radios/YandexWave/metadata.json`
- Produce artifact: `mod/archive/pc/mod/YandexWave.archive` (built via WolvenKit CLI)

**Interfaces:**
- Consumes: `streamPort` (`47321`) and `stationName` (`"Моя волна"`) from Task 1; `AudioStreamServer` endpoint `/stream.mp3` from Task 4.
- Produces:
  - RadioExt station `displayName: "Моя волна"`, `fm: 101.9`, `streamInfo: { streamURL: "http://127.0.0.1:47321/stream.mp3", isStream: true }`, `customIcon: { inkAtlasPath: "base\\yandex_wave\\icons\\yandex_wave_icon.inkatlas", inkAtlasPart: "yandex_wave_logo" }`.
  - Packed `YandexWave.archive` containing matching `.xbm` and `.inkatlas`.

- [ ] **Step 1: Generate the 512x512 transparent Cyberpunk-styled «Моя волна» icon PNG**

Create a crisp high-contrast neon/monochrome vector-style wave emblem (`assets/icon/yandex_wave_icon.png`, 512x512 RGBA with clean alpha channel so Cyberpunk's radio menu tinting looks native).

- [ ] **Step 2: Author `tools/build_icon_archive.ps1` and build `mod/archive/pc/mod/YandexWave.archive`**

Script invokes `WolvenKit.CLI` to convert `yandex_wave_icon.png` -> `.xbm`, generates `yandex_wave_icon.inkatlas` mapping part `yandex_wave_logo` to the full UV rect `(0,0)-(1,1)`, and packs into `mod/archive/pc/mod/YandexWave.archive`.

- [ ] **Step 3: Author RadioExt `metadata.json`**

Write `mod/bin/x64/plugins/cyber_engine_tweaks/mods/radioExt/radios/YandexWave/metadata.json` with exact values:
- `"displayName": "Моя волна"`
- `"fm": 101.9`
- `"volume": 1.0`
- `"customIcon": { "inkAtlasPath": "base\\yandex_wave\\icons\\yandex_wave_icon.inkatlas", "inkAtlasPart": "yandex_wave_logo" }`
- `"streamInfo": { "streamURL": "http://127.0.0.1:47321/stream.mp3", "isStream": true }`
- `"order": []`

- [ ] **Step 4: Validate JSON and `.archive` contents**

Run PowerShell JSON validation on `metadata.json` (confirming valid UTF-8, `127.0.0.1` URL, `isStream == true`) and `WolvenKit.CLI uncook/list` check on `YandexWave.archive` confirming `base\yandex_wave\icons\yandex_wave_icon.inkatlas` and `.xbm` exist inside the archive.
Expected: Valid JSON and both icon resources present in `YandexWave.archive`.

- [ ] **Step 5: Commit**

```powershell
git add assets/icon/yandex_wave_icon.png tools/build_icon_archive.ps1 mod/bin/x64/plugins/cyber_engine_tweaks/mods/radioExt/radios/YandexWave/metadata.json mod/archive/pc/mod/YandexWave.archive
git commit -m "feat: add custom Yandex Wave icon archive and RadioExt station metadata"
```

---

### Task 8: Headless CET RadioExt Adapter & Driving Hotkeys (`init.lua`)

**Files:**
- Create: `mod/bin/x64/plugins/cyber_engine_tweaks/mods/YandexWave/init.lua`
- Test: `tests/test_cet_adapter.py` (or Lua unit runner executing `init.lua` logic with mocked `GetMod`, `registerForEvent`, `registerHotkey`, and `YandexWaveBridge`)

**Interfaces:**
- Consumes: `YandexWaveBridge` RTTI methods (`SetStationActive`, `Skip`, `ToggleLike`, `Dislike`, `IsStationActive`) from Task 6; `GetMod("radioExt")` active station state.
- Produces:
  - Active-station sync loop (`onUpdate`, throttled to 0.25 s) checking both vehicle radio and Radioport state in `RadioExt` for station `"Моя волна"`, calling `YandexWaveBridge.SetStationActive(active)` only on transitions.
  - Customizable CET hotkeys: `yandex_wave_skip`, `yandex_wave_like`, `yandex_wave_dislike` (no-op unless `YandexWaveBridge.IsStationActive()` is `true`).

- [ ] **Step 1: Inspect installed `RadioExt` Lua API surface on the host PC**

Read `radioExt`'s `radioManager.lua` / `init.lua` to confirm the exact property/method names exposing whether `"Моя волна"` is currently playing in a vehicle or Pocket Radio (Radioport).

- [ ] **Step 2: Write failing behavioral test for the adapter logic**

Verify with mocked `GetMod("radioExt")` and `YandexWaveBridge`:
- Switching to `"Моя волна"` calls `SetStationActive(true)` once (not every tick).
- Exiting vehicle with Radioport off or switching to another station calls `SetStationActive(false)` once.
- Pressing `yandex_wave_skip` / `yandex_wave_like` / `yandex_wave_dislike` calls the matching `YandexWaveBridge` method ONLY when `IsStationActive() == true`.
- Missing `RadioExt` mod does not throw Lua errors.

- [ ] **Step 3: Implement `mod/bin/x64/plugins/cyber_engine_tweaks/mods/YandexWave/init.lua`**

Zero ImGui calls, zero file I/O; clean `pcall`-guarded bridge calls and 250 ms polling interval.

- [ ] **Step 4: Run adapter test and syntax check**

Run test script verifying all 4 scenarios PASS and zero Lua syntax errors.
Expected: PASS.

- [ ] **Step 5: Commit**

```powershell
git add mod/bin/x64/plugins/cyber_engine_tweaks/mods/YandexWave/init.lua tests/test_cet_adapter.py
git commit -m "feat: add headless CET RadioExt adapter and driving hotkeys"
```

---

### Task 9: Native Redscript + Codeware Radio Menu Panel & Track Change HUD Toast

**Files:**
- Create: `mod/r6/scripts/YandexWave/YandexWaveBridge.reds`
- Create: `mod/r6/scripts/YandexWave/YandexWaveRadioPanel.reds`
- Create: `mod/r6/scripts/YandexWave/YandexWaveHudToast.reds`

**Interfaces:**
- Consumes: `YandexWaveBridge` native RTTI methods from Task 6; `Codeware.UI.*`; Cyberpunk 2077 `VehicleRadioPopupGameController` (verified against host game's Redscript definitions from Task 1).
- Produces:
  - Docked native `inkWidget` panel inside `VehicleRadioPopupGameController` when `"Моя волна"` is highlighted.
  - Explicit two-mode lifecycle:
    - **List mode (default):** vanilla station list navigation, vanilla camera/driving untouched, confirming `"Моя волна"` selects station & closes popup normally; docked panel shows live track, artist, status, current settings, and hint `[Tab / →] Настроить волну`.
    - **Panel focus mode (entered via `Right` / `Tab` / `RB`):** applies slow-motion (`GameInstance.GetTimeSystem(game).SetTimeDilation(n"YandexWaveMenu", 0.15)`), shows mouse cursor + locks camera/combat input, supports BOTH mouse click/hover AND keyboard/gamepad directional navigation across:
      - Action row: `[ ♥ Лайк ]`, `[ ✕ Дизлайк ]`, `[ ⏭ Скип ]`
      - `Настроение`: `Всё`, `Бодрое`, `Весёлое`, `Спокойное`, `Грустное`
      - `Характер`: `Обычный`, `Любимое`, `Популярное`, `Незнакомое`
      - `Язык`: `Любой`, `Русский`, `Иностранный`
    - **Guaranteed cleanup (Review Focus #1):** exiting focus (`Left` / `Tab` / `Esc` / `B` / `LB`) AND `VehicleRadioPopupGameController.OnUninitialize()` unconditionally call `ExitPanelFocus()`, which unsets `n"YandexWaveMenu"` time dilation and hides cursor/restores input context even if the popup closes unexpectedly mid-combat or on cutscene/vehicle exit.
  - `YandexWaveHudToast`: native Cyberpunk HUD banner displayed for 4.5 s on track title/artist change (or brief 2 s action feedback on driving hotkey Like/Dislike/Skip) while `"Моя волна"` is active.

- [ ] **Step 1: Verify exact `VehicleRadioPopupGameController` & `TimeSystem` Redscript signatures on host game**

Inspect the installed Cyberpunk 2077 Redscript sources / `scc` cache for exact method signatures of `VehicleRadioPopupGameController` (`OnInitialize`, `OnUninitialize`, `OnAction`, station highlight callback) and `Codeware` cursor/popup helpers.

- [ ] **Step 2: Implement `YandexWaveBridge.reds`**

Declare `public native class YandexWaveBridge extends IScriptable` with exact static native method signatures matching Task 6, plus pure helper functions mapping API keys (`all`/`active`/`fun`/`calm`/`sad`, `default`/`favorite`/`popular`/`discover`, `any`/`russian`/`not-russian`) to Russian UI labels.

- [ ] **Step 3: Implement `YandexWaveRadioPanel.reds`**

- Build the docked right-side panel programmatically with `inkCanvas` / `inkVerticalPanel` / `inkHorizontalPanel` / `inkText` (`base\gameplay\gui\fonts\raj\raj.inkfontfamily`, native Cyrillic) and cyberpunk dark/red/cyan palette.
- Implement `EnterPanelFocus()` / `ExitPanelFocus()` with idempotent state tracking (`m_isPanelFocused`), slow-mo time dilation (`0.15`), cursor toggle, mouse `OnHoverOver`/`OnHoverOut`/`OnRelease` callbacks, and keyboard/gamepad focus grid navigation (`Up`/`Down`/`Left`/`Right` + `Confirm`).
- Wrap `OnUninitialize()` to ALWAYS call `ExitPanelFocus()` regardless of how the popup closed (Review Focus #1).
- Poll `YandexWaveBridge.GetStateRevision()` while the popup is open so track changes and optimistic button feedback update live.

- [ ] **Step 4: Implement `YandexWaveHudToast.reds`**

Attach a lightweight `inkHUDGameController` / `Codeware` HUD overlay widget showing `"МОЯ ВОЛНА"` + `"<Исполнитель> — <Трек>"` (and `"♥ Лайк"` / `"✕ Дизлайк"` / `"⏭ Скип"` on hotkeys) with smooth 4.5 s fade-in/out when `IsStationActive()` is `true`.

- [ ] **Step 5: Compile-check all `.reds` scripts with Cyberpunk's `scc` (redscript compiler)**

Run `scc.exe` dry-run/compile check against the host game's script directory and `Codeware` definitions.
Expected: 0 compilation errors, 0 unresolved symbols, 0 signature mismatches.

- [ ] **Step 6: Commit**

```powershell
git add mod/r6/scripts/YandexWave/YandexWaveBridge.reds mod/r6/scripts/YandexWave/YandexWaveRadioPanel.reds mod/r6/scripts/YandexWave/YandexWaveHudToast.reds
git commit -m "feat: add native Redscript/Codeware radio menu panel, slow-mo focus mode, and HUD toast"
```

---

### Task 10: One-Time OAuth Helper, Release Packaging & End-to-End Verification

**Files:**
- Create: `tools/get_yandex_token.py`
- Create: `tools/package_release.ps1`
- Create: `README.md`

**Interfaces:**
- Consumes: built `build/Release/YandexWave.dll`, `mod/` tree (`archive/`, `red4ext/`, `r6/`, `bin/`).
- Produces:
  - `dist/YandexWave-v0.1.0.zip` following the exact Nexus Mods / Vortex / MO2 directory layout (strictly excluding any personal `config.json`).
  - `tools/get_yandex_token.py` (standalone optional script that opens Yandex OAuth flow / guides token extraction and writes `config.json` once).
  - `README.md` (prerequisites, installation, 1-time token setup, controls, troubleshooting).

- [ ] **Step 1: Write `tools/get_yandex_token.py` and `README.md`**

- `tools/get_yandex_token.py` validates an entered/extracted token against `GET https://api.music.yandex.net/account/status` (confirming Plus subscription) and writes `red4ext/plugins/YandexWave/config.json` cleanly without printing the token back to stdout.
- `README.md` documents required mods (`RED4ext`, `redscript`, `Codeware`, `RadioExt`, `CET`), install paths, token setup, radio menu controls (list mode vs `Tab`/`→` panel focus with slow-mo & cursor), driving hotkeys, and log path (`red4ext/plugins/YandexWave/YandexWave.log`).

- [ ] **Step 2: Write and run `tools/package_release.ps1`**

Copies `build/Release/YandexWave.dll` and the `mod/` tree into `dist/staging/`, verifies `config.json` is NOT present in `dist/staging/`, verifies all 5 required deliverable files exist (`YandexWave.archive`, `YandexWave.dll`, `config.example.json`, `*.reds`, `init.lua`, `metadata.json`), and creates `dist/YandexWave-v0.1.0.zip`.

Run: `powershell -ExecutionPolicy Bypass -File tools/package_release.ps1`
Expected: Zip created cleanly; verification assertions print PASS and confirm zero secret files packaged.

- [ ] **Step 3: Run full automated test suite + live Cyberpunk 2077 end-to-end verification checklist**

1. Automated: `ctest --test-dir build -C Release --output-on-failure` -> 100% PASS.
2. Live in-game smoke test on author's PC:
   - Install staged mod into Cyberpunk 2077 + configure real `config.json` token.
   - Verify `YandexWave.log` shows clean load & no raw token.
   - Open vehicle radio menu (`Z`): verify `"Моя волна"` appears with custom icon at `101.9 FM`, normal scrolling does NOT capture mouse/slow down game, confirming switches station and audio plays through car speakers and ducks in dialogue.
   - Open Radioport on foot: verify `"Моя волна"` plays on foot, pauses when Radioport turned off or switched to another station, and resumes on return.
   - Enter panel focus (`Tab` / `→`): verify slow-mo activates, cursor appears, Cyrillic track/artist renders cleanly, mouse clicks AND keyboard/gamepad navigation work on Like / Dislike / Skip / Mood / Diversity / Language, and exiting via `Esc` or sudden combat/exit cleanly restores normal time speed and hides cursor.
   - Test driving hotkeys (Skip / Like / Dislike) and track-change HUD toast.
   - Exit Cyberpunk 2077: verify process exits cleanly with zero hang.

- [ ] **Step 4: Commit**

```powershell
git add tools/get_yandex_token.py tools/package_release.ps1 README.md
git commit -m "chore: add OAuth setup helper, release packaging script, and README"
```
