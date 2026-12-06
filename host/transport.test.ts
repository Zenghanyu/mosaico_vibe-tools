import { createHmac } from 'node:crypto';
import { test, expect } from 'bun:test';
import { watchPaired } from './transport';

async function scenario(answer: number | null, mode: 'ok'|'wrong-key'|'gone'|'cancel' = 'ok') {
  let sent = false, removed = false, active = '', polls = 0;
  const ac = new AbortController();
  const server = Bun.serve({ hostname: '127.0.0.1', port: 0, async fetch(req) {
    const { pathname, searchParams } = new URL(req.url);
    if (pathname === '/pair') {
      const proof = createHmac('sha256', mode === 'wrong-key' ? 'other' : 'fixture').update(searchParams.get('nonce')!).digest('hex');
      return Response.json({proof});
    }
    if (req.method === 'PUT') {
      const data = await req.json(); active = data.id; sent = true;
      expect(data.title).toBe('哪一种？'); expect(data.options).toEqual(['甲','乙']); return Response.json({});
    }
    if (searchParams.get('id') !== active) return new Response(null, {status:404});
    if (req.method === 'DELETE') { removed = true; return Response.json({}); }
    polls++;
    if (mode === 'cancel') ac.abort();
    if (mode === 'gone') return new Response(null, {status:404});
    return Response.json({index: polls === 1 ? null : answer});
  }});
  try {
    const job = watchPaired(server.url.origin, 'fixture', '哪一种？', ['甲','乙'], ac.signal, 1);
    if (mode !== 'ok' || answer === 3) await expect(job).rejects.toThrow();
    else expect(await job).toBe(answer!);
    expect(sent).toBe(mode !== 'wrong-key'); expect(removed).toBe(sent);
  } finally { server.stop(true); }
}
test('returns a touched index, with cleanup tied to the original UUID', () => scenario(1));
test('does not disclose prompt to wrong device', () => scenario(null,'wrong-key'));
test('stale question cannot answer a different prompt', () => scenario(null,'gone'));
test('terminal cancellation retires pending device question', () => scenario(null,'cancel'));
test('out-of-range selection is never delivered to the agent', () => scenario(3));
