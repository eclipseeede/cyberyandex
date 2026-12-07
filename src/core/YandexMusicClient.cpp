#include "core/YandexMusicClient.hpp"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yw {
namespace {

constexpr std::string_view kApiBaseUrl = "https://api.music.yandex.net";
constexpr std::wstring_view kApiHostW = L"api.music.yandex.net";
constexpr std::string_view kDeviceHeader =
    "Os=Windows; OsVersion=10.0; Manufacturer=Unknown; Model=Unknown; "
    "ClientName=YaMusicDesktop; ClientVersion=5.0.0";
constexpr std::string_view kClientHeader = "YandexMusicAndroid/24023621";
constexpr std::string_view kAcceptJsonHeader = "application/json;charset=utf-8";

constexpr std::string_view kErrAuthInvalid = "Токен недействителен или истёк";
constexpr std::string_view kErrNoPlus = "Для «Моей волны» требуется подписка Яндекс Плюс";
constexpr std::string_view kErrNetwork = "Нет связи с Яндекс Музыкой";

constexpr uint32_t kDefaultTimeoutMs = 8000;
constexpr DWORD kCancelPollIntervalMs = 25;
constexpr DWORD kHandleCloseWaitMs = 5000;
constexpr size_t kReadChunkBytes = 64 * 1024;
constexpr size_t kMaxResponseBytes = 128u * 1024u * 1024u;

struct WinHttpHandle {
    HINTERNET handle{nullptr};

    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET h) : handle(h) {}
    ~WinHttpHandle() { Reset(); }

    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;

    void Reset(HINTERNET next = nullptr) {
        if (handle != nullptr) {
            WinHttpCloseHandle(handle);
        }
        handle = next;
    }
};

struct AsyncRequestState {
    HANDLE completionEvent{nullptr};
    HANDLE closedEvent{nullptr};
    std::mutex mtx;
    DWORD completedStatus{0};
    DWORD bytesAvailable{0};
    DWORD bytesRead{0};
    DWORD asyncError{0};
    bool hasError{false};
    std::string requestBody;
    std::vector<uint8_t> readBuffer;
    std::shared_ptr<AsyncRequestState> selfKeepAlive;

    AsyncRequestState() {
        completionEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        closedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    ~AsyncRequestState() {
        if (completionEvent != nullptr) {
            CloseHandle(completionEvent);
        }
        if (closedEvent != nullptr) {
            CloseHandle(closedEvent);
        }
    }

    AsyncRequestState(const AsyncRequestState&) = delete;
    AsyncRequestState& operator=(const AsyncRequestState&) = delete;

    void PrepareNextWait() {
        {
            std::lock_guard<std::mutex> lock(mtx);
            completedStatus = 0;
            bytesAvailable = 0;
            bytesRead = 0;
            asyncError = 0;
            hasError = false;
        }
        if (completionEvent != nullptr) {
            ResetEvent(completionEvent);
        }
    }
};

struct AsyncRequestGuard {
    HINTERNET handle{nullptr};
    std::shared_ptr<AsyncRequestState> state;
    bool callbackInstalled{false};

    ~AsyncRequestGuard() {
        if (handle != nullptr) {
            WinHttpCloseHandle(handle);
            handle = nullptr;
            if (callbackInstalled && state && state->closedEvent != nullptr) {
                WaitForSingleObject(state->closedEvent, kHandleCloseWaitMs);
            }
        }
    }

    AsyncRequestGuard() = default;
    AsyncRequestGuard(const AsyncRequestGuard&) = delete;
    AsyncRequestGuard& operator=(const AsyncRequestGuard&) = delete;
};

void CALLBACK AsyncStatusCallback(
    HINTERNET /*hInternet*/,
    DWORD_PTR dwContext,
    DWORD dwInternetStatus,
    LPVOID lpvStatusInformation,
    DWORD dwStatusInformationLength) {
    if (dwContext == 0) {
        return;
    }

    auto* state = reinterpret_cast<AsyncRequestState*>(dwContext);

    if (dwInternetStatus == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        std::shared_ptr<AsyncRequestState> keepAlive;
        {
            std::lock_guard<std::mutex> lock(state->mtx);
            keepAlive = std::move(state->selfKeepAlive);
        }
        if (state->closedEvent != nullptr) {
            SetEvent(state->closedEvent);
        }
        return;
    }

    bool signalCompletion = false;
    {
        std::lock_guard<std::mutex> lock(state->mtx);
        switch (dwInternetStatus) {
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
            state->completedStatus = dwInternetStatus;
            signalCompletion = true;
            break;

        case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE:
            if (lpvStatusInformation != nullptr && dwStatusInformationLength >= sizeof(DWORD)) {
                state->bytesAvailable = *static_cast<const DWORD*>(lpvStatusInformation);
            } else {
                state->bytesAvailable = 0;
            }
            state->completedStatus = dwInternetStatus;
            signalCompletion = true;
            break;

        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
            state->bytesRead = dwStatusInformationLength;
            state->completedStatus = dwInternetStatus;
            signalCompletion = true;
            break;

        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
            state->hasError = true;
            if (lpvStatusInformation != nullptr &&
                dwStatusInformationLength >= sizeof(WINHTTP_ASYNC_RESULT)) {
                const auto* asyncResult =
                    static_cast<const WINHTTP_ASYNC_RESULT*>(lpvStatusInformation);
                state->asyncError = asyncResult->dwError;
            } else {
                state->asyncError = ERROR_WINHTTP_OPERATION_CANCELLED;
            }
            state->completedStatus = dwInternetStatus;
            signalCompletion = true;
            break;

        default:
            break;
        }
    }

    if (signalCompletion && state->completionEvent != nullptr) {
        SetEvent(state->completionEvent);
    }
}

std::wstring Utf8ToWide(std::string_view input) {
    if (input.empty()) {
        return {};
    }
    if (input.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        return {};
    }

    const int required = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        input.data(),
        static_cast<int>(input.size()),
        nullptr,
        0);
    if (required <= 0) {
        return {};
    }

