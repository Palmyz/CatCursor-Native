#pragma once

// CatCursor-Native 停靠扩展 · 状态源公共工具（宽字符/UTF-8、原子文件写入、环境变量、进程存活）。
// 命名统一使用 catcursor-dock 前缀（CATCURSOR_DOCK_*），与旧 CatCursor4Win 隔离。

#include "../prefs.h"
#include <windows.h>
#include <string>
#include <vector>

namespace cat {
namespace dock {
namespace state {

inline std::wstring envW(const wchar_t* name) {
    std::wstring buf(512, L'\0');
    for (;;) {
        DWORD n = GetEnvironmentVariableW(name, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return L"";
        if (n < buf.size()) { buf.resize(n); return buf; }
        buf.resize(n + 1);
    }
}
inline std::wstring utf8ToWide(const std::string& s) { return prefsWideFromUtf8(s); }
inline std::string wideToUtf8(const std::wstring& w) { return prefsUtf8FromWide(w); }

inline bool readTextFileW(const std::wstring& path, std::string& out) {
    return DockPrefs::readFileText(path, out);
}
inline std::string readTextFileW(const std::wstring& path) {
    std::string s;
    readTextFileW(path, s);
    return s;
}
inline bool writeTextFileAtomicW(const std::wstring& path, const std::string& text) {
    const std::wstring tmp = path + L".tmp." + std::to_wstring(GetCurrentProcessId());
    if (!DockPrefs::writeFileText(tmp, text)) return false;
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
inline bool fileExistsW(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
inline bool ensureDirectoryW(const std::wstring& dir) {
    if (dir.empty()) return false;
    std::wstring cur;
    for (size_t i = 0; i < dir.size(); ++i) {
        cur.push_back(dir[i]);
        if (dir[i] == L'\\' || dir[i] == L'/') {
            if (cur.size() > 1) CreateDirectoryW(cur.c_str(), nullptr);
        }
    }
    if (CreateDirectoryW(dir.c_str(), nullptr)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}
inline std::wstring currentExePathW() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}
inline std::wstring exeDirectory() {
    std::wstring p = currentExePathW();
    size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? L"." : p.substr(0, pos);
}
inline std::wstring userProfileDir() {
    std::wstring p = envW(L"USERPROFILE");
    if (!p.empty()) return p;
    std::wstring d = envW(L"HOMEDRIVE"), h = envW(L"HOMEPATH");
    return d + h;
}
inline std::wstring localAppDataDir() {
    std::wstring b = envW(L"LOCALAPPDATA");
    return b.empty() ? L"." : b;
}

// CatCursor-Dock 数据目录：CATCURSOR_DOCK_DATA_DIR 覆盖，否则 %LOCALAPPDATA%\CatCursorDock
inline std::wstring dataDirectory() {
    std::wstring o = envW(L"CATCURSOR_DOCK_DATA_DIR");
    if (!o.empty()) return o;
    return localAppDataDir() + L"\\CatCursorDock";
}
inline std::wstring opencodeServicePath() {
    std::wstring o = envW(L"CATCURSOR_DOCK_OPENCODE_SERVICE");
    if (!o.empty()) return o;
    return userProfileDir() + L"\\.local\\state\\opencode\\service.json";
}
inline std::wstring dshDirectory() {
    std::wstring o = envW(L"CATCURSOR_DOCK_DSH_DIR");
    if (!o.empty()) return o;
    std::wstring home = envW(L"DSH_HOME");
    if (!home.empty()) return home;
    return userProfileDir() + L"\\.dsh";
}
inline std::wstring dshRunDir() {
    std::wstring o = envW(L"CATCURSOR_DOCK_DSH_RUN_DIR");
    if (!o.empty()) return o;
    return dshDirectory() + L"\\run";
}
inline std::wstring qoderDirectory() {
    std::wstring o = envW(L"CATCURSOR_DOCK_QODER_DIR");
    if (!o.empty()) return o;
    return userProfileDir() + L"\\.qoder";
}
inline std::wstring simulateBusyFilePath() {
    std::wstring o = envW(L"CATCURSOR_DOCK_SIM_FILE");
    if (!o.empty()) return o;
    return exeDirectory() + L"\\dock_sim_busy.txt";
}
inline std::wstring statsLogPath() {
    std::wstring o = envW(L"CATCURSOR_DOCK_STATS");
    if (!o.empty()) return o;
    return exeDirectory() + L"\\dock_stats.log";
}
inline std::wstring benchLogPath() {
    std::wstring o = envW(L"CATCURSOR_DOCK_BENCH");
    if (!o.empty()) return o;
    return exeDirectory() + L"\\dock_bench.log";
}

inline bool isProcessAlive(int pid) {
    if (pid <= 0) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;
    DWORD code = 0;
    BOOL ok = GetExitCodeProcess(h, &code);
    CloseHandle(h);
    return ok && code == STILL_ACTIVE;
}

inline std::vector<std::string> readDshStatusFiles() {
    std::vector<std::string> out;
    const std::wstring dir = dshRunDir();
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\status-*.json").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::string t = readTextFileW(dir + L"\\" + fd.cFileName);
        if (!t.empty()) out.push_back(std::move(t));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

inline std::string readAllStdin() {
    std::string data;
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    if (!in || in == INVALID_HANDLE_VALUE) return data;
    char buf[4096];
    DWORD got = 0;
    while (data.size() < (1u << 20) && ReadFile(in, buf, sizeof(buf), &got, nullptr) && got > 0) {
        data.append(buf, got);
    }
    return data;
}

inline void writeStdout(const std::string& s) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!out || out == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(out, s.data(), static_cast<DWORD>(s.size()), &written, nullptr);
}

// 简单可重入进程内互斥 + 文件锁（qoder hook 多进程并发原子更新状态）
struct FileLock {
    HANDLE h = INVALID_HANDLE_VALUE;
    std::wstring path;
    explicit FileLock(const std::wstring& p) : path(p) {
        for (int i = 0; i < 100; ++i) {
            h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY, nullptr);
            if (h != INVALID_HANDLE_VALUE) break;
            Sleep(5);
        }
    }
    ~FileLock() {
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            DeleteFileW(path.c_str());
        }
    }
};

} // namespace state
} // namespace dock
} // namespace cat
