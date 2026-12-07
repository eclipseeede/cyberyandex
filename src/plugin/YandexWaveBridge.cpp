#include "plugin/YandexWaveBridge.hpp"

#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/Types.hpp"
#include "core/WaveController.hpp"

#include <Windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace {

constexpr wchar_t kYandexOAuthUrlW[] =
    L"https://oauth.yandex.ru/authorize?response_type=token&client_id=23cabbbdc6cd418abb4b39c32c41195d";

std::shared_mutex g_bridgeMutex;
yw::WaveController* g_controller = nullptr;
std::filesystem::path g_configPath;
std::mutex g_tokenMsgMutex;
std::string g_tokenActionMessage;

void SetTokenActionMessage(std::string msg) {
    std::lock_guard<std::mutex> lock(g_tokenMsgMutex);
    g_tokenActionMessage = std::move(msg);
}

std::string ReadClipboardUtf8() {
    if (!OpenClipboard(nullptr)) {
        return {};
    }
    struct ClipboardGuard {
        ~ClipboardGuard() { CloseClipboard(); }
    } guard;

    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data == nullptr) {
        return {};
    }
    const auto* widePtr = static_cast<const wchar_t*>(GlobalLock(data));
    if (widePtr == nullptr) {
        return {};
    }
    struct LockGuard {
        HANDLE h;
        ~LockGuard() { GlobalUnlock(h); }
    } lockGuard{data};

    const size_t wideLen = wcsnlen(widePtr, 8192);
    if (wideLen == 0) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, widePtr, static_cast<int>(wideLen), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, widePtr, static_cast<int>(wideLen), utf8.data(), needed, nullptr, nullptr);
    return utf8;
}

template <typename Fn>
void WithController(Fn&& fn) {
    std::shared_lock<std::shared_mutex> lock(g_bridgeMutex);
    if (g_controller != nullptr) {
        fn(*g_controller);
    }
}

yw::StateSnapshot GetSnapshotOrDefault() {
    yw::StateSnapshot snapshot;
    WithController([&snapshot](const yw::WaveController& controller) {
        snapshot = controller.GetSnapshot();
    });
    return snapshot;
}

Red::CString ToRedString(std::string_view value) {
    if (value.empty()) {
        return Red::CString{};
    }
    const size_t clampedLen = std::min<size_t>(
        value.size(),
        static_cast<size_t>(std::numeric_limits<uint32_t>::max()));
    return Red::CString(value.data(), static_cast<uint32_t>(clampedLen));
}

std::string ToStdString(const Red::CString& value) {
    const char* ptr = value.c_str();
    const uint32_t len = value.Length();
    if (ptr == nullptr || len == 0) {
        return {};
    }
    return std::string(ptr, len);
}

} // namespace

uint64_t YandexWaveBridge::GetStateRevision() {
    try {
        return GetSnapshotOrDefault().revision;
    } catch (...) {
        return 0;
    }
}

Red::CString YandexWaveBridge::GetTrackTitle() {
    try {
        return ToRedString(GetSnapshotOrDefault().track.title);
    } catch (...) {
        return Red::CString{};
    }
}

Red::CString YandexWaveBridge::GetTrackArtist() {
    try {
        return ToRedString(GetSnapshotOrDefault().track.artist);
    } catch (...) {
        return Red::CString{};
    }
}

bool YandexWaveBridge::IsLiked() {
    try {
        return GetSnapshotOrDefault().track.liked;
    } catch (...) {
        return false;
    }
}

bool YandexWaveBridge::IsDisliked() {
    try {
        return GetSnapshotOrDefault().track.disliked;
    } catch (...) {
        return false;
    }
}

Red::CString YandexWaveBridge::GetMoodEnergy() {
    try {
        return ToRedString(GetSnapshotOrDefault().settings.moodEnergy);
    } catch (...) {
        return Red::CString{};
    }
}

Red::CString YandexWaveBridge::GetDiversity() {
    try {
        return ToRedString(GetSnapshotOrDefault().settings.diversity);
    } catch (...) {
        return Red::CString{};
    }
}

Red::CString YandexWaveBridge::GetLanguage() {
    try {
        return ToRedString(GetSnapshotOrDefault().settings.language);
    } catch (...) {
        return Red::CString{};
    }
}

int32_t YandexWaveBridge::GetStatusCode() {
    try {
        return static_cast<int32_t>(GetSnapshotOrDefault().status);
    } catch (...) {
        return static_cast<int32_t>(yw::StatusCode::Loading);
    }
}