    std::wstring wide(static_cast<size_t>(required), L'\0');
    const int converted = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        input.data(),
        static_cast<int>(input.size()),
        wide.data(),
        required);
    if (converted != required) {
        return {};
    }
    return wide;
}

struct ParsedUrl {
    std::wstring host;
    INTERNET_PORT port{0};
    std::wstring objectPath;
    bool isHttps{false};
    bool hasUserInfo{false};
    bool valid{false};
};

ParsedUrl CrackHttpUrl(std::string_view url) {
    ParsedUrl result;
    const std::wstring wideUrl = Utf8ToWide(url);
    if (wideUrl.empty()) {
        return result;
    }

    URL_COMPONENTSW components{};
    components.dwStructSize = sizeof(components);
    components.dwSchemeLength = static_cast<DWORD>(-1);
    components.dwHostNameLength = static_cast<DWORD>(-1);
    components.dwUserNameLength = static_cast<DWORD>(-1);
    components.dwPasswordLength = static_cast<DWORD>(-1);
    components.dwUrlPathLength = static_cast<DWORD>(-1);
    components.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(
            wideUrl.c_str(),
            static_cast<DWORD>(wideUrl.size()),
            0,
            &components)) {
        return result;
    }

    if (components.nScheme != INTERNET_SCHEME_HTTPS &&
        components.nScheme != INTERNET_SCHEME_HTTP) {
        return result;
    }
    if (components.lpszHostName == nullptr || components.dwHostNameLength == 0) {
        return result;
    }

    result.host.assign(components.lpszHostName, components.dwHostNameLength);
    result.port = components.nPort;
    result.isHttps = (components.nScheme == INTERNET_SCHEME_HTTPS);
    result.hasUserInfo = (components.dwUserNameLength > 0 || components.dwPasswordLength > 0);

    if (components.lpszUrlPath != nullptr && components.dwUrlPathLength > 0) {
        result.objectPath.assign(components.lpszUrlPath, components.dwUrlPathLength);
    } else {
        result.objectPath = L"/";
    }
    if (components.lpszExtraInfo != nullptr && components.dwExtraInfoLength > 0) {
        result.objectPath.append(components.lpszExtraInfo, components.dwExtraInfoLength);
    }

    result.valid = true;
    return result;
}

template <typename CharT>
CharT ToAsciiLower(CharT ch) {
    if (ch >= static_cast<CharT>('A') && ch <= static_cast<CharT>('Z')) {
        return static_cast<CharT>(ch + (static_cast<CharT>('a') - static_cast<CharT>('A')));
    }
    return ch;
}

template <typename CharT>
bool EqualsAsciiCaseInsensitiveImpl(
    std::basic_string_view<CharT> a,
    std::basic_string_view<CharT> b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToAsciiLower(a[i]) != ToAsciiLower(b[i])) {
            return false;
        }
    }
    return true;
}

bool EqualsAsciiCaseInsensitive(std::string_view a, std::string_view b) {
    return EqualsAsciiCaseInsensitiveImpl<char>(a, b);
}

bool EqualsWideAsciiCaseInsensitive(std::wstring_view a, std::wstring_view b) {
    return EqualsAsciiCaseInsensitiveImpl<wchar_t>(a, b);
}

std::string BuildHeadersText(const HttpRequest& req) {
    std::string raw;
    bool hasContentType = false;
    for (const auto& [name, value] : req.headers) {
        if (name.empty()) {
            continue;
        }
        if (EqualsAsciiCaseInsensitive(name, "Content-Type")) {
            hasContentType = true;
        }
        raw.append(name);
        raw.append(": ");
        raw.append(value);
        raw.append("\r\n");
    }
    if (!req.contentType.empty() && !hasContentType) {
        raw.append("Content-Type: ");
        raw.append(req.contentType);
        raw.append("\r\n");
    }
    return raw;
}

bool WaitForAsyncPhase(
    AsyncRequestState& state,
    DWORD expectedStatus,
    const std::atomic<bool>& cancelFlag,
    bool& outCancelled,
    DWORD& outWinError) {
    while (true) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            outCancelled = true;
            return false;
        }

        const DWORD waitResult = WaitForSingleObject(state.completionEvent, kCancelPollIntervalMs);
        if (waitResult == WAIT_OBJECT_0) {
            std::lock_guard<std::mutex> lock(state.mtx);
            if (state.hasError) {
                outWinError = state.asyncError;
                if (cancelFlag.load(std::memory_order_acquire) ||
                    outWinError == ERROR_WINHTTP_OPERATION_CANCELLED) {
                    outCancelled = true;
                }
                return false;
            }
            if (state.completedStatus == expectedStatus) {
                return true;
            }
            outWinError = ERROR_WINHTTP_INTERNAL_ERROR;
            return false;
        }

        if (waitResult != WAIT_TIMEOUT) {
            outWinError = GetLastError();
            return false;
        }
    }
}

HttpResponse MakeWinHttpFailure(
    std::string_view context,
    DWORD winError,
    bool cancelled) {
    HttpResponse resp;
    resp.cancelled = cancelled;
    if (!cancelled) {
        resp.networkError = true;
        resp.errorDetail = std::string(context) + " failed: " + std::to_string(winError);
    }
    return resp;
}

bool IsApiMusicHost(std::string_view url) {
    const ParsedUrl parsed = CrackHttpUrl(url);
    return parsed.valid &&
           parsed.isHttps &&
           !parsed.hasUserInfo &&
           EqualsWideAsciiCaseInsensitive(parsed.host, kApiHostW);
}

bool IsSafeUriComponentChar(unsigned char ch) {
    if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
        return true;
    }
    return ch == '-' || ch == '_' || ch == '.' || ch == '~' || ch == ':';
}

