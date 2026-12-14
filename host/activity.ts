import type { ExtensionAPI } from '@oh-my-pi/pi-coding-agent';
import { type Activity, setFlowTopic } from './session';

type Publish = (state: Activity, signal: AbortSignal) => Promise<void>;
type TodoResult = {details?: {phases?: {tasks: {status: string; content: string}[]}[]}};

// One lane per main session. Do not cancel an in-flight write on a transition:
// it could already be at the board. Keep only the latest unsent lease update.
export function registerActivity(pi: ExtensionAPI, publish: Publish) {
  let stopRenewal: (() => void) | undefined;
  let pending: Activity | undefined;
  let sending = false;
  let closed = false;
  let taskTopic: string | undefined;
  let unfinished = false;
  const refreshTopic = () => setFlowTopic(taskTopic, pi.getSessionName());
  function syncTodoFromSession(ctx: {sessionManager?: {getTodoPhases?: () => {tasks: {status: string; content: string}[]}[]}}) {
    const phases = ctx.sessionManager?.getTodoPhases?.();
    if (!phases) return;
    unfinished = phases.some(p => p.tasks.some(t => t.status === 'pending' || t.status === 'in_progress'));
    taskTopic = phases.find(p => p.tasks.some(t => t.status === 'in_progress'))
      ?.tasks.find(t => t.status === 'in_progress')?.content;
    refreshTopic();
  }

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

  pi.on('tool_execution_end', (event, ctx) => {
    if (ctx.agent.kind !== 'main' || closed || event.toolName !== 'todo' || event.isError) return;
    const phases = (event.result as TodoResult | undefined)?.details?.phases;
    if (!phases) return;
    unfinished = phases.some(p => p.tasks.some(t => t.status === 'pending' || t.status === 'in_progress'));
    taskTopic = phases.find(p => p.tasks.some(t => t.status === 'in_progress'))
      ?.tasks.find(t => t.status === 'in_progress')?.content;
    if (refreshTopic() && stopRenewal) void enqueue('working');
  });
  pi.on('session_switch', (_event, ctx) => {
    if (ctx.agent.kind !== 'main') return;
    taskTopic = undefined;
    unfinished = false;
    syncTodoFromSession(ctx);
    refreshTopic();
  });
  pi.on('agent_start', (_event, ctx) => {
    if (ctx.agent.kind !== 'main' || closed || stopRenewal) return;
    syncTodoFromSession(ctx);
    refreshTopic();
    const timer = ctx.setInterval(() => {
      if (stopRenewal !== stop) return;
      refreshTopic();
      void enqueue('working');
    }, 5000);
    const stop = () => ctx.clearTimer(timer);
    stopRenewal = stop;
    void enqueue('working');
  });
  function end(state: 'idle' | 'done') {
    if (!stopRenewal) return;
    stopRenewal();
    stopRenewal = undefined;
    void enqueue(state);
  }
  pi.on('agent_end', (event, ctx) => {
    if (ctx.agent.kind !== 'main' || event.willContinue || event.awaitingAsyncWork) return;
    const last = event.messages.at(-1);
    end(!unfinished && last?.role === 'assistant' && last.stopReason === 'stop' ? 'done' : 'idle');
  });
  pi.on('session_shutdown', (_event, ctx) => {
    if (ctx.agent.kind !== 'main') return;
    closed = true;
    end('idle');
  });
}
