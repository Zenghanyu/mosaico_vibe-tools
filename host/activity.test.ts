import { expect, test } from 'bun:test';
import type { ExtensionAPI } from '@oh-my-pi/pi-coding-agent';
import { registerActivity } from './activity';
import { activityPayload, formatFlowLabel, questionTitle, setFlowTopic } from './session';

// Drive the OMP handlers with an explicit timer and controllable transport.
// No wall clock, board, env changes, session files or real project names.
function fixture() {
  type Handler = (event: unknown, ctx: unknown) => unknown;
  const handlers = new Map<string, Handler>(), timers = new Set<() => void>();
  const writes: {state: string; payload: string; done: PromiseWithResolvers<void>}[] = [];
  let sessionName: string | undefined;
  let todoPhases: {tasks: {status: string; content: string}[]}[] = [];
  const ctx = {
    cwd: '/private/path/项目', agent: {kind: 'main'},
    sessionManager: {getTodoPhases: () => todoPhases},
    setInterval(tick: () => void, ms: number) { expect(ms).toBe(5000); timers.add(tick); return tick; },
    clearTimer(tick: () => void) { expect(timers.delete(tick)).toBe(true); },
  };
  registerActivity({
    on(name: string, handler: Handler) { handlers.set(name, handler); },
    getSessionName: () => sessionName,
  } as unknown as ExtensionAPI, state => {
    const done = Promise.withResolvers<void>();
    writes.push({state, payload:activityPayload(state), done}); return done.promise;
  });
  return { timers, writes, states: () => writes.map(w => w.state),
    title(value: string) { sessionName = value; },
    todo(value: typeof todoPhases) { todoPhases = value; },
    emit(type: string, kind = 'main', fields = {}) {
    // Hooks must never return the promise for a blocked transport.
    expect(handlers.get(type)!({type, messages:[], ...fields}, {...ctx, agent:{kind}})).toBeUndefined();
  }};
}

test('one immediate working and one 5s timer; queued renewals cannot overtake end', async () => {
  const h = fixture();
  h.emit('agent_start', 'sub'); h.emit('agent_end');
  h.emit('session_shutdown', 'sub');
  expect(h.states()).toEqual([]);
  h.emit('agent_start'); h.emit('agent_start');
  expect(h.states()).toEqual(['working']); expect(h.timers.size).toBe(1);
  const tick = [...h.timers][0]!;
  h.writes[0]!.done.resolve(); await Promise.resolve();
  tick(); tick(); tick();
  h.emit('agent_end', 'sub'); expect(h.timers.size).toBe(1);
  h.emit('agent_end'); h.emit('agent_end'); tick();
  expect(h.timers.size).toBe(0); expect(h.states()).toEqual(['working','working']);
  h.writes[1]!.done.reject(new Error('disconnected')); await Promise.resolve();
  expect(h.states()).toEqual(['working','working','idle']);
  h.writes[2]!.done.resolve(); await Promise.resolve(); tick();
  expect(h.writes).toHaveLength(3);
});

test('restart supersedes unsent idle; shutdown during blocked write ends the latest lease', async () => {
  const h = fixture(); h.emit('agent_start'); const stale = [...h.timers][0]!;
  h.emit('agent_end'); h.emit('agent_start');
  h.writes[0]!.done.resolve(); await Promise.resolve();
  expect(h.states()).toEqual(['working','working']);
  h.emit('session_shutdown'); h.emit('agent_start'); h.emit('agent_end'); stale();
  h.writes[1]!.done.resolve(); await Promise.resolve();
  expect(h.states()).toEqual(['working','working','idle']); expect(h.timers.size).toBe(0);
  h.writes[2]!.done.resolve();
});