std::string EncodeUriComponent(std::string_view input) {
    constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input) {
        if (IsSafeUriComponentChar(ch)) {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(kHex[(ch >> 4) & 0x0F]);
            out.push_back(kHex[ch & 0x0F]);
        }
    }
    return out;
}

std::string CurrentUtcIso8601() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
    std::tm utcTm{};
    if (gmtime_s(&utcTm, &nowTime) != 0) {
        return "1970-01-01T00:00:00Z";
    }
    char buf[32]{};
    const int written = std::snprintf(
        buf,
        sizeof(buf),
        "%04d-%02d-%02dT%02d:%02d:%02dZ",
        utcTm.tm_year + 1900,
        utcTm.tm_mon + 1,
        utcTm.tm_mday,
        utcTm.tm_hour,
        utcTm.tm_min,
        utcTm.tm_sec);
    if (written <= 0) {
        return "1970-01-01T00:00:00Z";
    }
    return std::string(buf, static_cast<size_t>(written));
}

template <typename T>
ApiResult<T> MakeCancelledResult(int httpStatus = 0) {
    ApiResult<T> result;
    result.httpStatus = httpStatus;
    result.cancelled = true;
    return result;
}

template <typename T>
ApiResult<T> MakeErrorResult(StatusCode status, std::string_view message, int httpStatus = 0) {
    ApiResult<T> result;
    result.errorStatus = status;
    result.errorMessage = std::string(message);
    result.httpStatus = httpStatus;
    return result;
}

template <typename T>
bool CheckResponseErrors(
    const HttpResponse& resp,
    const std::atomic<bool>& cancel,
    std::string_view endpointLabel,
    Logger* logger,
    ApiResult<T>& outError) {
    if (resp.cancelled || cancel.load(std::memory_order_acquire)) {
        outError = MakeCancelledResult<T>(resp.statusCode);
        return false;
    }

    if (resp.networkError || resp.statusCode == 0) {
        if (logger != nullptr) {
            logger->Warn(
                std::string("YandexMusicClient network error on ") + std::string(endpointLabel) +
                (resp.errorDetail.empty() ? std::string() : (": " + resp.errorDetail)));
        }
        outError = MakeErrorResult<T>(StatusCode::NetworkError, kErrNetwork, resp.statusCode);
        return false;
    }

    if (resp.statusCode == 401 || resp.statusCode == 403) {
        if (logger != nullptr) {
            logger->Warn(
                "YandexMusicClient HTTP " + std::to_string(resp.statusCode) +
                " auth error on " + std::string(endpointLabel));
        }
        outError = MakeErrorResult<T>(StatusCode::AuthError, kErrAuthInvalid, resp.statusCode);
        return false;
    }

    if (resp.statusCode < 200 || resp.statusCode >= 300) {
        if (logger != nullptr) {
            logger->Warn(
                "YandexMusicClient HTTP " + std::to_string(resp.statusCode) +
                " error on " + std::string(endpointLabel));
        }
        outError = MakeErrorResult<T>(StatusCode::NetworkError, kErrNetwork, resp.statusCode);
        return false;
    }

    return true;
}

std::string BytesToString(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) {
        return {};
    }
    return std::string(
        reinterpret_cast<const char*>(bytes.data()),
        bytes.size());
}

HttpResponse ReadAsyncResponseBody(
    HINTERNET hRequest,
    AsyncRequestState& state,
    const std::atomic<bool>& cancelFlag,
    int statusCode) {
    HttpResponse resp;
    resp.statusCode = statusCode;

    while (true) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            resp.cancelled = true;
            resp.body.clear();
            return resp;
        }

        state.PrepareNextWait();
        if (!WinHttpQueryDataAvailable(hRequest, nullptr)) {
            return MakeWinHttpFailure(
                "WinHttpQueryDataAvailable",
                GetLastError(),
                cancelFlag.load(std::memory_order_acquire));
        }

        bool cancelled = false;
        DWORD winErr = 0;
        if (!WaitForAsyncPhase(
                state,
                WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE,
                cancelFlag,
                cancelled,
                winErr)) {
            return MakeWinHttpFailure("WinHttpQueryDataAvailable", winErr, cancelled);
        }

        DWORD avail = 0;
        {
            std::lock_guard<std::mutex> lock(state.mtx);
            avail = state.bytesAvailable;
        }
        if (avail == 0) {
            break;
        }

        const size_t chunkSize = std::min<size_t>(static_cast<size_t>(avail), kReadChunkBytes);
        if (resp.body.size() + chunkSize > kMaxResponseBytes) {
            HttpResponse errResp;
            errResp.networkError = true;
            errResp.errorDetail = "Response exceeded maximum allowed size";
            return errResp;
        }

        state.readBuffer.resize(chunkSize);
        state.PrepareNextWait();
        if (!WinHttpReadData(
                hRequest,
                state.readBuffer.data(),
                static_cast<DWORD>(chunkSize),
                nullptr)) {
            return MakeWinHttpFailure(
                "WinHttpReadData",
                GetLastError(),
                cancelFlag.load(std::memory_order_acquire));
        }

        if (!WaitForAsyncPhase(
                state,
                WINHTTP_CALLBACK_STATUS_READ_COMPLETE,
                cancelFlag,
                cancelled,
                winErr)) {
            return MakeWinHttpFailure("WinHttpReadData", winErr, cancelled);
        }

        DWORD bytesRead = 0;
        {
            std::lock_guard<std::mutex> lock(state.mtx);
            bytesRead = state.bytesRead;
        }
        if (bytesRead == 0) {
            break;
        }

        const size_t validRead = std::min<size_t>(static_cast<size_t>(bytesRead), chunkSize);
        resp.body.insert(
            resp.body.end(),
            state.readBuffer.begin(),
            state.readBuffer.begin() + static_cast<std::ptrdiff_t>(validRead));
    }

    return resp;
}

} // namespace