Red::CString YandexWaveBridge::GetErrorMessage() {
    try {
        return ToRedString(GetSnapshotOrDefault().errorMessage);
    } catch (...) {
        return Red::CString{};
    }
}

bool YandexWaveBridge::IsStationActive() {
    try {
        return GetSnapshotOrDefault().stationActive;
    } catch (...) {
        return false;
    }
}

bool YandexWaveBridge::HasToken() {
    try {
        bool result = false;
        WithController([&result](const yw::WaveController& controller) {
            result = controller.HasToken();
        });
        return result;
    } catch (...) {
        return false;
    }
}

Red::CString YandexWaveBridge::GetMaskedToken() {
    try {
        std::string masked;
        WithController([&masked](const yw::WaveController& controller) {
            masked = controller.GetMaskedToken();
        });
        return ToRedString(masked);
    } catch (...) {
        return Red::CString{};
    }
}

Red::CString YandexWaveBridge::GetTokenActionMessage() {
    try {
        std::lock_guard<std::mutex> lock(g_tokenMsgMutex);
        return ToRedString(g_tokenActionMessage);
    } catch (...) {
        return Red::CString{};
    }
}

bool YandexWaveBridge::IsUserPaused() {
    try {
        bool paused = false;
        WithController([&paused](const yw::WaveController& controller) {
            paused = controller.IsUserPaused();
        });
        return paused;
    } catch (...) {
        return false;
    }
}

int32_t YandexWaveBridge::GetTrackElapsedSeconds() {
    try {
        double sec = 0.0;
        WithController([&sec](const yw::WaveController& controller) {
            sec = controller.GetTrackElapsedSeconds();
        });
        if (!std::isfinite(sec) || sec < 0.0) {
            return 0;
        }
        return static_cast<int32_t>(std::min<double>(sec, 86400.0));
    } catch (...) {
        return 0;
    }
}

int32_t YandexWaveBridge::GetTrackDurationSeconds() {
    try {
        const uint32_t ms = GetSnapshotOrDefault().track.durationMs;
        return static_cast<int32_t>(ms / 1000u);
    } catch (...) {
        return 0;
    }
}

int32_t YandexWaveBridge::GetQueueCount() {
    try {
        return static_cast<int32_t>(GetSnapshotOrDefault().upcomingTracks.size());
    } catch (...) {
        return 0;
    }
}

Red::CString YandexWaveBridge::GetQueueTrackTitle(int32_t index) {
    try {
        if (index < 0) {
            return Red::CString{};
        }
        const auto snap = GetSnapshotOrDefault();
        const size_t idx = static_cast<size_t>(index);
        if (idx >= snap.upcomingTracks.size()) {
            return Red::CString{};
        }
        return ToRedString(snap.upcomingTracks[idx].title);
    } catch (...) {
        return Red::CString{};
    }
}

Red::CString YandexWaveBridge::GetQueueTrackArtist(int32_t index) {
    try {
        if (index < 0) {
            return Red::CString{};
        }
        const auto snap = GetSnapshotOrDefault();
        const size_t idx = static_cast<size_t>(index);
        if (idx >= snap.upcomingTracks.size()) {
            return Red::CString{};
        }
        return ToRedString(snap.upcomingTracks[idx].artist);
    } catch (...) {
        return Red::CString{};
    }
}

int32_t YandexWaveBridge::GetQueueTrackDurationSeconds(int32_t index) {
    try {
        if (index < 0) {
            return 0;
        }
        const auto snap = GetSnapshotOrDefault();
        const size_t idx = static_cast<size_t>(index);
        if (idx >= snap.upcomingTracks.size()) {
            return 0;
        }
        return static_cast<int32_t>(snap.upcomingTracks[idx].durationMs / 1000u);
    } catch (...) {
        return 0;
    }
}

bool YandexWaveBridge::CanGoPrevious() {
    try {
        return GetSnapshotOrDefault().canGoPrevious;
    } catch (...) {
        return false;
    }
}

int32_t YandexWaveBridge::GetBitrateKbps() {
    try {
        return static_cast<int32_t>(GetSnapshotOrDefault().preferredBitrateKbps);
    } catch (...) {
        return 192;
    }
}

bool YandexWaveBridge::GetCombatRadioSaved() {
    try {
        bool saved = false;
        WithController([&saved](const yw::WaveController& controller) {
            saved = controller.GetCombatRadioSaved();
        });
        return saved;
    } catch (...) {
        return false;
    }
}

Red::CString YandexWaveBridge::GetSourceType() {
    try {
        return ToRedString(GetSnapshotOrDefault().sourceType);
    } catch (...) {
        return ToRedString("wave");
    }
}

