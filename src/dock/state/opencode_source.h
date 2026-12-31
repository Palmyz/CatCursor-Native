#pragma once

// opencode 状态适配器：读取本地 service.json（回环校验），HTTP Basic（用户 opencode）
// GET {url}/api/session/active，解析 {"data": { ... }}；后台线程轮询，主线程只读聚合结果。

#include "util.h"
#include "json.h"
#include <winhttp.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <cctype>

#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif

namespace cat {
namespace dock {
namespace state {

inline std::string base64Encode(const std::string& input) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((input.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < input.size()) {
        const unsigned v = (static_cast<unsigned char>(input[i]) << 16) |
                           (static_cast<unsigned char>(input[i + 1]) << 8) |
                           static_cast<unsigned char>(input[i + 2]);
        out.push_back(table[(v >> 18) & 63]);
        out.push_back(table[(v >> 12) & 63]);
        out.push_back(table[(v >> 6) & 63]);
        out.push_back(table[v & 63]);
        i += 3;
    }
    if (i + 1 == input.size()) {
        const unsigned v = static_cast<unsigned char>(input[i]) << 16;
        out.push_back(table[(v >> 18) & 63]);
        out.push_back(table[(v >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == input.size()) {
        const unsigned v = (static_cast<unsigned char>(input[i]) << 16) |
                           (static_cast<unsigned char>(input[i + 1]) << 8);
        out.push_back(table[(v >> 18) & 63]);
        out.push_back(table[(v >> 12) & 63]);
        out.push_back(table[(v >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}
inline std::string basicAuthorization(const std::string& user, const std::string& password) {
    return "Basic " + base64Encode(user + ":" + password);
}
inline bool looksLikeLoopbackUrl(const std::string& url) {
    const std::string prefix = "http://";
    if (url.size() <= prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(url[i])) != prefix[i]) return false;
    }
    const size_t start = prefix.size();
    size_t end = url.find_first_of(":/?#", start);
    if (end == std::string::npos) end = url.size();
    const std::string host = url.substr(start, end - start);
    return host == "127.0.0.1";
}

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::string basicUser;
    std::string basicPassword;
    int timeoutMs = 1000;
};
struct HttpResponse {
    bool transportOk = false;
    int status = 0;
    std::string body;
    std::string error;
};
using HttpTransportFn = std::function<HttpResponse(const HttpRequest&)>;

struct OpenCodeService {
    std::string url;
    std::string password;
};
using ServiceLoaderFn = std::function<bool(OpenCodeService&)>;
using OpenCodeTransport = std::function<HttpResponse(const HttpRequest&)>;

inline bool parseOpenCodeServiceJson(const std::string& text, OpenCodeService& out) {
    try {
        Json root = Json::parse(text);
        if (!root.isObject()) return false;
        const Json* url = root.find("url");
        const Json* password = root.find("password");
        if (!url || !password || !url->isString() || !password->isString()) return false;
        std::string u = url->asString();
        while (!u.empty() && u.back() == '/') u.pop_back();
        if (!looksLikeLoopbackUrl(u) || password->asString().empty()) return false;
        out.url = u;
        out.password = password->asString();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
inline bool parseOpenCodeActiveBusy(const std::string& body) {
    try {
        Json root = Json::parse(body);
        if (!root.isObject()) return false;
        const Json* data = root.find("data");
        if (!data || !data->isObject()) return false;
        return data->members().size() > 0;
    } catch (const std::exception&) {
        return false;
    }
}
inline bool loadOpenCodeServiceFile(const std::wstring& path, OpenCodeService& out) {
    const std::string text = readTextFileW(path);
    if (text.empty()) return false;
    return parseOpenCodeServiceJson(text, out);
}

class OpenCodeAdapter {
public:
    OpenCodeAdapter(ServiceLoaderFn loader, HttpTransportFn transport)
        : loader_(std::move(loader)), transport_(std::move(transport)) {}
    bool poll(std::string* detail = nullptr) const {
        auto setDetail = [&](const std::string& d) { if (detail) *detail = d; };
        try {
            OpenCodeService svc;
            if (!loader_ || !loader_(svc)) { setDetail("service.json 缺失或无效"); return false; }
            if (!looksLikeLoopbackUrl(svc.url)) { setDetail("服务地址不是回环地址"); return false; }
            HttpRequest req;
            req.method = "GET";
            req.url = svc.url + "/api/session/active";
            req.basicUser = "opencode";
            req.basicPassword = svc.password;
            req.timeoutMs = 1000;
            if (!transport_) { setDetail("HTTP 传输未配置"); return false; }
            const HttpResponse resp = transport_(req);
            if (!resp.transportOk) { setDetail("HTTP 失败：" + resp.error); return false; }
            if (resp.status != 200) { setDetail("HTTP " + std::to_string(resp.status)); return false; }
            const bool busy = parseOpenCodeActiveBusy(resp.body);
            setDetail(busy ? "busy" : "idle");
            return busy;
        } catch (const std::exception& e) {
            setDetail(std::string("异常：") + e.what());
            return false;
        } catch (...) {
            setDetail("未知异常");
            return false;
        }
    }
private:
    ServiceLoaderFn loader_;
    HttpTransportFn transport_;
};

// WinHTTP GET（仅 http:// 回环，CATCURSOR_DOCK_OPENCODE_SERVICE 可覆盖服务文件路径）
inline HttpResponse winHttpGetDock(const HttpRequest& request) {
    HttpResponse resp;
    const std::wstring wurl = utf8ToWide(request.url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {0};
    wchar_t path[2048] = {0};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2047;
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        resp.error = "URL 解析失败";
        return resp;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP) {
        resp.error = "仅支持 http:// 回环地址";
        return resp;
    }
    host[uc.dwHostNameLength] = 0;
    path[uc.dwUrlPathLength] = 0;

    struct Handle {
        HINTERNET h = nullptr;
        ~Handle() { if (h) WinHttpCloseHandle(h); }
    };
    Handle session, connection, req;
    session.h = WinHttpOpen(L"CatCursor-Dock/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) { resp.error = "WinHttpOpen 失败 " + std::to_string(GetLastError()); return resp; }
    const int timeout = request.timeoutMs > 0 ? request.timeoutMs : 1000;
    WinHttpSetTimeouts(session.h, timeout, timeout, timeout, timeout);
    connection.h = WinHttpConnect(session.h, host, uc.nPort, 0);
    if (!connection.h) { resp.error = "WinHttpConnect 失败 " + std::to_string(GetLastError()); return resp; }
    req.h = WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                               WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!req.h) { resp.error = "WinHttpOpenRequest 失败 " + std::to_string(GetLastError()); return resp; }
    std::wstring headers;
    if (!request.basicUser.empty() || !request.basicPassword.empty()) {
        headers = L"Authorization: " + utf8ToWide(basicAuthorization(request.basicUser, request.basicPassword)) + L"\r\n";
    }
    if (!WinHttpSendRequest(req.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                            static_cast<DWORD>(headers.size()), WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        resp.error = "WinHttpSendRequest 失败 " + std::to_string(GetLastError());
        return resp;
    }
    if (!WinHttpReceiveResponse(req.h, nullptr)) {
        resp.error = "WinHttpReceiveResponse 失败 " + std::to_string(GetLastError());
        return resp;
    }
    DWORD status = 0, statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        resp.error = "WinHttpQueryHeaders 失败 " + std::to_string(GetLastError());
        return resp;
    }
    std::string body;
    constexpr size_t kMaxBody = 2 << 20;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(req.h, &available)) {
            resp.error = "WinHttpQueryDataAvailable 失败 " + std::to_string(GetLastError());
            return resp;
        }
        if (available == 0) break;
        if (body.size() >= kMaxBody) break;
        if (body.size() + available > kMaxBody) available = static_cast<DWORD>(kMaxBody - body.size());
        std::string chunk(available, '\0');
        DWORD got = 0;
        if (!WinHttpReadData(req.h, chunk.data(), available, &got)) {
            resp.error = "WinHttpReadData 失败 " + std::to_string(GetLastError());
            return resp;
        }
        if (got == 0) break;
        body.append(chunk.data(), got);
    }
    resp.transportOk = true;
    resp.status = static_cast<int>(status);
    resp.body = std::move(body);
    return resp;
}

// 轻量后台轮询线程（可立即唤醒，stop() 等待退出）
class DockPoller {
public:
    explicit DockPoller(std::function<void()> poll, int intervalMs = 1000)
        : poll_(std::move(poll)), intervalMs_(intervalMs < 1 ? 1 : intervalMs) {}
    ~DockPoller() { stop(); }
    DockPoller(const DockPoller&) = delete;
    DockPoller& operator=(const DockPoller&) = delete;
    void start() {
        if (running_.exchange(true)) return;
        stop_.store(false);
        thread_ = std::thread([this] { loop(); });
    }
    void stop() {
        if (!running_.exchange(false)) return;
        stop_.store(true);
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    void triggerNow() {
        {
            std::lock_guard<std::mutex> lk(mutex_);
            wake_ = true;
        }
        cv_.notify_all();
    }
    bool running() const { return running_.load(); }
private:
    void loop() {
        while (!stop_.load()) {
            try { if (poll_) poll_(); } catch (...) {}
            std::unique_lock<std::mutex> lk(mutex_);
            cv_.wait_for(lk, std::chrono::milliseconds(intervalMs_), [this] { return stop_.load() || wake_; });
            wake_ = false;
        }
        running_.store(false);
    }
    std::function<void()> poll_;
    int intervalMs_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> running_{false};
    bool wake_ = false;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::thread thread_;
};

} // namespace state
} // namespace dock
} // namespace cat
