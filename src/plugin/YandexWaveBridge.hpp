#pragma once

#include <RedLib.hpp>

#include <cstdint>
#include <filesystem>

namespace yw {
class WaveController;
} // namespace yw

class YandexWaveBridge : public Red::IScriptable {
public:
    static void AttachController(
        yw::WaveController* controller,
        std::filesystem::path configPath = {}) noexcept;
    static void DetachController() noexcept;

    static uint64_t GetStateRevision();
    static Red::CString GetTrackTitle();
    static Red::CString GetTrackArtist();
    static bool IsLiked();
    static bool IsDisliked();
    static Red::CString GetMoodEnergy();
    static Red::CString GetDiversity();
    static Red::CString GetLanguage();
    static int32_t GetStatusCode();
    static Red::CString GetErrorMessage();
    static bool IsStationActive();

    static bool HasToken();
    static Red::CString GetMaskedToken();
    static Red::CString GetTokenActionMessage();
    static bool IsUserPaused();
    static int32_t GetTrackElapsedSeconds();
    static int32_t GetTrackDurationSeconds();
    static int32_t GetQueueCount();
    static Red::CString GetQueueTrackTitle(int32_t index);
    static Red::CString GetQueueTrackArtist(int32_t index);
    static int32_t GetQueueTrackDurationSeconds(int32_t index);

    static void Skip();
    static void PlayQueuedTrack(int32_t index);
    static void ToggleLike();
    static void Dislike();
    static void SetWaveSettings(Red::CString mood, Red::CString diversity, Red::CString language);
    static void SetStationActive(bool active);
    static void ToggleUserPause();
    static void Reconnect();
    static void OpenTokenBrowser();
    static bool PasteTokenFromClipboard();

    RTTI_IMPL_TYPEINFO(YandexWaveBridge);
    RTTI_IMPL_ALLOCATOR();
};
