#include "core/AudioStreamServer.hpp"
#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/WaveController.hpp"
#include "core/YandexMusicClient.hpp"
#include "plugin/YandexWaveBridge.hpp"

#include <RED4ext/RED4ext.hpp>
#include <RedLib.hpp>

#include <Windows.h>

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace {

struct PluginRuntime {
    std::mutex mutex;
    bool loaded{false};
    std::unique_ptr<yw::AudioStreamServer> streamServer;
    std::unique_ptr<yw::WaveController> waveController;
};

PluginRuntime& GetPluginRuntime() {
    static PluginRuntime runtime;
    return runtime;
}

std::filesystem::path ResolvePluginDirectory(RED4ext::v1::PluginHandle handle) {
    HMODULE moduleHandle = handle;
    if (moduleHandle == nullptr) {
        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&ResolvePluginDirectory),
                &moduleHandle)) {
            moduleHandle = nullptr;
        }
    }
    if (moduleHandle == nullptr) {
        return std::filesystem::current_path();
    }

    std::wstring buffer(MAX_PATH, L'\0');
    while (true) {
        const DWORD len = GetModuleFileNameW(
            moduleHandle,
            buffer.data(),
            static_cast<DWORD>(buffer.size()));
        if (len == 0) {
            return std::filesystem::current_path();
        }
        if (len < buffer.size()) {
            buffer.resize(len);
            return std::filesystem::path(buffer).parent_path();
        }
        if (buffer.size() >= 32768) {
            buffer.resize(len);
            return std::filesystem::path(buffer).parent_path();
        }
        buffer.resize(buffer.size() * 2, L'\0');
    }
}

} // namespace

RED4EXT_C_EXPORT void RED4EXT_CALL Query(RED4ext::v1::PluginInfo* aInfo) {
    if (aInfo == nullptr) {
        return;
    }

    aInfo->name = L"YandexWave";
    aInfo->author = L"Vadim";
    aInfo->version = RED4EXT_V1_SEMVER(1, 1, 0);
    aInfo->runtime = RED4EXT_V1_RUNTIME_VERSION_INDEPENDENT;
    aInfo->sdk = RED4EXT_V1_SDK_VERSION_CURRENT;
}

RED4EXT_C_EXPORT uint32_t RED4EXT_CALL Supports() {
    return RED4EXT_API_VERSION_1;
}

RED4EXT_C_EXPORT bool RED4EXT_CALL Main(
    RED4ext::v1::PluginHandle aHandle,
    RED4ext::v1::EMainReason aReason,
    const RED4ext::v1::Sdk* aSdk) {
    RED4EXT_UNUSED_PARAMETER(aSdk);

    try {
        PluginRuntime& runtime = GetPluginRuntime();

        switch (aReason) {
        case RED4ext::v1::EMainReason::Load: {
            std::lock_guard<std::mutex> lock(runtime.mutex);
            if (runtime.loaded) {
                return true;
            }

            Red::TypeInfoRegistrar::RegisterDiscovered();

            const std::filesystem::path pluginDir = ResolvePluginDirectory(aHandle);
            yw::Logger& logger = yw::Logger::Instance();
            logger.Init(pluginDir / L"YandexWave.log");
            logger.Info("YandexWave plugin loading");

            const yw::ConfigLoadResult configResult =
                yw::LoadConfigFromFile(pluginDir / L"config.json");
            if (!configResult.config.oauthToken.empty()) {
                logger.SetSecretToScrub(configResult.config.oauthToken);
            }
            if (!configResult.ok) {
                logger.Warn("Config load warning: " + configResult.errorMessage);
            }

            auto streamServer = std::make_unique<yw::AudioStreamServer>(&logger);
            if (!streamServer->Start(configResult.config.streamPort)) {
                logger.Error(
                    "AudioStreamServer failed to bind port " +
                    std::to_string(configResult.config.streamPort));
            }

            auto client = std::make_unique<yw::YandexMusicClient>(
                configResult.config.oauthToken,
                nullptr,
                &logger);
            auto waveController = std::make_unique<yw::WaveController>(
                configResult.config,
                std::move(client),
                *streamServer,
                &logger);
            waveController->SetConfigPath(pluginDir / L"config.json");
            waveController->Start();

            YandexWaveBridge::AttachController(waveController.get(), pluginDir / L"config.json");
            runtime.streamServer = std::move(streamServer);
            runtime.waveController = std::move(waveController);
            runtime.loaded = true;
            logger.Info("YandexWave plugin loaded");
            return true;
        }

        case RED4ext::v1::EMainReason::Unload: {
            std::lock_guard<std::mutex> lock(runtime.mutex);
            YandexWaveBridge::DetachController();

            if (runtime.waveController) {
                runtime.waveController->Stop();
                runtime.waveController.reset();
            }
            if (runtime.streamServer) {
                runtime.streamServer->Stop();
                runtime.streamServer.reset();
            }

            if (runtime.loaded) {
                yw::Logger::Instance().Info("YandexWave plugin unloaded");
            }
            yw::Logger::Instance().Flush();
            yw::Logger::Instance().Close();
            runtime.loaded = false;
            return true;
        }

        default:
            return true;
        }
    } catch (...) {
        try {
            YandexWaveBridge::DetachController();
            yw::Logger::Instance().Error("Unhandled exception in YandexWave Main");
            yw::Logger::Instance().Flush();
            yw::Logger::Instance().Close();
        } catch (...) {
        }
        return false;
    }
}
