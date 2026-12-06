#pragma once

#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>

namespace yw {

class Logger {
public:
    Logger() = default;
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    static Logger& Instance();

    void Init(const std::filesystem::path& path);
    void SetSecretToScrub(std::string secret);
    void Info(std::string_view msg);
    void Warn(std::string_view msg);
    void Error(std::string_view msg);
    void Flush();
    void Close();

private:
    void WriteLine(std::string_view level, std::string_view msg);

    std::mutex mutex_;
    std::ofstream stream_;
    std::string secret_;
};

} // namespace yw
