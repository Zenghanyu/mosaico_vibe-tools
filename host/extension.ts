import { readFileSync } from 'node:fs';
import { homedir } from 'node:os';
import { join } from 'node:path';
import type { ExtensionAPI } from '@oh-my-pi/pi-coding-agent';
import { simpleChoice } from './choice-form';
import { registerActivity } from './activity';
import { publishActivity, watchDevice } from './transport';

// OMP 19.4.0: re-register the same tool, then invoke *its native implementation*
// after OMP's normal approval gate. No changes to the shared UI, plan review or
// permission handlers. Even eligible calls open the original local ask immediately.
export function registerAsk(pi: ExtensionAPI, watch: typeof watchDevice) {
  const parameters = pi.arktype({ html: pi.arktype.string.describe('one HTML <form>') });
  pi.registerTool<typeof parameters>({
    name: 'ask', label: 'Ask', approval: 'read', strict: true, loadMode: 'discoverable',
    // Preserve AskTool's scheduling and lenient legacy-input path on the adapter.
    ...{ concurrency: 'exclusive' as const, lenientArgValidation: true },
    parameters,
    description: 'Ask the user to fill in one semantic HTML <form>. Ask only for material decisions. ' +
      'Use named controls; no scripts, styles or submit buttons. The result contains form values by name. ' +
      'A simple single-choice question can also be answered on a paired Mosaico: put the question in a <p> or fieldset legend, ' +
      'then 2–4 <label><input type="radio" name="same_group" value="distinct_value">Option</label> choices, ' +
      'or a named single <select> with <option> choices. Use the full form on the Mac when context, multiple fields, ' +
      'checkboxes, text, or a booldeck are needed. Never drop context just to fit the device.',
    async execute(_id, params, signal, _update, ctx) {
      const native = ctx.invokeTool;
      if (!native) throw new Error('Native OMP ask unavailable in this session');
      const form = ctx.hasUI ? simpleChoice(params?.html) : undefined;
      if (!form || signal?.aborted) return native(params);

      const lifetime = new AbortController();
      const live = signal ? AbortSignal.any([signal, lifetime.signal]) : lifetime.signal;
      try {
        // Native retains its own timeout/defaults, Other, attachments, steering,
        // validation, and Esc behavior. Local cancellation is a result, not a
        // reason to keep waiting for the board. Losing the board is the reverse.
        const local = native(params, { signal: live });
        const device = (async () => {
          let index: number;
          try { index = await watch(form.title, form.choices.map(c => c.display), live); }
          catch { return local; } // offline, not paired, busy, or aborted
          if (live.aborted || !Number.isInteger(index) || index < 0 || index >= form.choices.length) return local;
          const { label, value } = form.choices[index]!;
          return {
            content: [{ type: 'text' as const, text: `User answers:\n${JSON.stringify({ [form.name]: value }, null, 2)}` }],
            details: { answers: [{ name: form.name, question: form.title, answer: label }] },
          };
        })();
        return await Promise.race([local, device]);
      } finally {
        // A device answer dismisses *only* this delegated dialog, not the turn.
        // On local submit/Esc/timeout/error this releases the watch instead.
        lifetime.abort();
      }
    },
  });
}

export default function mosaico(pi: ExtensionAPI) {
  // An explicit launch profile wins. Ordinary OMP sessions can reuse this
  // user's paired USB board without a synchronous hardware probe on startup.
  if (!process.env.MOSAICO_WORKSPACE) {
    try {
      const profile = JSON.parse(readFileSync(join(homedir(), '.config/omp-mosaico-reply/auto-usb.json'), 'utf8'));
      if (/^[0-9a-f]{32}$/i.test(profile.MOSAICO_DEVICE_ID) && typeof profile.MOSAICO_WORKSPACE === 'string') {
        for (const key of ['MOSAICO_WORKSPACE','MOSAICO_DEVICE_ID','MOSAICO_PYTHON','MOSAICO_GESTURES','MOSAICO_VISION_PYTHON']) {
          if (process.env[key] === undefined && typeof profile[key] === 'string') process.env[key] = profile[key];
        }
      }
    } catch { /* No local USB profile: retain the existing transport defaults. */ }
  }
  registerAsk(pi, watchDevice);
  registerActivity(pi, publishActivity);
  pi.registerCommand('mosaico-test', {
    description: 'Test Mosaico with a real two-choice ask (uses a model turn)',
    async handler(_args, ctx) {
      if (!ctx.isIdle()) {
        ctx.ui.notify('请在当前任务结束后运行 /mosaico-test。', 'warning');
        return;
      }
      const html = '<form><label>选择城市<select name="city"><option value="ny">纽约</option><option value="bj">北京</option></select></label></form>';
      // A command has no same-tool delegation context in OMP 19.4.0. Ask the
      // agent to issue a normal tool call, rather than calling the board directly.
      ctx.ui.notify('正在测试真实 ask（使用模型轮次）；请在设备或 Mac 上选择。', 'info');
      await pi.sendUserMessage(`Call ask once with exactly this html: ${html}\nAfter it returns, acknowledge the selected city in Chinese in the terminal. If cancelled or unanswered, do not infer a choice.`);
    },
  });
}
