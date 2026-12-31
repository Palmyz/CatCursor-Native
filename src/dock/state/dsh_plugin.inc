R"DSHPLUGIN(// CatCursor-Dock · DeepSeek Harness (dsh) 状态插件（Cordis 插件，ESM）。
// 监听 agent/status、agent/created、agent/disposed，并用 ctx.get('agents').list() 初始化与心跳校准；
// 原子写入 <dsh home>/run/status-<pid>.json（payload: {pid, ts, busy, running, total, agents}），
// 心跳约 1 秒一次；插件卸载时清理定时器与状态文件。
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

export const name = 'catcursor-dock-status';

export function apply(ctx, config = {}) {
  const cfg = config || {};
  const dshHome =
    cfg.dshDir ||
    process.env.CATCURSOR_DOCK_DSH_DIR ||
    process.env.DSH_HOME ||
    path.join(os.homedir(), '.dsh');
  const runDir = cfg.runDir || process.env.CATCURSOR_DOCK_DSH_RUN_DIR || path.join(dshHome, 'run');
  const heartbeatMs = Number.isFinite(cfg.heartbeatMs) && cfg.heartbeatMs > 0 ? cfg.heartbeatMs : 1000;
  const pid = process.pid;
  const statusFile = path.join(runDir, `status-${pid}.json`);
  const agents = new Map();

  function registry() {
    try {
      if (typeof ctx.get === 'function') return ctx.get('agents');
      return ctx.agents;
    } catch {
      return null;
    }
  }

  function absorb(agent) {
    if (!agent || agent.id == null) return;
    agents.set(String(agent.id), agent.status === 'running' ? 'running' : 'idle');
  }

  function syncFromRegistry() {
    const reg = registry();
    if (!reg || typeof reg.list !== 'function') return;
    try {
      const list = reg.list();
      if (!Array.isArray(list)) return;
      for (const agent of list) absorb(agent);
    } catch {
      // 注册表暂不可用时保持事件维护的状态。
    }
  }

  function writeStatus() {
    try {
      const list = [...agents.entries()].map(([id, status]) => ({ id, status }));
      const running = list.filter((a) => a.status === 'running').length;
      const payload = JSON.stringify({
        pid,
        ts: Date.now(),
        busy: running > 0,
        running,
        total: list.length,
        agents: list,
      });
      fs.mkdirSync(runDir, { recursive: true });
      const tmp = `${statusFile}.${pid}.${Math.random().toString(36).slice(2)}.tmp`;
      fs.writeFileSync(tmp, payload + '\n');
      fs.renameSync(tmp, statusFile);
    } catch {
      // 写入失败不影响 dsh 本体。
    }
  }

  ctx.effect(() => {
    syncFromRegistry();
    writeStatus();
    const timer = setInterval(() => {
      syncFromRegistry();
      writeStatus();
    }, heartbeatMs);
    if (typeof timer.unref === 'function') timer.unref();
    return () => {
      clearInterval(timer);
      try {
        fs.unlinkSync(statusFile);
      } catch {
        // 已不存在时忽略。
      }
    };
  });

  if (typeof ctx.on === 'function') {
    ctx.on('agent/status', (payload) => {
      const agent = payload && payload.agent;
      if (agent && agent.id != null) {
        agents.set(String(agent.id), payload.status === 'running' ? 'running' : 'idle');
      }
      writeStatus();
    });
    ctx.on('agent/created', (payload) => {
      absorb(payload && payload.agent);
      writeStatus();
    });
    ctx.on('agent/disposed', (payload) => {
      const agent = payload && payload.agent;
      if (agent && agent.id != null) agents.delete(String(agent.id));
      writeStatus();
    });
  }
}

export default { name, apply };
)DSHPLUGIN"