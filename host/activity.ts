import type { ExtensionAPI } from '@oh-my-pi/pi-coding-agent';
import { type Activity, flowLabel } from './session';

type Publish = (state: Activity, signal: AbortSignal) => Promise<void>;

// One lane per main session. Do not cancel an in-flight write on a transition:
// it could already be at the board. Keep only the latest unsent lease update.
export function registerActivity(pi: ExtensionAPI, publish: Publish) {
  let stopRenewal: (() => void) | undefined;
  let pending: Activity | undefined;
  let sending = false;
  let closed = false;

  async function enqueue(state: Activity) {
    pending = state;
    if (sending) return;
    sending = true;
    try {
      while (pending) {
        const next: Activity = pending;
        pending = undefined;
        try { await publish(next, AbortSignal.timeout(4000)); }
        catch { /* Optional indicator. Next working tick retries; lost idle expires on device. */ }
      }
    } finally {
      sending = false;
    }
  }

  pi.on('agent_start', (_event, ctx) => {
    if (ctx.agent.kind !== 'main' || closed || stopRenewal) return;
    flowLabel(ctx.cwd);
    const timer = ctx.setInterval(() => { if (stopRenewal === stop) void enqueue('working'); }, 5000);
    const stop = () => ctx.clearTimer(timer);
    stopRenewal = stop;
    void enqueue('working');
  });
  function end() {
    if (!stopRenewal) return;
    stopRenewal();
    stopRenewal = undefined;
    void enqueue('idle');
  }
  pi.on('agent_end', (_event, ctx) => { if (ctx.agent.kind === 'main') end(); });
  pi.on('session_shutdown', (_event, ctx) => {
    if (ctx.agent.kind !== 'main') return;
    closed = true;
    end();
  });
}
