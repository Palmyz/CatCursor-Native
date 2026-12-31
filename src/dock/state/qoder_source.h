#pragma once

// qoder 状态：hooks 事件分类/TTL 聚合 + settings.json 幂等安装/卸载（保留其他配置，备份 .catcursor-dock.bak）。

#include "util.h"
#include "json.h"
#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace cat {
namespace dock {
namespace state {

inline long long nowEpochMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

enum class QoderHookAction { Ignore, Busy, Waiting, Stop };
struct QoderHookEvent {
    std::string eventName;
    std::string sessionId;
};
struct QoderSessionState {
    std::string status;
    long long updatedAtMs = 0;
};
struct QoderState {
    std::map<std::string, QoderSessionState> sessions;
};
inline constexpr long long kQoderTtlMs = 30LL * 60 * 1000;
inline constexpr long long kQoderPruneMs = 24LL * 60 * 60 * 1000;
inline constexpr const char* kQoderDefaultSession = "_default";
inline constexpr const char* kQoderHookMarker = "CatCursor-Dock 状态上报";

inline QoderHookAction classifyQoderHookEvent(const std::string& e) {
    if (e == "UserPromptSubmit" || e == "PreToolUse" || e == "PostToolUse" ||
        e == "PostToolUseFailure" || e == "SubagentStart") return QoderHookAction::Busy;
    if (e == "PermissionRequest" || e == "Notification") return QoderHookAction::Waiting;
    if (e == "Stop" || e == "SessionEnd") return QoderHookAction::Stop;
    return QoderHookAction::Ignore;
}
inline bool parseQoderHookEventJson(const std::string& json, QoderHookEvent& out) {
    try {
        Json root = Json::parse(json);
        if (!root.isObject()) return false;
        const Json* name = root.find("hook_event_name");
        if (!name || !name->isString() || name->asString().empty()) return false;
        out.eventName = name->asString();
        out.sessionId = kQoderDefaultSession;
        if (const Json* sid = root.find("session_id")) {
            if (sid->isString() && !sid->asString().empty()) out.sessionId = sid->asString();
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
inline void applyQoderEvent(QoderState& state, const QoderHookEvent& event, long long nowMs) {
    const QoderHookAction action = classifyQoderHookEvent(event.eventName);
    if (action == QoderHookAction::Ignore) return;
    const std::string sid = event.sessionId.empty() ? kQoderDefaultSession : event.sessionId;
    if (action == QoderHookAction::Stop) {
        state.sessions.erase(sid);
    } else if (action == QoderHookAction::Busy) {
        state.sessions[sid] = QoderSessionState{"busy", nowMs};
    } else if (action == QoderHookAction::Waiting) {
        state.sessions[sid] = QoderSessionState{"waiting", nowMs};
    }
    for (auto it = state.sessions.begin(); it != state.sessions.end();) {
        if (nowMs - it->second.updatedAtMs > kQoderPruneMs) it = state.sessions.erase(it);
        else ++it;
    }
}
inline QoderState parseQoderState(const std::string& text) {
    QoderState state;
    if (text.empty()) return state;
    try {
        Json root = Json::parse(text);
        if (!root.isObject()) return state;
        const Json* sessions = root.find("sessions");
        if (!sessions || !sessions->isObject()) return state;
        for (const auto& kv : sessions->members()) {
            if (!kv.second.isObject()) continue;
            const Json* status = kv.second.find("status");
            const Json* updated = kv.second.find("updatedAt");
            if (!status || !status->isString() || !updated || !updated->isNumber()) continue;
            const std::string st = status->asString();
            if (st != "busy" && st != "waiting") continue;
            long long t = 0;
            try { t = updated->asInt(); } catch (const std::exception&) { continue; }
            state.sessions[kv.first] = QoderSessionState{st, t};
        }
    } catch (const std::exception&) {
        return QoderState{};
    }
    return state;
}
inline std::string serializeQoderState(const QoderState& state) {
    Json root = Json::makeObject();
    Json sessions = Json::makeObject();
    for (const auto& kv : state.sessions) {
        Json s = Json::makeObject();
        s.set("status", Json::makeString(kv.second.status));
        s.set("updatedAt", Json::makeNumber(static_cast<double>(kv.second.updatedAtMs)));
        sessions.set(kv.first, std::move(s));
    }
    root.set("sessions", std::move(sessions));
    return root.dump() + "\n";
}
inline bool qoderStateBusy(const QoderState& state, long long nowMs, long long ttlMs = kQoderTtlMs) {
    for (const auto& kv : state.sessions) {
        if (kv.second.status != "busy") continue;
        if (nowMs - kv.second.updatedAtMs <= ttlMs) return true;
    }
    return false;
}

class QoderAdapter {
public:
    using StateLoaderFn = std::function<std::string()>;
    using ClockFn = std::function<long long()>;
    QoderAdapter(StateLoaderFn loader, ClockFn nowMs) : loader_(std::move(loader)), clock_(std::move(nowMs)) {}
    bool poll(std::string* detail = nullptr) const {
        auto set = [&](const std::string& d) { if (detail) *detail = d; };
        try {
            if (!loader_ || !clock_) { set("配置缺失"); return false; }
            const std::string text = loader_();
            if (text.empty()) { set("无 hook 状态"); return false; }
            const QoderState state = parseQoderState(text);
            const bool busy = qoderStateBusy(state, clock_());
            set(busy ? "busy" : "idle");
            return busy;
        } catch (...) {
            set("异常");
            return false;
        }
    }
private:
    StateLoaderFn loader_;
    ClockFn clock_;
};

// ---------------- hooks 安装/卸载 ----------------
inline const std::vector<std::string>& qoderHookEvents() {
    static const std::vector<std::string> events = {
        "UserPromptSubmit", "PreToolUse", "PostToolUse", "PostToolUseFailure",
        "SubagentStart", "PermissionRequest", "Stop", "SessionEnd",
    };
    return events;
}
inline std::string qoderHookCommand(const std::string& exePathUtf8) {
    return "\"" + exePathUtf8 + "\" --dock-hook qoder";
}

namespace qoder_detail {
inline void eraseMember(Json& obj, const std::string& key) {
    Json copy = Json::makeObject();
    for (const auto& kv : obj.members()) {
        if (kv.first == key) continue;
        copy.set(kv.first, kv.second);
    }
    obj = std::move(copy);
}
inline bool parseSettings(const std::string& text, Json& out, std::string* error) {
    std::string trimmed = text;
    const size_t first = trimmed.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) { out = Json::makeObject(); return true; }
    try {
        out = Json::parse(text);
    } catch (const std::exception& e) {
        if (error) *error = std::string("settings.json 不是合法 JSON：") + e.what();
        return false;
    }
    if (!out.isObject()) {
        if (error) *error = "settings.json 顶层不是对象";
        return false;
    }
    return true;
}
inline bool outerEntryHasOurCommand(const Json& outer, const std::string& command) {
    if (!outer.isObject()) return false;
    const Json* hooks = outer.find("hooks");
    if (!hooks || !hooks->isArray()) return false;
    for (const Json& h : hooks->items()) {
        if (!h.isObject()) continue;
        const Json* cmd = h.find("command");
        if (cmd && cmd->isString() && cmd->asString() == command) return true;
    }
    return false;
}
} // namespace qoder_detail

inline bool qoderHooksInstalled(const std::string& settingsJson, const std::string& command) {
    Json root;
    if (!qoder_detail::parseSettings(settingsJson, root, nullptr)) return false;
    const Json* hooks = root.find("hooks");
    if (!hooks || !hooks->isObject()) return false;
    for (const std::string& event : qoderHookEvents()) {
        const Json* arr = hooks->find(event);
        if (!arr || !arr->isArray()) return false;
        bool found = false;
        for (const Json& outer : arr->items()) {
            if (qoder_detail::outerEntryHasOurCommand(outer, command)) { found = true; break; }
        }
        if (!found) return false;
    }
    return true;
}
inline bool installQoderHooks(const std::string& settingsJson, const std::string& command,
                              std::string& outJson, bool& changed, std::string* error = nullptr) {
    changed = false;
    Json root;
    if (!qoder_detail::parseSettings(settingsJson, root, error)) return false;
    if (command.empty()) { if (error) *error = "hook 命令为空"; return false; }
    Json hooks = root.has("hooks") ? root.get("hooks") : Json::makeObject();
    if (!hooks.isObject()) { if (error) *error = "settings.json 的 hooks 字段不是对象"; return false; }
    for (const std::string& event : qoderHookEvents()) {
        Json arr = Json::makeArray();
        if (const Json* existing = hooks.find(event)) {
            if (!existing->isArray()) { if (error) *error = "settings.json 的 hooks." + event + " 不是数组"; return false; }
            arr = *existing;
        }
        bool has = false;
        for (const Json& outer : arr.items()) {
            if (qoder_detail::outerEntryHasOurCommand(outer, command)) { has = true; break; }
        }
        if (!has) {
            Json hook = Json::makeObject();
            hook.set("type", Json::makeString("command"));
            hook.set("command", Json::makeString(command));
            hook.set("timeout", Json::makeNumber(5));
            hook.set("statusMessage", Json::makeString(kQoderHookMarker));
            Json inner = Json::makeArray();
            inner.push(std::move(hook));
            Json outer = Json::makeObject();
            outer.set("hooks", std::move(inner));
            arr.push(std::move(outer));
            hooks.set(event, std::move(arr));
            changed = true;
        }
    }
    root.set("hooks", std::move(hooks));
    outJson = root.dump();
    return true;
}
inline bool uninstallQoderHooks(const std::string& settingsJson, const std::string& command,
                                std::string& outJson, bool& changed, std::string* error = nullptr) {
    changed = false;
    Json root;
    if (!qoder_detail::parseSettings(settingsJson, root, error)) return false;
    const Json* hooksPtr = root.find("hooks");
    if (!hooksPtr || !hooksPtr->isObject()) { outJson = root.dump(); return true; }
    Json hooks = *hooksPtr;
    for (const std::string& event : qoderHookEvents()) {
        const Json* arrPtr = hooks.find(event);
        if (!arrPtr || !arrPtr->isArray()) continue;
        Json newArr = Json::makeArray();
        bool eventChanged = false;
        for (const Json& outer : arrPtr->items()) {
            if (outer.isObject() && outer.find("hooks") && outer.find("hooks")->isArray()) {
                const Json& inner = outer.get("hooks");
                Json newInner = Json::makeArray();
                bool removed = false;
                for (const Json& h : inner.items()) {
                    bool isOurs = false;
                    if (h.isObject()) {
                        const Json* cmd = h.find("command");
                        if (cmd && cmd->isString() && cmd->asString() == command) isOurs = true;
                    }
                    if (isOurs) removed = true;
                    else newInner.push(h);
                }
                if (removed) {
                    eventChanged = true;
                    if (newInner.size() == 0) continue;
                    Json outerCopy = outer;
                    outerCopy.set("hooks", std::move(newInner));
                    newArr.push(std::move(outerCopy));
                    continue;
                }
            }
            newArr.push(outer);
        }
        if (eventChanged) {
            changed = true;
            if (newArr.size() == 0) qoder_detail::eraseMember(hooks, event);
            else hooks.set(event, std::move(newArr));
        }
    }
    if (hooks.members().empty()) qoder_detail::eraseMember(root, "hooks");
    else root.set("hooks", std::move(hooks));
    outJson = root.dump();
    return true;
}

// hook 事件入口（--dock-hook qoder）：加锁原子写状态文件；任何异常都静默吞掉，不阻塞 qoder。
inline void runQoderHookFromStdin() {
    try {
        const std::string input = readAllStdin();
        QoderHookEvent ev;
        if (!parseQoderHookEventJson(input, ev)) return;
        if (classifyQoderHookEvent(ev.eventName) == QoderHookAction::Ignore) return;
        const std::wstring stateDir = dataDirectory() + L"\\state";
        ensureDirectoryW(dataDirectory());
        ensureDirectoryW(stateDir);
        const std::wstring statePath = stateDir + L"\\qoder.json";
        FileLock lock(stateDir + L"\\qoder.lock");
        QoderState state = parseQoderState(readTextFileW(statePath));
        applyQoderEvent(state, ev, nowEpochMs());
        writeTextFileAtomicW(statePath, serializeQoderState(state));
    } catch (...) {
    }
}

struct QoderInstallResult {
    bool ok = false;
    bool changed = false;
    std::wstring message;
};

inline QoderInstallResult qoderInstall(const std::wstring& exePath, const std::wstring& qoderDirOverride = L"") {
    QoderInstallResult r;
    const std::wstring dir = qoderDirOverride.empty() ? qoderDirectory() : qoderDirOverride;
    ensureDirectoryW(dir);
    const std::wstring settingsPath = dir + L"\\settings.json";
    const std::wstring backupPath = settingsPath + L".catcursor-dock.bak";
    const bool existed = fileExistsW(settingsPath);
    std::string text = existed ? readTextFileW(settingsPath) : std::string();
    if (text.empty()) text = "{}";
    const std::string command = qoderHookCommand(wideToUtf8(exePath));
    if (qoderHooksInstalled(text, command)) {
        r.ok = true; r.changed = false; r.message = L"qoder hook 已安装";
        return r;
    }
    std::string out, err;
    bool changed = false;
    if (!installQoderHooks(text, command, out, changed, &err)) {
        r.message = L"安装 qoder hook 失败：" + utf8ToWide(err);
        return r;
    }
    if (changed) {
        if (existed && !fileExistsW(backupPath)) writeTextFileAtomicW(backupPath, text);
        if (!writeTextFileAtomicW(settingsPath, out)) {
            r.message = L"写入 qoder settings.json 失败";
            return r;
        }
    }
    r.ok = true; r.changed = changed; r.message = changed ? L"已安装 qoder hook" : L"qoder hook 已安装";
    return r;
}
inline QoderInstallResult qoderUninstall(const std::wstring& exePath, const std::wstring& qoderDirOverride = L"") {
    QoderInstallResult r;
    const std::wstring dir = qoderDirOverride.empty() ? qoderDirectory() : qoderDirOverride;
    const std::wstring settingsPath = dir + L"\\settings.json";
    const std::wstring backupPath = settingsPath + L".catcursor-dock.bak";
    const std::wstring statePath = dataDirectory() + L"\\state\\qoder.json";
    // 优先还原安装前备份（保留用户原始配置；含清理状态文件）
    if (fileExistsW(backupPath)) {
        const std::string backup = readTextFileW(backupPath);
        if (!writeTextFileAtomicW(settingsPath, backup)) {
            r.message = L"还原 qoder settings.json 备份失败";
            return r;
        }
        DeleteFileW(backupPath.c_str());
        DeleteFileW(statePath.c_str());
        r.ok = true; r.changed = true; r.message = L"已卸载 qoder hook（已还原备份）";
        return r;
    }
    const bool existed = fileExistsW(settingsPath);
    std::string text = existed ? readTextFileW(settingsPath) : std::string();
    if (text.empty()) text = "{}";
    const std::string command = qoderHookCommand(wideToUtf8(exePath));
    std::string out, err;
    bool changed = false;
    if (!uninstallQoderHooks(text, command, out, changed, &err)) {
        r.message = L"卸载 qoder hook 失败：" + utf8ToWide(err);
        return r;
    }
    if (changed && !writeTextFileAtomicW(settingsPath, out)) {
        r.message = L"写入 qoder settings.json 失败";
        return r;
    }
    if (changed) DeleteFileW(statePath.c_str());
    r.ok = true; r.changed = changed;
    r.message = changed ? L"已卸载 qoder hook" : L"qoder hook 未安装";
    return r;
}
inline bool qoderHooksCurrentlyInstalled(const std::wstring& exePath, const std::wstring& qoderDirOverride = L"") {
    const std::wstring dir = qoderDirOverride.empty() ? qoderDirectory() : qoderDirOverride;
    const std::string text = readTextFileW(dir + L"\\settings.json");
    return !text.empty() && qoderHooksInstalled(text, qoderHookCommand(wideToUtf8(exePath)));
}

} // namespace state
} // namespace dock
} // namespace cat
