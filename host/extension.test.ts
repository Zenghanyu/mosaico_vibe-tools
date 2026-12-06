import { describe, expect, test } from 'bun:test';
import { simpleChoice } from './choice-form';
import { registerAsk } from './extension';
import type { ExtensionAPI, ToolDefinition } from '@oh-my-pi/pi-coding-agent';
import type { watchDevice } from './transport';

const radios = `<form><fieldset><legend>选哪个？</legend>
  <label><input name='dest' type="radio" value="a" checked>甲</label>
  <label><input name='dest' type="radio" value="b"/> 乙 &amp; 丙 </label>
</fieldset></form>`;
const select = `<form><label>Select a city<select name="city"><option value="ny">New York</option><option>Boston</option></select></label></form>`;

describe('complete form projection', () => {
  test('UTF-8, a marked default, and a choice whose value is not its displayed label', () => {
    expect(simpleChoice(radios)).toEqual({ name: 'dest', title: '选哪个？', choices: [
      { value: 'a', label: '甲', display: '甲 (default)' }, { value: 'b', label: '乙 & 丙', display: '乙 & 丙' },
    ] });
    expect(simpleChoice(select)?.choices.map(c => c.value)).toEqual(['ny', 'Boston']);
  });
  for (const [kind, html] of Object.entries({
    'trailing context': radios.replace('</form>', '<p>Read this first.</p></form>'),
    'extra visible field': select.replace('</form>', '<textarea name="why"></textarea></form>'),
    'hidden field': radios.replace('</fieldset>', '<input type="hidden" name="flag" value="on"></fieldset>'),
    'multiple select': select.replace('name="city"', 'name="city" multiple'),
    'different group': radios.replace("name='dest'", 'name="other"'),
    'checkbox': radios.replace('radio', 'checkbox'),
    'booldeck': '<form><booldeck><card name="x">Ship?</card></booldeck></form>',
    'disabled option': select.replace('<option>', '<option disabled>'),
    'inline context': radios.replace('甲', '<img alt="甲" src="image">'),
    'duplicate label': select.replace('Boston', 'New York'),
    'duplicate value': select.replace('Boston', 'ny'),
    'duplicate attribute': select.replace('name="city"', 'name="city" name="oops"'),
    'ambiguous default': radios.replace('value="b"', 'checked value="b"'),
    'multiple roots': radios + select,
    'malformed': radios.replace('</legend>', ''),
    'blank title': radios.replace('选哪个？', ' '),
    'oversize title': radios.replace('选哪个？', '题'.repeat(54)),
    'oversize decorated label': radios.replace('甲', '选'.repeat(20)),
    'too many buttons': select.replace('</select>', '<option>C</option><option>D</option><option>E</option></select>'),
    'prototype field': select.replace('name="city"', 'name="__proto__"'),
    'invisible bidi override': select.replace('Boston', 'Bo\u202eston'),
  })) test(`Mac-only: ${kind}`, () => expect(simpleChoice(html)).toBeUndefined());
});

// Only the two execution channels are test doubles; no tty, device I/O or keys.
const localResult = { content: [{ type: 'text', text: 'User answers: a locally typed Other' }], details: { notes: ['local note'] } };
function harness(watch: typeof watchDevice, html = radios, outer?: AbortSignal) {
  const local = Promise.withResolvers<typeof localResult>();
  let localSignal: AbortSignal | undefined;
  let tool!: ToolDefinition;
  const arktype = Object.assign(() => ({}), { string: { describe: () => ({}) } });
  registerAsk({ arktype, registerTool(t: ToolDefinition) { tool = t; } } as unknown as ExtensionAPI, watch);
  const invokeTool = (input: unknown, opts?: { signal: AbortSignal }) => {
    expect(input).toEqual({ html });
    localSignal = opts?.signal ?? outer;
    localSignal?.addEventListener('abort', () => local.reject(new Error('local closed')), { once: true });
    return local.promise;
  };
  const result = tool.execute('call', { html }, outer, undefined, { hasUI: true, invokeTool } as never);
  return { result, local, localSignal };
}

test('valid board index returns the field VALUE and releases only this native dialog', async () => {
  const turn = new AbortController();
  const h = harness(async (title, labels, signal) => {
    expect([title, labels, signal.aborted]).toEqual(['选哪个？', ['甲 (default)', '乙 & 丙'], false]);
    return 1;
  }, radios, turn.signal);
  const result = await h.result;
  expect(result).toEqual({ content: [{ type: 'text', text: 'User answers:\n{\n  "dest": "b"\n}' }],
    details: { answers: [{ name: 'dest', question: '选哪个？', answer: '乙 & 丙' }] } });
  expect(h.localSignal?.aborted).toBe(true);
  expect(turn.signal.aborted).toBe(false);
});

test('Mac answer (including Other/notes) wins and stops the outstanding board poll', async () => {
  const board = Promise.withResolvers<number>();
  let deviceSignal!: AbortSignal;
  const h = harness((_title, _labels, signal) => { deviceSignal = signal; return board.promise; });
  h.local.resolve(localResult);
  expect(await h.result).toBe(localResult);
  expect(deviceSignal.aborted).toBe(true);
  board.resolve(1); // stale response cannot publish a second result
});

for (const mode of ['offline', 'synchronous failure', 'out of bounds', 'non-integer']) {
  test(`${mode}: keep the same already-open Mac prompt`, async () => {
    const h = harness(() => {
      if (mode === 'offline') return Promise.reject(new Error('board offline'));
      if (mode === 'synchronous failure') throw new Error('transport unavailable');
      return Promise.resolve(mode === 'out of bounds' ? 2 : 0.5);
    });
    expect(h.localSignal?.aborted).toBe(false);
    h.local.resolve(localResult);
    expect(await h.result).toBe(localResult);
  });
}

test('Esc/steering propagates native rejection and releases the board', async () => {
  const board = Promise.withResolvers<number>();
  const h = harness(() => board.promise);
  const esc = new Error('Ask tool was cancelled');
  h.local.reject(esc);
  await expect(h.result).rejects.toBe(esc);
  expect(h.localSignal?.aborted).toBe(true);
  board.resolve(0);
});

test('turn abort is not turned into a late device answer', async () => {
  const turn = new AbortController(), board = Promise.withResolvers<number>();
  const h = harness(() => board.promise, radios, turn.signal);
  turn.abort(); board.resolve(0);
  await expect(h.result).rejects.toThrow('local closed');
});

test('complex form never reaches transport and delegates unchanged', async () => {
  let sends = 0;
  const h = harness(async () => { sends++; return 0; }, '<form><input name="secret"></form>');
  h.local.resolve(localResult);
  expect(await h.result).toBe(localResult);
  expect(sends).toBe(0);
});
