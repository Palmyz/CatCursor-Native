#pragma once

// CatCursor-Native · 停靠模式扩展配置（dock_prefs.txt + HKCU 备份）
// 纯头文件；不触碰上游 preferences.txt / HKCU\Software\CatCursor 的格式。

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace cat {
namespace dock {

enum class AppMode : int { Dock = 0, Follow = 1 };
enum class MoveRange : int { Small = 0, Medium = 1, Large = 2, Fullscreen = 3 };

inline const char* appModeKey(AppMode m) { return m == AppMode::Follow ? "follow" : "dock"; }
inline AppMode parseAppMode(const std::string& v) { return v == "follow" ? AppMode::Follow : AppMode::Dock; }
inline const char* moveRangeKey(MoveRange r) {
    switch (r) {
        case MoveRange::Small: return "small";
        case MoveRange::Large: return "large";
        case MoveRange::Fullscreen: return "fullscreen";
        default: return "medium";
    }
}
inline MoveRange parseMoveRange(const std::string& v) {
    if (v == "small") return MoveRange::Small;
    if (v == "large") return MoveRange::Large;
    if (v == "fullscreen") return MoveRange::Fullscreen;
    return MoveRange::Medium;
}
inline int moveRangeIndex(MoveRange r) { return static_cast<int>(r); }
inline MoveRange moveRangeFromIndex(int i) {
    if (i <= 0) return MoveRange::Small;
    if (i == 2) return MoveRange::Large;
    if (i >= 3) return MoveRange::Fullscreen;
    return MoveRange::Medium;
}

inline std::string trimAscii(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

inline std::wstring prefsWideFromUtf8(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
inline std::string prefsUtf8FromWide(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

struct DockPrefs {
    int version = 1;
    AppMode mode = AppMode::Dock;
    bool sleepAutoWake = true;
    MoveRange busyMoveRange = MoveRange::Medium;
    // 内部默认（不进菜单，可在测试/调试时手工改文件）
    double sleepAfterSec = 60.0;
    double sleepWakeMinSec = 60.0;
    double sleepWakeMaxSec = 600.0;
    double busyGapSec = 3.0;
    double busyOrientSec = 0.6;
    // 停靠点（工作区归一化坐标 [0,1]；默认右下角）
    bool hasDock = false;
    std::wstring dockMonitor;
    double dockX = 1.0;
    double dockY = 1.0;
    // 状态源开关
    bool opencodeEnabled = true;
    bool qoderEnabled = true;
    bool dshEnabled = true;
    // 仅测试/调试用：强制不启动后台轮询线程
    bool disablePollers = false;

    static DockPrefs defaults() { return DockPrefs{}; }

    static DockPrefs parse(const std::string& text) {
        DockPrefs p;
        size_t pos = 0;
        bool sawKey = false;
        while (pos <= text.size()) {
            size_t nl = text.find('\n', pos);
            std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
            pos = (nl == std::string::npos) ? text.size() + 1 : nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            // strip comments
            size_t hash = line.find('#');
            if (hash != std::string::npos) line.erase(hash);
            line = trimAscii(line);
            if (line.empty()) continue;
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = trimAscii(line.substr(0, eq));
            std::string v = trimAscii(line.substr(eq + 1));
            auto asInt = [&](int def) {
                try { return std::stoi(v); } catch (...) { return def; }
            };
            auto asDouble = [&](double def) {
                try { return std::stod(v); } catch (...) { return def; }
            };
            if (k == "version") { p.version = asInt(1); sawKey = true; }
            else if (k == "mode") { p.mode = parseAppMode(v); sawKey = true; }
            else if (k == "sleepAutoWake") { p.sleepAutoWake = (asInt(1) != 0); sawKey = true; }
            else if (k == "busyMoveRange") { p.busyMoveRange = parseMoveRange(v); sawKey = true; }
            else if (k == "sleepAfterSec") { p.sleepAfterSec = std::clamp(asDouble(60.0), 0.05, 86400.0); sawKey = true; }
            else if (k == "sleepWakeMinSec") { p.sleepWakeMinSec = std::max(0.01, asDouble(60.0)); sawKey = true; }
            else if (k == "sleepWakeMaxSec") { p.sleepWakeMaxSec = std::max(0.01, asDouble(600.0)); sawKey = true; }
            else if (k == "busyGapSec") { p.busyGapSec = std::clamp(asDouble(3.0), 0.0, 3600.0); sawKey = true; }
            else if (k == "busyOrientSec") { p.busyOrientSec = std::clamp(asDouble(0.6), 0.0, 60.0); sawKey = true; }
            else if (k == "hasDock") { p.hasDock = (asInt(0) != 0); sawKey = true; }
            else if (k == "dockMonitor") { p.dockMonitor = prefsWideFromUtf8(v); sawKey = true; }
            else if (k == "dockX") { p.dockX = asDouble(1.0); sawKey = true; }
            else if (k == "dockY") { p.dockY = asDouble(1.0); sawKey = true; }
            else if (k == "opencodeEnabled") { p.opencodeEnabled = (asInt(1) != 0); sawKey = true; }
            else if (k == "qoderEnabled") { p.qoderEnabled = (asInt(1) != 0); sawKey = true; }
            else if (k == "dshEnabled") { p.dshEnabled = (asInt(1) != 0); sawKey = true; }
        }
        if (p.sleepWakeMaxSec < p.sleepWakeMinSec) std::swap(p.sleepWakeMaxSec, p.sleepWakeMinSec);
        p.dockX = std::clamp(p.dockX, 0.0, 1.0);
        p.dockY = std::clamp(p.dockY, 0.0, 1.0);
        if (!sawKey) p = DockPrefs{};
        return p;
    }

    std::string serialize() const {
        char buf[256];
        std::string out;
        auto line = [&](const char* k, const char* v) { out += k; out += '='; out += v; out += '\n'; };
        line("version", "1");
        line("mode", appModeKey(mode));
        line("sleepAutoWake", sleepAutoWake ? "1" : "0");
        line("busyMoveRange", moveRangeKey(busyMoveRange));
        auto num = [&](const char* k, double v) {
            std::snprintf(buf, sizeof(buf), "%.6g", v);
            line(k, buf);
        };
        num("sleepAfterSec", sleepAfterSec);
        num("sleepWakeMinSec", sleepWakeMinSec);
        num("sleepWakeMaxSec", sleepWakeMaxSec);
        num("busyGapSec", busyGapSec);
        num("busyOrientSec", busyOrientSec);
        line("hasDock", hasDock ? "1" : "0");
        std::string mon = prefsUtf8FromWide(dockMonitor);
        line("dockMonitor", mon.c_str());
        num("dockX", dockX);
        num("dockY", dockY);
        line("opencodeEnabled", opencodeEnabled ? "1" : "0");
        line("qoderEnabled", qoderEnabled ? "1" : "0");
        line("dshEnabled", dshEnabled ? "1" : "0");
        return out;
    }

    static bool readFileText(const std::wstring& path, std::string& out) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER sz{};
        if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > (4 << 20)) { CloseHandle(h); return false; }
        out.assign(static_cast<size_t>(sz.QuadPart), '\0');
        DWORD got = 0;
        if (sz.QuadPart > 0 && !ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr)) {
            CloseHandle(h);
            return false;
        }
        out.resize(got);
        CloseHandle(h);
        return true;
    }

    static bool writeFileText(const std::wstring& path, const std::string& text) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD wrote = 0;
        bool ok = text.empty() || (WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr) && wrote == text.size());
        FlushFileBuffers(h);
        CloseHandle(h);
        return ok;
    }

    static bool readRegistryBackup(const wchar_t* regKey, std::string& out) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, regKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;
        DWORD type = 0, sz = 0;
        if (RegQueryValueExW(key, L"DockPrefs", nullptr, &type, nullptr, &sz) != ERROR_SUCCESS || type != REG_SZ || sz == 0) {
            RegCloseKey(key);
            return false;
        }
        std::vector<wchar_t> w(sz / sizeof(wchar_t) + 1, 0);
        if (RegQueryValueExW(key, L"DockPrefs", nullptr, &type, reinterpret_cast<BYTE*>(w.data()), &sz) != ERROR_SUCCESS) {
            RegCloseKey(key);
            return false;
        }
        RegCloseKey(key);
        w.back() = 0;
        out = prefsUtf8FromWide(w.data());
        return !out.empty();
    }

    static bool writeRegistryBackup(const wchar_t* regKey, const std::string& text) {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, regKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
        std::wstring w = prefsWideFromUtf8(text);
        LONG rc = RegSetValueExW(key, L"DockPrefs", 0, REG_SZ, reinterpret_cast<const BYTE*>(w.c_str()),
                                 static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
        return rc == ERROR_SUCCESS;
    }

    // 读取优先级：文件 > HKCU 备份 > 默认值（文件按 key 覆盖备份，缺失 key 保留备份值）
    static DockPrefs load(const std::wstring& filePath, const wchar_t* regKey = L"Software\\CatCursorDock",
                          bool useRegistry = true) {
        DockPrefs result;
        bool have = false;
        if (useRegistry) {
            std::string backup;
            if (readRegistryBackup(regKey, backup)) {
                result = parse(backup);
                have = true;
            }
        }
        std::string fileText;
        if (!filePath.empty() && readFileText(filePath, fileText)) {
            DockPrefs fromFile = parse(fileText);
            // 文件是权威外部配置：所有字段来自文件（未写字段为默认值），避免旧备份覆盖用户修改。
            result = fromFile;
            have = true;
        }
        if (!have) result = DockPrefs{};
        return result;
    }

    bool save(const std::wstring& filePath, const wchar_t* regKey = L"Software\\CatCursorDock", bool useRegistry = true) const {
        const std::string text = serialize();
        bool ok = true;
        if (!filePath.empty()) ok = writeFileText(filePath, text) && ok;
        if (useRegistry) {
            // 文件写失败仍然备份到 HKCU，避免设置丢失
            bool regOk = writeRegistryBackup(regKey, text);
            ok = ok || regOk;
        }
        return ok;
    }
};

} // namespace dock
} // namespace cat
