import { expect, test } from 'bun:test';
import type { ExtensionAPI } from '@oh-my-pi/pi-coding-agent';
import { registerActivity } from './activity';
import { activityPayload, flowLabel, formatFlowLabel, questionTitle } from './session';

// Drive the OMP handlers with an explicit timer and controllable transport.
// No wall clock, board, env changes, session files or real project names.
function fixture() {
  type Handler = (event: unknown, ctx: unknown) => unknown;
  const handlers = new Map<string, Handler>(), timers = new Set<() => void>();
  const writes: {state: string; done: PromiseWithResolvers<void>}[] = [];
  const ctx = {
    cwd: '/private/path/项目', agent: {kind: 'main'},
    setInterval(tick: () => void, ms: number) { expect(ms).toBe(5000); timers.add(tick); return tick; },
    clearTimer(tick: () => void) { expect(timers.delete(tick)).toBe(true); },
  };
  registerActivity({on(name: string, handler: Handler) { handlers.set(name, handler); }} as unknown as ExtensionAPI, state => {
    const done = Promise.withResolvers<void>();
    writes.push({state, done}); return done.promise;
  });
  return { timers, writes, states: () => writes.map(w => w.state), emit(type: string, kind = 'main') {
    // Hooks must never return the promise for a blocked transport.
    expect(handlers.get(type)!({type, messages: [{text:'private'}]}, {...ctx, agent:{kind}})).toBeUndefined();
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

test('label fits in 32 UTF-8 bytes with session suffix; parent directories never reach board', () => {
  const id = 'f00baa57-1111-4111-a111-111111111111';
  expect(formatFlowLabel('/home/private/' + '题'.repeat(20), id)).toBe('题'.repeat(8)+'-f00baa');
  expect(formatFlowLabel('C:\\private\\team\n\x1b项目', id)).toBe('team 项目-f00baa');
  expect(formatFlowLabel('\x00\n', id)).toBe('OMP-f00baa');
  const work = activityPayload('working');
  expect(work).toMatch(/^[a-f0-9-]{36} working /);
  expect(activityPayload('idle')).toBe(work.replace(' working ', ' idle '));
  expect(work).toEndWith(` working ${flowLabel()}`);
  expect(questionTitle('继续？')).toBe(`[${flowLabel()}] 继续？`);
  expect(() => questionTitle('题'.repeat(53))).toThrow('fit');
});
