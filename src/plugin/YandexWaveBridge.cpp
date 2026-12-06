#include "plugin/YandexWaveBridge.hpp"

#include "core/Types.hpp"
#include "core/WaveController.hpp"

#include <algorithm>
#include <limits>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace {

std::shared_mutex g_bridgeMutex;
yw::WaveController* g_controller = nullptr;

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

void YandexWaveBridge::Skip() {
    try {
        WithController([](yw::WaveController& controller) {
            controller.RequestSkip();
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
    RTTI_METHOD(Skip);
    RTTI_METHOD(ToggleLike);
    RTTI_METHOD(Dislike);
    RTTI_METHOD(SetWaveSettings);
    RTTI_METHOD(SetStationActive);
});

void YandexWaveBridge::AttachController(yw::WaveController* controller) noexcept {
    // Anchor RedLib's static registrar so Release /OPT:REF cannot discard it.
    [[maybe_unused]] const volatile void* registrarAnchor =
        &Red::ClassDefinition<YandexWaveBridge>::s_registrar;

    std::unique_lock<std::shared_mutex> lock(g_bridgeMutex);
    g_controller = controller;
}

void YandexWaveBridge::DetachController() noexcept {
    std::unique_lock<std::shared_mutex> lock(g_bridgeMutex);
    g_controller = nullptr;
}
