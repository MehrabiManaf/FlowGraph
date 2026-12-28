// SPDX-License-Identifier: MIT
#include "Online.hpp"
#include <chrono>
#include <exception>
#include <memory>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

namespace fg::extensions {
namespace {
void checkStatus(long code) {
    if (code != 200) throw std::runtime_error("Extension download failed (HTTP " + std::to_string(code) + ").");
}
#ifdef _WIN32
void checked(bool ok) {
    if (!ok) throw std::runtime_error("Extension download failed (WinHTTP " + std::to_string(GetLastError()) + ").");
}
using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
Handle handle(HINTERNET value) {
    checked(value != nullptr);
    return {value, WinHttpCloseHandle};
}
#else
struct Transfer {
    std::stop_token stop;
    const Chunk& write;
    std::exception_ptr error;
    CURL* curl;
    static size_t receive(char* data, size_t size, size_t count, void* context) noexcept {
        auto& t = *static_cast<Transfer*>(context);
        if (t.stop.stop_requested()) return 0;
        long status = 0;
        if (curl_easy_getinfo(t.curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) return 0;
        try {
            if (status == 200) t.write({data, size * count});
            return size * count;
        } catch (...) {
            t.error = std::current_exception();
            return 0;
        }
    }
    static int progress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        return static_cast<Transfer*>(context)->stop.stop_requested() ? 1 : 0;
    }
};
void checked(CURLcode code) {
    if (code != CURLE_OK) throw std::runtime_error(std::string("Extension download: ") + curl_easy_strerror(code));
}
#endif
}

void fetchHttps(const std::string& url, std::stop_token stop, const Chunk& write) {
    if (!url.starts_with("https://github.com/")) throw std::runtime_error("Unexpected extension download origin.");
    if (stop.stop_requested()) throw std::runtime_error("Download cancelled.");
#ifdef _WIN32
    auto session = handle(WinHttpOpen(L"FlowStudio/Extensions", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    checked(WinHttpSetTimeouts(session.get(), 5000, 10000, 10000, 15000) != 0);
    auto connection = handle(WinHttpConnect(session.get(), L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
    const std::wstring path(url.begin() + std::string_view("https://github.com").size(), url.end());
    auto request = handle(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    checked(WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) != 0);
    DWORD disabled = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    checked(WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) != 0);
    checked(WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) != 0);
    checked(WinHttpReceiveResponse(request.get(), nullptr) != 0);
    DWORD code = 0, size = sizeof(code);
    checked(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX) != 0);
    checkStatus(code);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
    char buffer[32768];
    for (;;) {
        if (stop.stop_requested()) throw std::runtime_error("Download cancelled.");
        if (std::chrono::steady_clock::now() > deadline) throw std::runtime_error("Download timed out.");
        DWORD bytes = 0;
        checked(WinHttpReadData(request.get(), buffer, sizeof(buffer), &bytes) != 0);
        if (!bytes) break;
        write({buffer, bytes});
    }
#else
    static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    checked(initialized);
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> session(curl_easy_init(), curl_easy_cleanup);
    auto* curl = session.get();
    if (!curl) throw std::runtime_error("Cannot initialize HTTPS.");
    Transfer transfer{stop, write, {}, curl};
    checked(curl_easy_setopt(curl, CURLOPT_URL, url.c_str()));
    checked(curl_easy_setopt(curl, CURLOPT_USERAGENT, "FlowStudio/Extensions"));
    checked(curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L));
    checked(curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L));
    checked(curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L));
#if LIBCURL_VERSION_NUM >= 0x075500
    checked(curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https"));
#else
    checked(curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS)));
#endif
    checked(curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L));
    checked(curl_easy_setopt(curl, CURLOPT_TIMEOUT, 600L));
    checked(curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L));
    checked(curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 15L));
    checked(curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, Transfer::receive));
    checked(curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer));
    checked(curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, Transfer::progress));
    checked(curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer));
    checked(curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L));
    const auto result = curl_easy_perform(curl);
    if (transfer.error) std::rethrow_exception(transfer.error);
    checked(result);
    long status = 0;
    checked(curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status));
    checkStatus(status);
#endif
}
} // namespace fg::extensions