struct WinHttpBackend::SessionState {
    std::mutex mutex;
    WinHttpHandle session;
    WinHttpHandle directSession;

    HINTERNET EnsureSession() {
        std::lock_guard<std::mutex> lock(mutex);
        if (session.handle != nullptr) {
            return session.handle;
        }

        HINTERNET h = WinHttpOpen(
            L"YandexWave/1.0",
            WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            WINHTTP_FLAG_ASYNC);
        if (h == nullptr) {
            h = WinHttpOpen(
                L"YandexWave/1.0",
                WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                WINHTTP_NO_PROXY_NAME,
                WINHTTP_NO_PROXY_BYPASS,
                WINHTTP_FLAG_ASYNC);
        }
        if (h == nullptr) {
            return nullptr;
        }

        const int timeout = static_cast<int>(kDefaultTimeoutMs);
        WinHttpSetTimeouts(h, timeout, timeout, timeout, timeout);
        session.Reset(h);
        return session.handle;
    }

    HINTERNET EnsureDirectSession() {
        std::lock_guard<std::mutex> lock(mutex);
        if (directSession.handle != nullptr) {
            return directSession.handle;
        }

        HINTERNET h = WinHttpOpen(
            L"YandexWave/1.0",
            WINHTTP_ACCESS_TYPE_NO_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            WINHTTP_FLAG_ASYNC);
        if (h == nullptr) {
            return nullptr;
        }

        const int timeout = static_cast<int>(kDefaultTimeoutMs);
        WinHttpSetTimeouts(h, timeout, timeout, timeout, timeout);
        directSession.Reset(h);
        return directSession.handle;
    }
};