Red::CString YandexWaveBridge::GetActiveSourceLabel() {
    try {
        const auto snap = GetSnapshotOrDefault();
        if (snap.sourceType == "likes") {
            return ToRedString("Мне нравится");
        }
        if (snap.sourceType == "playlist") {
            if (!snap.playlistTitle.empty()) {
                return ToRedString("Плейлист: " + snap.playlistTitle);
            }
            return ToRedString("Плейлист");
        }
        return ToRedString("Моя волна");
    } catch (...) {
        return ToRedString("Моя волна");
    }
}

int32_t YandexWaveBridge::GetPlaylistCount() {
    try {
        return static_cast<int32_t>(GetSnapshotOrDefault().playlists.size());
    } catch (...) {
        return 0;
    }
}

Red::CString YandexWaveBridge::GetPlaylistTitle(int32_t index) {
    try {
        if (index < 0) {
            return Red::CString{};
        }
        const auto snap = GetSnapshotOrDefault();
        const size_t idx = static_cast<size_t>(index);
        if (idx >= snap.playlists.size()) {
            return Red::CString{};
        }
        return ToRedString(snap.playlists[idx].title);
    } catch (...) {
        return Red::CString{};
    }
}

int32_t YandexWaveBridge::GetPlaylistTrackCount(int32_t index) {
    try {
        if (index < 0) {
            return 0;
        }
        const auto snap = GetSnapshotOrDefault();
        const size_t idx = static_cast<size_t>(index);
        if (idx >= snap.playlists.size()) {
            return 0;
        }
        return snap.playlists[idx].trackCount;
    } catch (...) {
        return 0;
    }
}

void YandexWaveBridge::Skip() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.RequestSkip();
        });
    } catch (...) {
    }
}

void YandexWaveBridge::Previous() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.RequestPrevious();
        });
    } catch (...) {
    }
}

void YandexWaveBridge::PlayQueuedTrack(int32_t index) {
    try {
        WithController([index](yw::WaveController& controller) {
            controller.RequestPlayQueuedTrack(index);
        });
    } catch (...) {
    }
}

void YandexWaveBridge::ToggleLike() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.RequestToggleLike();
        });
    } catch (...) {
    }
}

void YandexWaveBridge::Dislike() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.RequestDislike();
        });
    } catch (...) {
    }
}

void YandexWaveBridge::SetWaveSettings(
    Red::CString mood,
    Red::CString diversity,
    Red::CString language) {
    try {
        yw::WaveSettings settings;
        settings.moodEnergy = ToStdString(mood);
        settings.diversity = ToStdString(diversity);
        settings.language = ToStdString(language);

        WithController([&settings](yw::WaveController& controller) {
            controller.RequestSetWaveSettings(settings);
        });
    } catch (...) {
    }
}

void YandexWaveBridge::SetStationActive(bool active) {
    try {
        WithController([active](yw::WaveController& controller) {
            controller.SetStationActive(active);
        });
    } catch (...) {
    }
}

void YandexWaveBridge::ToggleUserPause() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.ToggleUserPause();
        });
    } catch (...) {
    }
}

void YandexWaveBridge::ToggleBitrate() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.ToggleBitrate();
        });
    } catch (...) {
    }
}

void YandexWaveBridge::SetCombatRadioSaved(bool enabled) {
    try {
        WithController([enabled](yw::WaveController& controller) {
            controller.SetCombatRadioSaved(enabled);
        });
    } catch (...) {
    }
}

void YandexWaveBridge::SetSourceWave() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.RequestSetSource("wave");
        });
    } catch (...) {
    }
}

void YandexWaveBridge::SetSourceLikes() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.RequestSetSource("likes");
        });
    } catch (...) {
    }
}

void YandexWaveBridge::SelectPlaylist(int32_t index) {
    try {
        WithController([index](yw::WaveController& controller) {
            controller.RequestSelectPlaylistByIndex(index);
        });
    } catch (...) {
    }
}

void YandexWaveBridge::Reconnect() {
    try {
        SetTokenActionMessage("Переподключаюсь к Яндекс Музыке...");
        WithController([](yw::WaveController& controller) {
            controller.RequestReconnect();
        });
    } catch (...) {
    }
}

void YandexWaveBridge::OpenTokenBrowser() {
    try {
        const HINSTANCE res = ShellExecuteW(
            nullptr, L"open", kYandexOAuthUrlW, nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) > 32) {
            SetTokenActionMessage("Открыт браузер — скопируй URL после входа и нажми «Вставить»");
        } else {
            SetTokenActionMessage("Не удалось открыть браузер");
        }
    } catch (...) {
        SetTokenActionMessage("Ошибка открытия браузера");
    }
}