test('an active todo replaces the session title and clearing it restores the title', async () => {
  const h = fixture();
  h.title('修复摄像头');
  h.emit('agent_start');
  expect(h.writes[0]!.payload).toEndWith(' working ESP：修复摄像头');
  h.writes[0]!.done.resolve(); await Promise.resolve();
  const todo = {toolName:'todo', result:{details:{phases:[{tasks:[
    {status:'pending',content:'编译固件'}, {status:'in_progress',content:'排查首帧'},
  ]}]}}};
  h.emit('tool_execution_end', 'sub', todo);
  expect(h.writes).toHaveLength(1);
  h.emit('tool_execution_end', 'main', todo);
  expect(h.writes[1]!.payload).toEndWith(' working ESP：排查首帧');
  expect(questionTitle('要继续吗？')).toBe('[ESP：排查首帧] 要继续吗？');
  h.writes[1]!.done.resolve(); await Promise.resolve();
  h.emit('tool_execution_end','main',{toolName:'todo',result:{details:{phases:[]}}});
  expect(h.writes[2]!.payload).toEndWith(' working ESP：修复摄像头');
  h.writes[2]!.done.resolve();
});

test('only a successful terminal settle of finished work queues a completion', async () => {
  const success = {messages:[{role:'assistant', stopReason:'stop'}]};
  for (const [fields, unfinished, expected] of [
    [success, false, 'done'],
    [{messages:[{role:'assistant',stopReason:'aborted'}]}, false, 'idle'],
    [{messages:[{role:'assistant',stopReason:'error'}]}, false, 'idle'],
    [success, true, 'idle'],
  ] as const) {
    const h = fixture();
    h.emit('agent_start');
    if (unfinished) h.emit('tool_execution_end','main',{toolName:'todo',
      result:{details:{phases:[{tasks:[{status:'in_progress',content:'查日志'}]}]}}});
    h.emit('agent_end','main',{...success,willContinue:true});
    h.emit('agent_end','main',{...success,awaitingAsyncWork:true});
    expect(h.timers.size).toBe(1);
    h.emit('agent_end','main',fields);
    h.writes[0]!.done.resolve(); await Promise.resolve();
    expect(h.states()).toEqual(['working',expected]);
    expect(h.timers.size).toBe(0);
    h.emit('session_shutdown');
    h.writes[1]!.done.resolve(); await Promise.resolve();
    expect(h.writes).toHaveLength(2);
  }
});
test('resumed sessions publish their persisted in-progress todo before the first heartbeat', () => {
  const h = fixture();
  h.todo([{tasks:[{status:'in_progress',content:'排查摄像头'}]}]);
  h.emit('session_switch');
  h.emit('agent_start');
  expect(h.writes[0]!.payload).toEndWith(' working ESP：排查摄像头');
});

test('only safe task labels fit on the display and never shorten the question', () => {
  expect(formatFlowLabel('编译固件')).toBe('编译固件');
  expect(formatFlowLabel('ESP：排查摄像头')).toBe('ESP：排查摄像头');
  expect(formatFlowLabel('题'.repeat(40))).toBe('题'.repeat(35));
  for (const [source, bytes] of [['题'.repeat(36), 111], ['题'.repeat(35) + 'AB', 112]] as const) {
    setFlowTopic(source);
    for (const state of ['working', 'idle', 'done'] as const) {
      const label = activityPayload(state).split(' ' + state + ' ')[1]!;
      expect(Buffer.byteLength(label)).toBe(bytes);
    }
  }
  for (const raw of ['/tmp/private', 'x\\ny', 'API_KEY=abc', '#36adb1', 'ghp_123456789012345678901234']) {
    expect(formatFlowLabel(raw)).toBeUndefined();
  }
  setFlowTopic('ESP：排查摄像头');
  expect(questionTitle('继续吗？')).toBe('[ESP：ESP：排查摄像头] 继续吗？');
  setFlowTopic();
  expect(activityPayload('working')).toMatch(/^[a-f0-9-]{36} working ESP：处理任务$/);
  const title = '题'.repeat(53);
  expect(questionTitle(title)).toBe(title);
  expect(() => questionTitle(title+'题')).toThrow('fit');
});