namespace {

HttpResponse ExecuteWinHttpOnSession(
    HINTERNET hSession,
    const ParsedUrl& parsed,
    const std::wstring& methodW,
    const HttpRequest& req,
    const std::atomic<bool>& cancelFlag) {
    WinHttpHandle hConnect(
        WinHttpConnect(hSession, parsed.host.c_str(), parsed.port, 0));
    if (hConnect.handle == nullptr) {
        return MakeWinHttpFailure("WinHttpConnect", GetLastError(), false);
    }

    auto state = std::make_shared<AsyncRequestState>();
    if (state->completionEvent == nullptr || state->closedEvent == nullptr) {
        return MakeWinHttpFailure("CreateEventW", GetLastError(), false);
    }

    const DWORD openFlags = parsed.isHttps ? WINHTTP_FLAG_SECURE : 0;
    AsyncRequestGuard reqGuard;
    reqGuard.state = state;
    reqGuard.handle = WinHttpOpenRequest(
        hConnect.handle,
        methodW.c_str(),
        parsed.objectPath.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        openFlags);
    if (reqGuard.handle == nullptr) {
        return MakeWinHttpFailure("WinHttpOpenRequest", GetLastError(), false);
    }

    DWORD_PTR ctxVal = reinterpret_cast<DWORD_PTR>(state.get());
    if (!WinHttpSetOption(
            reqGuard.handle,
            WINHTTP_OPTION_CONTEXT_VALUE,
            &ctxVal,
            sizeof(ctxVal))) {
        return MakeWinHttpFailure("WinHttpSetOption(CONTEXT_VALUE)", GetLastError(), false);
    }

    const uint32_t effectiveTimeout = req.timeoutMs == 0 ? kDefaultTimeoutMs : req.timeoutMs;
    const int timeoutMs = static_cast<int>(std::min<uint32_t>(effectiveTimeout, 120000));
    WinHttpSetTimeouts(reqGuard.handle, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_GZIP;
    WinHttpSetOption(
        reqGuard.handle,
        WINHTTP_OPTION_DECOMPRESSION,
        &decompression,
        sizeof(decompression));

    {
        std::lock_guard<std::mutex> lock(state->mtx);
        state->selfKeepAlive = state;
    }
    const WINHTTP_STATUS_CALLBACK prevCallback = WinHttpSetStatusCallback(
        reqGuard.handle,
        &AsyncStatusCallback,
        WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING,
        0);
    if (prevCallback == WINHTTP_INVALID_STATUS_CALLBACK) {
        const DWORD err = GetLastError();
        std::lock_guard<std::mutex> lock(state->mtx);
        state->selfKeepAlive.reset();
        return MakeWinHttpFailure("WinHttpSetStatusCallback", err, false);
    }
    reqGuard.callbackInstalled = true;

    const std::string headersUtf8 = BuildHeadersText(req);
    if (!headersUtf8.empty()) {
        const std::wstring headersW = Utf8ToWide(headersUtf8);
        if (headersW.empty()) {
            return MakeWinHttpFailure("Utf8ToWide(headers)", ERROR_INVALID_PARAMETER, false);
        }
        if (!WinHttpAddRequestHeaders(
                reqGuard.handle,
                headersW.c_str(),
                static_cast<DWORD>(headersW.size()),
                WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
            return MakeWinHttpFailure("WinHttpAddRequestHeaders", GetLastError(), false);
        }
    }

    if (cancelFlag.load(std::memory_order_acquire)) {
        HttpResponse resp;
        resp.cancelled = true;
        return resp;
    }

    if (req.body.size() > static_cast<size_t>(std::numeric_limits<DWORD>::max())) {
        HttpResponse resp;
        resp.networkError = true;
        resp.errorDetail = "Request body too large";
        return resp;
    }

    state->requestBody = req.body;
    const DWORD bodyLen = static_cast<DWORD>(state->requestBody.size());
    LPVOID bodyPtr = bodyLen > 0 ? state->requestBody.data() : WINHTTP_NO_REQUEST_DATA;

    state->PrepareNextWait();
    if (!WinHttpSendRequest(
            reqGuard.handle,
            WINHTTP_NO_ADDITIONAL_HEADERS,
            0,
            bodyPtr,
            bodyLen,
            bodyLen,
            reinterpret_cast<DWORD_PTR>(state.get()))) {
        return MakeWinHttpFailure(
            "WinHttpSendRequest",
            GetLastError(),
            cancelFlag.load(std::memory_order_acquire));
    }

    bool cancelled = false;
    DWORD winErr = 0;
    if (!WaitForAsyncPhase(
            *state,
            WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE,
            cancelFlag,
            cancelled,
            winErr)) {
        return MakeWinHttpFailure("WinHttpSendRequest", winErr, cancelled);
    }

    state->PrepareNextWait();
    if (!WinHttpReceiveResponse(reqGuard.handle, nullptr)) {
        return MakeWinHttpFailure(
            "WinHttpReceiveResponse",
            GetLastError(),
            cancelFlag.load(std::memory_order_acquire));
    }

    if (!WaitForAsyncPhase(
            *state,
            WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE,
            cancelFlag,
            cancelled,
            winErr)) {
        return MakeWinHttpFailure("WinHttpReceiveResponse", winErr, cancelled);
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(
            reqGuard.handle,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &statusCode,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX)) {
        return MakeWinHttpFailure("WinHttpQueryHeaders", GetLastError(), false);
    }

    return ReadAsyncResponseBody(
        reqGuard.handle,
        *state,
        cancelFlag,
        static_cast<int>(statusCode));
}

} // namespace

WinHttpBackend::WinHttpBackend()
    : session_(std::make_unique<SessionState>()) {}

WinHttpBackend::~WinHttpBackend() = default;

HttpResponse WinHttpBackend::Send(const HttpRequest& req, const std::atomic<bool>& cancelFlag) {
    try {
        if (cancelFlag.load(std::memory_order_acquire)) {
            HttpResponse resp;
            resp.cancelled = true;
            return resp;
        }

        const ParsedUrl parsed = CrackHttpUrl(req.url);
        if (!parsed.valid) {
            HttpResponse resp;
            resp.networkError = true;
            resp.errorDetail = "Invalid HTTP/HTTPS URL";
            return resp;
        }

        const std::wstring methodW = Utf8ToWide(req.method.empty() ? "GET" : req.method);
        if (methodW.empty()) {
            HttpResponse resp;
            resp.networkError = true;
            resp.errorDetail = "Invalid HTTP method";
            return resp;
        }

        HINTERNET hSession = session_->EnsureSession();
        if (hSession == nullptr) {
            return MakeWinHttpFailure("WinHttpOpen", GetLastError(), false);
        }

        HttpResponse resp = ExecuteWinHttpOnSession(hSession, parsed, methodW, req, cancelFlag);
        if (resp.networkError && !resp.cancelled && !cancelFlag.load(std::memory_order_acquire)) {
            HINTERNET hDirect = session_->EnsureDirectSession();
            if (hDirect != nullptr) {
                HttpResponse directResp =
                    ExecuteWinHttpOnSession(hDirect, parsed, methodW, req, cancelFlag);
                if (!directResp.networkError || directResp.cancelled) {
                    return directResp;
                }
            }
        }
        return resp;
    } catch (...) {
        HttpResponse resp;
        resp.networkError = true;
        resp.errorDetail = "Unhandled exception in WinHttpBackend::Send";
        return resp;
    }
}

YandexMusicClient::YandexMusicClient(
    std::string oauthToken,
    std::shared_ptr<IHttpBackend> backend,
    Logger* logger)
    : oauthToken_(std::move(oauthToken)),
      backend_(backend ? std::move(backend) : std::make_shared<WinHttpBackend>()),
      logger_(logger != nullptr ? logger : &Logger::Instance()) {}

void YandexMusicClient::SetOAuthToken(std::string token) {
    std::lock_guard<std::mutex> lock(tokenMutex_);
    oauthToken_ = std::move(token);
}

std::vector<std::pair<std::string, std::string>> YandexMusicClient::BuildApiHeaders() const {
    std::string tokenCopy;
    {
        std::lock_guard<std::mutex> lock(tokenMutex_);
        tokenCopy = oauthToken_;
    }
    return {
        {"Authorization", "OAuth " + tokenCopy},
        // API Яндекса отвергает заголовок X-Yandex-Music-Device (HTTP 400
        // invalid-device-header) для /rotor/station/user:onyourwave/*, поэтому
        // он намеренно не отправляется.
        {"X-Yandex-Music-Client", std::string(kClientHeader)},
        {"Accept", std::string(kAcceptJsonHeader)},
    };
}

HttpResponse YandexMusicClient::ExecuteBackendRequest(
    const HttpRequest& req,
    const std::atomic<bool>& cancel) const {
    if (cancel.load(std::memory_order_acquire)) {
        HttpResponse resp;
        resp.cancelled = true;
        return resp;
    }
    if (!backend_) {
        HttpResponse resp;
        resp.networkError = true;
        resp.errorDetail = "HTTP backend is not configured";
        return resp;
    }
    return backend_->Send(req, cancel);
}

void YandexMusicClient::LogWarn(std::string_view message) const {
    if (logger_ != nullptr) {
        logger_->Warn(message);
    }
}

ApiResult<AccountStatus> YandexMusicClient::GetAccountStatus(const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<AccountStatus>();
        }

        HttpRequest req;
        req.method = "GET";
        req.url = std::string(kApiBaseUrl) + "/account/status";
        req.headers = BuildApiHeaders();

        const HttpResponse resp = ExecuteBackendRequest(req, cancel);
        ApiResult<AccountStatus> errorResult;
        if (!CheckResponseErrors(resp, cancel, "/account/status", logger_, errorResult)) {
            return errorResult;
        }

        const auto parsed = ParseAccountStatusJson(BytesToString(resp.body));
        if (!parsed.has_value()) {
            LogWarn("YandexMusicClient failed to parse /account/status JSON");
            return MakeErrorResult<AccountStatus>(
                StatusCode::NetworkError,
                kErrNetwork,
                resp.statusCode);
        }

        if (!parsed->hasPlus) {
            LogWarn("YandexMusicClient account lacks Yandex Plus subscription");
            return MakeErrorResult<AccountStatus>(
                StatusCode::AuthError,
                kErrNoPlus,
                resp.statusCode);
        }

        ApiResult<AccountStatus> ok;
        ok.value = *parsed;
        ok.errorStatus = StatusCode::Ready;
        ok.httpStatus = resp.statusCode;
        return ok;
    } catch (...) {
        return MakeErrorResult<AccountStatus>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<WaveBatch> YandexMusicClient::FetchWaveTracks(
    std::string_view lastTrackId,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<WaveBatch>();
        }

        HttpRequest req;
        req.method = "GET";
        req.url = std::string(kApiBaseUrl) + "/rotor/station/user:onyourwave/tracks?settings2=true";
        if (!lastTrackId.empty()) {
            req.url.append("&queue=");
            req.url.append(EncodeUriComponent(lastTrackId));
        }
        req.headers = BuildApiHeaders();

        const HttpResponse resp = ExecuteBackendRequest(req, cancel);
        ApiResult<WaveBatch> errorResult;
        if (!CheckResponseErrors(
                resp, cancel, "/rotor/station/user:onyourwave/tracks", logger_, errorResult)) {
            return errorResult;
        }

        const auto batch = ParseWaveTracksJson(BytesToString(resp.body));
        if (!batch.has_value()) {
            LogWarn("YandexMusicClient failed to parse wave tracks JSON");
            return MakeErrorResult<WaveBatch>(
                StatusCode::NetworkError,
                kErrNetwork,
                resp.statusCode);
        }

        ApiResult<WaveBatch> ok;
        ok.value = *batch;
        ok.errorStatus = StatusCode::Ready;
        ok.httpStatus = resp.statusCode;
        return ok;
    } catch (...) {
        return MakeErrorResult<WaveBatch>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<std::string> YandexMusicClient::ResolveTrackMp3Url(
    std::string_view trackId,
    uint32_t preferredBitrateKbps,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<std::string>();
        }
        if (trackId.empty()) {
            return MakeErrorResult<std::string>(StatusCode::NetworkError, kErrNetwork);
        }

        HttpRequest infoReq;
        infoReq.method = "GET";
        infoReq.url = std::string(kApiBaseUrl) + "/tracks/" +
                      EncodeUriComponent(trackId) + "/download-info";
        infoReq.headers = BuildApiHeaders();

        const HttpResponse infoResp = ExecuteBackendRequest(infoReq, cancel);
        ApiResult<std::string> errorResult;
        if (!CheckResponseErrors(infoResp, cancel, "/tracks/download-info", logger_, errorResult)) {
            return errorResult;
        }

        const auto entries = ParseDownloadInfoJson(BytesToString(infoResp.body));
        const auto selected = SelectBestMp3Entry(entries, preferredBitrateKbps);
        if (!selected.has_value()) {
            LogWarn("YandexMusicClient found no eligible MP3 entry in download-info");
            return MakeErrorResult<std::string>(
                StatusCode::NetworkError,
                kErrNetwork,
                infoResp.statusCode);
        }

        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<std::string>();
        }

