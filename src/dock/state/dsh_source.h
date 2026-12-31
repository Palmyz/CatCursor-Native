#pragma once

// dsh 状态：读取 <dsh home>/run/status-*.json 心跳（PID 存活 + 5s 时效），
// 安装/卸载内置 Cordis 插件（~/.dsh/cordis.patch.yml 受管块；catcursor-dock 前缀）。

#include "util.h"
#include "json.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace cat {
namespace dock {
namespace state {

struct DshStatus {
    int pid = 0;
    long long tsMs = 0;
    bool busy = false;
    int running = 0;
    int total = 0;
};
inline constexpr long long kDshMaxAgeMs = 5000;

inline bool parseDshStatusJson(const std::string& text, DshStatus& out) {
    try {
        Json root = Json::parse(text);
        if (!root.isObject()) return false;
        const Json* pid = root.find("pid");
        const Json* ts = root.find("ts");
        const Json* busy = root.find("busy");
        if (!pid || !ts || !busy || !pid->isNumber() || !ts->isNumber() || !busy->isBool()) return false;
        const double pidN = pid->asNumber();
        const double tsN = ts->asNumber();
        if (!(pidN >= 1 && pidN <= 2147483647.0) || !std::isfinite(tsN) || tsN <= 0) return false;
        DshStatus s;
        s.pid = static_cast<int>(pidN);
        s.tsMs = static_cast<long long>(tsN);
        s.busy = busy->asBool();
        if (const Json* r = root.find("running")) if (r->isNumber()) s.running = static_cast<int>(r->asNumber());
        if (const Json* t = root.find("total")) if (t->isNumber()) s.total = static_cast<int>(t->asNumber());
        out = s;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
inline bool dshStatusAccept(const DshStatus& status, long long nowMs, bool pidAlive, long long maxAgeMs = kDshMaxAgeMs) {
    if (!pidAlive) return false;
    const long long age = nowMs - status.tsMs;
    return age <= maxAgeMs && age >= -60000;
}

class DshAdapter {
public:
    using FilesLoaderFn = std::function<std::vector<std::string>()>;
    using ClockFn = std::function<long long()>;
    using PidAliveFn = std::function<bool(int)>;
    DshAdapter(FilesLoaderFn loader, ClockFn nowMs, PidAliveFn pidAlive)
        : loader_(std::move(loader)), clock_(std::move(nowMs)), pidAlive_(std::move(pidAlive)) {}
    bool poll(std::string* detail = nullptr) const {
        auto set = [&](const std::string& d) { if (detail) *detail = d; };
        try {
            if (!loader_ || !clock_ || !pidAlive_) { set("配置缺失"); return false; }
            const std::vector<std::string> files = loader_();
            if (files.empty()) { set("无状态文件"); return false; }
            const long long now = clock_();
            int valid = 0;
            for (const std::string& text : files) {
                DshStatus status;
                if (!parseDshStatusJson(text, status)) continue;
                if (!dshStatusAccept(status, now, pidAlive_(status.pid))) continue;
                ++valid;
                if (status.busy) { set("busy"); return true; }
            }
            set(valid > 0 ? "idle" : "无有效心跳");
            return false;
        } catch (...) {
            set("异常");
            return false;
        }
    }
private:
    FilesLoaderFn loader_;
    ClockFn clock_;
    PidAliveFn pidAlive_;
};

// ---------------- 内置插件源码 ----------------
inline const char* dshPluginSource() {
    static const char* kSource =
#include "dsh_plugin.inc"
    ;
    return kSource;
}

// ---------------- cordis.patch.yml 受管块 ----------------
namespace dsh_detail {
inline const char* kStartMarker = "# >>> catcursor-dock-status (managed by CatCursor-Dock) >>>";
inline const char* kEndMarker = "# <<< catcursor-dock-status (managed by CatCursor-Dock) <<<";
inline const char* kIdLine = "id: catcursor-dock-status";

inline std::string yamlSingleQuoted(const std::string& value) {
    std::string out = "'";
    for (char c : value) {
        if (c == '\'') out += "''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
}
inline std::string stripBlock(const std::string& text) {
    std::string out, pending;
    size_t pos = 0;
    bool inBlock = false, found = false;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        const size_t lineLen = (nl == std::string::npos) ? (text.size() - pos) : (nl - pos + 1);
        const std::string line = text.substr(pos, lineLen);
        const bool isStart = !inBlock && !found && pending.empty() && line.find(kStartMarker) != std::string::npos;
        if (isStart) { inBlock = true; pending += line; pos += lineLen; continue; }
        if (inBlock) {
            pending += line;
            if (line.find(kEndMarker) != std::string::npos) {
                inBlock = false; found = true; pending.clear();
            } else if (line.find(kIdLine) != std::string::npos && line.find(kStartMarker) != std::string::npos) {
                out += pending.substr(0, pending.size() - lineLen);
                pending = line;
            }
            pos += lineLen;
            continue;
        }
        out += line;
        pos += lineLen;
    }
    if (inBlock) return text; // 缺结束标记：宁可不删
    return out;
}
inline bool isBlank(const std::string& t) {
    for (char c : t) if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return false;
    return true;
}
} // namespace dsh_detail

inline std::string dshPluginBlock(const std::string& pluginPath) {
    std::string b;
    b += dsh_detail::kStartMarker;
    b += "\n- insert:\n    - id: catcursor-dock-status\n      name: ";
    b += dsh_detail::yamlSingleQuoted(pluginPath);
    b += "\n";
    b += dsh_detail::kEndMarker;
    b += "\n";
    return b;
}
inline bool dshPluginInstalled(const std::string& patchText) {
    return patchText.find(dsh_detail::kStartMarker) != std::string::npos;
}
inline std::string installDshPlugin(const std::string& patchText, const std::string& pluginPath) {
    std::string base = dsh_detail::stripBlock(patchText);
    const std::string block = dshPluginBlock(pluginPath);
    if (dsh_detail::isBlank(base)) return block;
    if (base.back() != '\n') base += "\n";
    return base + block;
}
inline std::string uninstallDshPlugin(const std::string& patchText) {
    if (!dshPluginInstalled(patchText)) return patchText;
    return dsh_detail::stripBlock(patchText);
}

struct DshInstallResult {
    bool ok = false;
    bool changed = false;
    std::wstring message;
};

inline bool dshPluginCurrentlyInstalled(const std::wstring& dshDirOverride = L"") {
    const std::wstring dir = dshDirOverride.empty() ? dshDirectory() : dshDirOverride;
    return fileExistsW(dir + L"\\" + utf8ToWide(kDshPluginFileName)) &&
           dshPluginInstalled(readTextFileW(dir + L"\\cordis.patch.yml"));
}

inline DshInstallResult dshInstall(const std::wstring& dshDirOverride = L"") {
    DshInstallResult r;
    const std::wstring dir = dshDirOverride.empty() ? dshDirectory() : dshDirOverride;
    ensureDirectoryW(dir);
    const std::wstring patchPath = dir + L"\\cordis.patch.yml";
    const std::wstring backupPath = patchPath + L".catcursor-dock.bak";
    const std::wstring pluginDest = dir + L"\\" + utf8ToWide(kDshPluginFileName);
    if (dshPluginCurrentlyInstalled(dir)) {
        r.ok = true; r.changed = false; r.message = L"dsh 插件已安装";
        return r;
    }
    if (!writeTextFileAtomicW(pluginDest, dshPluginSource())) {
        r.message = L"写入 catcursor-dock-status.mjs 失败";
        return r;
    }
    const bool hadPatch = fileExistsW(patchPath);
    const std::string oldPatch = hadPatch ? readTextFileW(patchPath) : std::string();
    if (hadPatch && !fileExistsW(backupPath)) writeTextFileAtomicW(backupPath, oldPatch);
    const std::string newPatch = installDshPlugin(oldPatch, wideToUtf8(pluginDest));
    if (!writeTextFileAtomicW(patchPath, newPatch)) {
        r.message = L"写入 dsh cordis.patch.yml 失败";
        return r;
    }
    r.ok = true; r.changed = true; r.message = L"已安装 dsh 插件";
    return r;
}
inline DshInstallResult dshUninstall(const std::wstring& dshDirOverride = L"") {
    DshInstallResult r;
    const std::wstring dir = dshDirOverride.empty() ? dshDirectory() : dshDirOverride;
    const std::wstring patchPath = dir + L"\\cordis.patch.yml";
    const std::wstring backupPath = patchPath + L".catcursor-dock.bak";
    const std::wstring pluginDest = dir + L"\\" + utf8ToWide(kDshPluginFileName);
    bool changed = false;
    if (fileExistsW(backupPath)) {
        // 还原安装前备份（保留用户原始 patch 配置）
        const std::string backup = readTextFileW(backupPath);
        if (dsh_detail::isBlank(backup)) {
            DeleteFileW(patchPath.c_str());
        } else if (!writeTextFileAtomicW(patchPath, backup)) {
            r.message = L"还原 dsh cordis.patch.yml 备份失败";
            return r;
        }
        DeleteFileW(backupPath.c_str());
        changed = true;
    } else {
        const std::string oldPatch = readTextFileW(patchPath);
        const std::string newPatch = uninstallDshPlugin(oldPatch);
        changed = (newPatch != oldPatch);
        if (changed) {
            if (dsh_detail::isBlank(newPatch)) DeleteFileW(patchPath.c_str());
            else if (!writeTextFileAtomicW(patchPath, newPatch)) {
                r.message = L"写入 dsh cordis.patch.yml 失败";
                return r;
            }
        }
    }
    if (fileExistsW(pluginDest)) { DeleteFileW(pluginDest.c_str()); changed = true; }
    // 清理残留心跳
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dshRunDir() + L"\\status-*.json").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((dshRunDir() + L"\\" + fd.cFileName).c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    r.ok = true; r.changed = changed; r.message = changed ? L"已卸载 dsh 插件" : L"dsh 插件未安装";
    return r;
}

} // namespace state
} // namespace dock
} // namespace cat