bool YandexWaveBridge::PasteTokenFromClipboard() {
    try {
        const std::string raw = ReadClipboardUtf8();
        const std::string token = yw::ExtractOAuthToken(raw);
        if (token.empty()) {
            SetTokenActionMessage("В буфере нет токена (скопируй URL после входа в Яндекс)");
            return false;
        }

        std::filesystem::path cfgPath;
        {
            std::shared_lock<std::shared_mutex> lock(g_bridgeMutex);
            cfgPath = g_configPath;
        }
        if (cfgPath.empty()) {
            SetTokenActionMessage("Путь к config.json не инициализирован");
            return false;
        }

        std::string saveErr;
        if (!yw::SaveOAuthTokenToFile(cfgPath, token, saveErr)) {
            SetTokenActionMessage(saveErr.empty() ? "Ошибка сохранения config.json" : saveErr);
            return false;
        }

        yw::Logger::Instance().SetSecretToScrub(token);
        yw::Logger::Instance().Info("OAuth token updated via in-game settings panel");
        WithController([&token](yw::WaveController& controller) {
            controller.UpdateToken(token);
        });
        SetTokenActionMessage("Токен сохранён (" + yw::MaskOAuthToken(token) + "), подключаюсь...");
        return true;
    } catch (...) {
        SetTokenActionMessage("Ошибка при чтении буфера обмена");
        return false;
    }
}

RTTI_DEFINE_CLASS(YandexWaveBridge, {
    RTTI_METHOD(GetStateRevision);
    RTTI_METHOD(GetTrackTitle);
    RTTI_METHOD(GetTrackArtist);
    RTTI_METHOD(IsLiked);
    RTTI_METHOD(IsDisliked);
    RTTI_METHOD(GetMoodEnergy);
    RTTI_METHOD(GetDiversity);
    RTTI_METHOD(GetLanguage);
    RTTI_METHOD(GetStatusCode);
    RTTI_METHOD(GetErrorMessage);
    RTTI_METHOD(IsStationActive);
    RTTI_METHOD(HasToken);
    RTTI_METHOD(GetMaskedToken);
    RTTI_METHOD(GetTokenActionMessage);
    RTTI_METHOD(IsUserPaused);
    RTTI_METHOD(GetTrackElapsedSeconds);
    RTTI_METHOD(GetTrackDurationSeconds);
    RTTI_METHOD(GetQueueCount);
    RTTI_METHOD(GetQueueTrackTitle);
    RTTI_METHOD(GetQueueTrackArtist);
    RTTI_METHOD(GetQueueTrackDurationSeconds);
    RTTI_METHOD(CanGoPrevious);
    RTTI_METHOD(GetBitrateKbps);
    RTTI_METHOD(GetCombatRadioSaved);
    RTTI_METHOD(GetSourceType);
    RTTI_METHOD(GetActiveSourceLabel);
    RTTI_METHOD(GetPlaylistCount);
    RTTI_METHOD(GetPlaylistTitle);
    RTTI_METHOD(GetPlaylistTrackCount);
    RTTI_METHOD(Skip);
    RTTI_METHOD(Previous);
    RTTI_METHOD(PlayQueuedTrack);
    RTTI_METHOD(ToggleLike);
    RTTI_METHOD(Dislike);
    RTTI_METHOD(SetWaveSettings);
    RTTI_METHOD(SetStationActive);
    RTTI_METHOD(ToggleUserPause);
    RTTI_METHOD(ToggleBitrate);
    RTTI_METHOD(SetCombatRadioSaved);
    RTTI_METHOD(SetSourceWave);
    RTTI_METHOD(SetSourceLikes);
    RTTI_METHOD(SelectPlaylist);
    RTTI_METHOD(Reconnect);
    RTTI_METHOD(OpenTokenBrowser);
    RTTI_METHOD(PasteTokenFromClipboard);
});

void YandexWaveBridge::AttachController(
    yw::WaveController* controller,
    std::filesystem::path configPath) noexcept {
    // Anchor RedLib's static registrar so Release /OPT:REF cannot discard it.
    [[maybe_unused]] const volatile void* registrarAnchor =
        &Red::ClassDefinition<YandexWaveBridge>::s_registrar;

    std::unique_lock<std::shared_mutex> lock(g_bridgeMutex);
    g_controller = controller;
    g_configPath = std::move(configPath);
    SetTokenActionMessage({});
}

void YandexWaveBridge::DetachController() noexcept {
    std::unique_lock<std::shared_mutex> lock(g_bridgeMutex);
    g_controller = nullptr;
    g_configPath.clear();
}