        HttpRequest manifestReq;
        manifestReq.method = "GET";
        manifestReq.url = selected->downloadInfoUrl;
        if (IsApiMusicHost(manifestReq.url)) {
            manifestReq.headers = BuildApiHeaders();
        }

        const HttpResponse manifestResp = ExecuteBackendRequest(manifestReq, cancel);
        if (!CheckResponseErrors(
                manifestResp, cancel, "download-info manifest", logger_, errorResult)) {
            return errorResult;
        }

        const auto manifest = ParseDownloadManifestXml(BytesToString(manifestResp.body));
        if (!manifest.has_value()) {
            LogWarn("YandexMusicClient failed to parse download-info XML manifest");
            return MakeErrorResult<std::string>(
                StatusCode::NetworkError,
                kErrNetwork,
                manifestResp.statusCode);
        }

        std::string directUrl = BuildDirectMp3Url(*manifest);
        if (directUrl.empty()) {
            LogWarn("YandexMusicClient failed to build signed direct MP3 URL");
            return MakeErrorResult<std::string>(
                StatusCode::NetworkError,
                kErrNetwork,
                manifestResp.statusCode);
        }

        ApiResult<std::string> ok;
        ok.value = std::move(directUrl);
        ok.errorStatus = StatusCode::Ready;
        ok.httpStatus = manifestResp.statusCode;
        return ok;
    } catch (...) {
        return MakeErrorResult<std::string>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<std::vector<uint8_t>> YandexMusicClient::DownloadMp3Bytes(
    std::string_view url,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<std::vector<uint8_t>>();
        }
        if (url.empty()) {
            return MakeErrorResult<std::vector<uint8_t>>(StatusCode::NetworkError, kErrNetwork);
        }

        HttpRequest req;
        req.method = "GET";
        req.url = std::string(url);

        HttpResponse resp = ExecuteBackendRequest(req, cancel);
        ApiResult<std::vector<uint8_t>> errorResult;
        if (!CheckResponseErrors(resp, cancel, "CDN MP3 download", logger_, errorResult)) {
            return errorResult;
        }

        ApiResult<std::vector<uint8_t>> ok;
        ok.value = std::move(resp.body);
        ok.errorStatus = StatusCode::Ready;
        ok.httpStatus = resp.statusCode;
        return ok;
    } catch (...) {
        return MakeErrorResult<std::vector<uint8_t>>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<bool> YandexMusicClient::PostApiBool(
    std::string url,
    std::string contentType,
    std::string body,
    std::string_view endpointLabel,
    const std::atomic<bool>& cancel) {
    if (cancel.load(std::memory_order_acquire)) {
        return MakeCancelledResult<bool>();
    }

    HttpRequest req;
    req.method = "POST";
    req.url = std::move(url);
    req.headers = BuildApiHeaders();
    req.contentType = std::move(contentType);
    req.body = std::move(body);

    const HttpResponse resp = ExecuteBackendRequest(req, cancel);
    ApiResult<bool> errorResult;
    if (!CheckResponseErrors(resp, cancel, endpointLabel, logger_, errorResult)) {
        return errorResult;
    }

    ApiResult<bool> ok;
    ok.value = true;
    ok.errorStatus = StatusCode::Ready;
    ok.httpStatus = resp.statusCode;
    return ok;
}

ApiResult<bool> YandexMusicClient::PostUserTrackAction(
    std::string_view uid,
    std::string_view trackId,
    std::string_view actionPath,
    std::string_view endpointLabel,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<bool>();
        }
        if (uid.empty() || trackId.empty()) {
            return MakeErrorResult<bool>(StatusCode::NetworkError, kErrNetwork);
        }

        std::string url = std::string(kApiBaseUrl) + "/users/" + EncodeUriComponent(uid);
        url.append(actionPath);

        return PostApiBool(
            std::move(url),
            "application/x-www-form-urlencoded",
            "track-ids=" + EncodeUriComponent(trackId),
            endpointLabel,
            cancel);
    } catch (...) {
        return MakeErrorResult<bool>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<bool> YandexMusicClient::SendFeedback(
    std::string_view type,
    std::string_view trackIdWithAlbum,
    std::string_view batchId,
    double playedSeconds,
    const std::atomic<bool>& cancel) {
    try {
        std::string url = std::string(kApiBaseUrl) + "/rotor/station/user:onyourwave/feedback";
        if (!batchId.empty()) {
            url.append("?batch-id=");
            url.append(EncodeUriComponent(batchId));
        }

        return PostApiBool(
            std::move(url),
            "application/json",
            BuildFeedbackPayloadJson(
                type,
                trackIdWithAlbum,
                batchId,
                playedSeconds,
                CurrentUtcIso8601()),
            "/rotor/station/user:onyourwave/feedback",
            cancel);
    } catch (...) {
        return MakeErrorResult<bool>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<bool> YandexMusicClient::SetTrackLiked(
    std::string_view uid,
    std::string_view trackId,
    bool liked,
    const std::atomic<bool>& cancel) {
    return PostUserTrackAction(
        uid,
        trackId,
        liked ? "/likes/tracks/add-multiple" : "/likes/tracks/remove",
        "/users/likes/tracks",
        cancel);
}

ApiResult<bool> YandexMusicClient::AddTrackDislike(
    std::string_view uid,
    std::string_view trackId,
    const std::atomic<bool>& cancel) {
    return PostUserTrackAction(
        uid,
        trackId,
        "/dislikes/tracks/add-multiple",
        "/users/dislikes/tracks",
        cancel);
}

ApiResult<bool> YandexMusicClient::UpdateWaveSettings(
    const WaveSettings& settings,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<bool>();
        }
        if (!IsValidWaveSettings(settings)) {
            LogWarn("YandexMusicClient rejected invalid WaveSettings");
            return MakeErrorResult<bool>(
                StatusCode::Ready,
                "Некорректные настройки волны");
        }

        return PostApiBool(
            std::string(kApiBaseUrl) + "/rotor/station/user:onyourwave/settings2",
            "application/json",
            BuildSettings2PayloadJson(settings),
            "/rotor/station/user:onyourwave/settings2",
            cancel);
    } catch (...) {
        return MakeErrorResult<bool>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<std::vector<TrackInfo>> YandexMusicClient::GetLikedTracks(
    std::string_view uid,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<std::vector<TrackInfo>>();
        }
        if (uid.empty()) {
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork);
        }

        HttpRequest req;
        req.method = "GET";
        req.url = std::string(kApiBaseUrl) + "/users/" + EncodeUriComponent(uid) + "/likes/tracks";
        req.headers = BuildApiHeaders();
        req.timeoutMs = kDefaultTimeoutMs;

        const HttpResponse resp = ExecuteBackendRequest(req, cancel);
        if (resp.cancelled) {
            return MakeCancelledResult<std::vector<TrackInfo>>(resp.statusCode);
        }
        if (resp.networkError) {
            LogWarn("YandexMusicClient network error on /likes/tracks: " + resp.errorDetail);
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork);
        }
        if (resp.statusCode == 401 || resp.statusCode == 403) {
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::AuthError, kErrAuthInvalid, resp.statusCode);
        }
        if (resp.statusCode < 200 || resp.statusCode >= 300) {
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork, resp.statusCode);
        }

        const std::string body(reinterpret_cast<const char*>(resp.body.data()), resp.body.size());
        auto ids = ParseLikedTrackIdsJson(body);
        if (ids.empty()) {
            ApiResult<std::vector<TrackInfo>> emptyRes;
            emptyRes.value = std::vector<TrackInfo>{};
            emptyRes.httpStatus = resp.statusCode;
            return emptyRes;
        }

        // Fetch metadata for up to 80 most recent liked tracks in a single POST /tracks call
        const size_t limit = std::min<size_t>(ids.size(), 80);
        std::string formBody = "track-ids=";
        for (size_t i = 0; i < limit; ++i) {
            if (i > 0) {
                formBody.push_back(',');
            }
            formBody.append(EncodeUriComponent(ids[i]));
        }

        HttpRequest metaReq;
        metaReq.method = "POST";
        metaReq.url = std::string(kApiBaseUrl) + "/tracks";
        metaReq.headers = BuildApiHeaders();
        metaReq.contentType = "application/x-www-form-urlencoded";
        metaReq.body = std::move(formBody);
        metaReq.timeoutMs = kDefaultTimeoutMs;

        const HttpResponse metaResp = ExecuteBackendRequest(metaReq, cancel);
        if (metaResp.cancelled) {
            return MakeCancelledResult<std::vector<TrackInfo>>(metaResp.statusCode);
        }
        if (metaResp.networkError || metaResp.statusCode < 200 || metaResp.statusCode >= 300) {
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork, metaResp.statusCode);
        }

        const std::string metaBody(
            reinterpret_cast<const char*>(metaResp.body.data()),
            metaResp.body.size());
        auto tracks = ParseTracksListJson(metaBody);
        for (auto& t : tracks) {
            t.liked = true;
        }
        ApiResult<std::vector<TrackInfo>> okRes;
        okRes.value = std::move(tracks);
        okRes.httpStatus = metaResp.statusCode;
        return okRes;
    } catch (...) {
        return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<std::vector<PlaylistSummary>> YandexMusicClient::GetUserPlaylists(
    std::string_view uid,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<std::vector<PlaylistSummary>>();
        }
        if (uid.empty()) {
            return MakeErrorResult<std::vector<PlaylistSummary>>(StatusCode::NetworkError, kErrNetwork);
        }

        HttpRequest req;
        req.method = "GET";
        req.url = std::string(kApiBaseUrl) + "/users/" + EncodeUriComponent(uid) + "/playlists/list";
        req.headers = BuildApiHeaders();
        req.timeoutMs = kDefaultTimeoutMs;

        const HttpResponse resp = ExecuteBackendRequest(req, cancel);
        if (resp.cancelled) {
            return MakeCancelledResult<std::vector<PlaylistSummary>>(resp.statusCode);
        }
        if (resp.networkError) {
            LogWarn("YandexMusicClient network error on /playlists/list: " + resp.errorDetail);
            return MakeErrorResult<std::vector<PlaylistSummary>>(StatusCode::NetworkError, kErrNetwork);
        }
        if (resp.statusCode == 401 || resp.statusCode == 403) {
            return MakeErrorResult<std::vector<PlaylistSummary>>(StatusCode::AuthError, kErrAuthInvalid, resp.statusCode);
        }
        if (resp.statusCode < 200 || resp.statusCode >= 300) {
            return MakeErrorResult<std::vector<PlaylistSummary>>(StatusCode::NetworkError, kErrNetwork, resp.statusCode);
        }

        const std::string body(reinterpret_cast<const char*>(resp.body.data()), resp.body.size());
        auto combined = ParseUserPlaylistsJson(body);
        for (auto& p : combined) {
            if (p.ownerUid.empty()) {
                p.ownerUid = std::string(uid);
            }
        }

        // Also fetch liked/saved playlists (curated & other users' playlists in Collection)
        if (!cancel.load(std::memory_order_acquire)) {
            HttpRequest likedReq;
            likedReq.method = "GET";
            likedReq.url = std::string(kApiBaseUrl) + "/users/" + EncodeUriComponent(uid) + "/likes/playlists";
            likedReq.headers = BuildApiHeaders();
            likedReq.timeoutMs = kDefaultTimeoutMs;

            const HttpResponse likedResp = ExecuteBackendRequest(likedReq, cancel);
            if (!likedResp.cancelled && !likedResp.networkError &&
                likedResp.statusCode >= 200 && likedResp.statusCode < 300) {
                const std::string likedBody(
                    reinterpret_cast<const char*>(likedResp.body.data()),
                    likedResp.body.size());
                auto likedList = ParseLikedPlaylistsJson(likedBody);
                for (auto& lp : likedList) {
                    if (lp.ownerUid.empty()) {
                        lp.ownerUid = std::string(uid);
                    }
                    const bool dup = std::any_of(
                        combined.begin(),
                        combined.end(),
                        [&lp](const PlaylistSummary& existing) {
                            return existing.ownerUid == lp.ownerUid && existing.kind == lp.kind;
                        });
                    if (!dup) {
                        combined.push_back(std::move(lp));
                    }
                }
            }
        }

        ApiResult<std::vector<PlaylistSummary>> okRes;
        okRes.value = std::move(combined);
        okRes.httpStatus = resp.statusCode;
        return okRes;
    } catch (...) {
        return MakeErrorResult<std::vector<PlaylistSummary>>(StatusCode::NetworkError, kErrNetwork);
    }
}

