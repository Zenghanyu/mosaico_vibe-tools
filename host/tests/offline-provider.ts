// Test fixture only: script a model-issued ask using the mock backend shipped
// with OMP. Does not register or import the Mosaico extension or the ask tool.
import type { ExtensionAPI } from '@oh-my-pi/pi-coding-agent';
import { MockModel } from '@oh-my-pi/pi-ai/providers/mock';

export default function offlineProvider(pi: ExtensionAPI) {
  const model = new MockModel({ id: 'probe', provider: 'offline-probe', responses: [
    context => {
      const text = context.messages.filter(m => m.role === 'user').flatMap(m => typeof m.content === 'string'
        ? [m.content] : m.content.flatMap(c => c.type === 'text' ? [c.text] : [])).join('\n');
      const html = text.match(/Call ask once with exactly this html: (<form>[\s\S]*?<\/form>)/)?.[1];
      if (!html) throw new Error('The test command did not supply a form to the model');
      return { content: [{ type: 'toolCall', name: 'ask', arguments: { html } }] };
    },
    context => {
      const result = context.messages.findLast(m => m.role === 'toolResult' && m.toolName === 'ask');
      if (!result || result.role !== 'toolResult') throw new Error('Ask did not return to the model');
      const text = result.content.find(c => c.type === 'text')?.text ?? '';
      const value = text.match(/"city":\s*"(bj|ny)"/)?.[1];
      if (!value) throw new Error('No selected value in the ask result');
      return { content: [`已收到：${value}`] };
    },
  ] });
  pi.registerProvider('offline-probe', {
    baseUrl: 'mock://offline', apiKey: 'not-a-credential', api: 'offline-probe-stream',
    streamSimple: model.stream, models: [{ id: model.id, name: model.name, reasoning: false,
      input: ['text'], cost: model.cost, contextWindow: model.contextWindow, maxTokens: model.maxTokens }],
  });
}
