#include "core/Logger.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace yw {
namespace {

std::string FormatTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()) %
                    1000;
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);

    std::tm localTm{};
#if defined(_WIN32)
    if (localtime_s(&localTm, &nowTime) != 0) {
        return "1970-01-01 00:00:00.000";
    }
#else
    if (localtime_r(&nowTime, &localTm) == nullptr) {
        return "1970-01-01 00:00:00.000";
    }
#endif

    char buf[32]{};
    const int written = std::snprintf(
        buf,
        sizeof(buf),
        "%04d-%02d-%02d %02d:%02d:%02d.%03lld",
        localTm.tm_year + 1900,
        localTm.tm_mon + 1,
        localTm.tm_mday,
        localTm.tm_hour,
        localTm.tm_min,
        localTm.tm_sec,
        static_cast<long long>(ms.count()));
    if (written <= 0) {
        return "1970-01-01 00:00:00.000";
    }

    const size_t len = std::min<size_t>(static_cast<size_t>(written), sizeof(buf) - 1);
    return std::string(buf, len);
}

std::string ScrubSecret(std::string_view msg, const std::string& secret) {
    std::string out(msg);
    if (secret.empty()) {
        return out;
    }

    constexpr std::string_view kRedacted = "[REDACTED]";
    size_t pos = 0;
    while ((pos = out.find(secret, pos)) != std::string::npos) {
        out.replace(pos, secret.size(), kRedacted);
        pos += kRedacted.size();
    }
    return out;
}

} // namespace

Logger::~Logger() {
    Close();
}

Logger& Logger::Instance() {
    static Logger instance;
    return instance;
}

void Logger::Init(const std::filesystem::path& path) {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stream_.is_open()) {
            stream_.flush();
            stream_.close();
        }

        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }

        stream_.open(path, std::ios::out | std::ios::trunc | std::ios::binary);
    } catch (...) {
    }
}

void Logger::SetSecretToScrub(std::string secret) {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        secret_ = std::move(secret);
    } catch (...) {
    }
}

void Logger::Info(std::string_view msg) {
    WriteLine("INFO", msg);
}

void Logger::Warn(std::string_view msg) {
    WriteLine("WARN", msg);
}

void Logger::Error(std::string_view msg) {
    WriteLine("ERROR", msg);
}

void Logger::Flush() {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stream_.is_open()) {
            stream_.flush();
        }
    } catch (...) {
    }
}

void Logger::Close() {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stream_.is_open()) {
            stream_.flush();
            stream_.close();
        }
    } catch (...) {
    }
}

void Logger::WriteLine(std::string_view level, std::string_view msg) {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!stream_.is_open()) {
            return;
        }

        const std::string timestamp = FormatTimestamp();
        const std::string scrubbed = ScrubSecret(msg, secret_);
        stream_ << '[' << timestamp << "] [" << level << "] " << scrubbed << '\n';
        stream_.flush();
    } catch (...) {
    }
}

} // namespace yw