ApiResult<std::vector<TrackInfo>> YandexMusicClient::GetPlaylistTracks(
    std::string_view uid,
    std::string_view kind,
    const std::atomic<bool>& cancel) {
    try {
        if (cancel.load(std::memory_order_acquire)) {
            return MakeCancelledResult<std::vector<TrackInfo>>();
        }
        if (uid.empty() || kind.empty()) {
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork);
        }

        HttpRequest req;
        req.method = "GET";
        req.url = std::string(kApiBaseUrl) + "/users/" + EncodeUriComponent(uid) +
                  "/playlists/" + EncodeUriComponent(kind);
        req.headers = BuildApiHeaders();
        req.timeoutMs = kDefaultTimeoutMs;

        const HttpResponse resp = ExecuteBackendRequest(req, cancel);
        if (resp.cancelled) {
            return MakeCancelledResult<std::vector<TrackInfo>>(resp.statusCode);
        }
        if (resp.networkError) {
            LogWarn("YandexMusicClient network error on /playlists/{kind}: " + resp.errorDetail);
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork);
        }
        if (resp.statusCode == 401 || resp.statusCode == 403) {
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::AuthError, kErrAuthInvalid, resp.statusCode);
        }
        if (resp.statusCode < 200 || resp.statusCode >= 300) {
            return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork, resp.statusCode);
        }

        const std::string body(reinterpret_cast<const char*>(resp.body.data()), resp.body.size());
        ApiResult<std::vector<TrackInfo>> okRes;
        okRes.value = ParsePlaylistTracksJson(body);
        okRes.httpStatus = resp.statusCode;
        return okRes;
    } catch (...) {
        return MakeErrorResult<std::vector<TrackInfo>>(StatusCode::NetworkError, kErrNetwork);
    }
}

} // namespace yw
