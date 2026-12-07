import { createHmac } from 'node:crypto';
import { test, expect } from 'bun:test';
import { publishPairedActivity, watchPaired } from './transport';
import { activityPayload } from './session';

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

test('every heartbeat requires a fresh proof before the raw scoped lease is disclosed', async () => {
  const nonces = new Set<string>(), writes: string[] = [];
  const server = Bun.serve({hostname:'127.0.0.1', port:0, async fetch(req) {
    const {pathname, searchParams} = new URL(req.url);
    if (pathname === '/pair' && req.method === 'GET') {
      const nonce = searchParams.get('nonce')!;
      nonces.add(nonce);
      return Response.json({proof:createHmac('sha256','fixture').update(nonce).digest('hex')});
    }
    if (pathname !== '/activity' || req.method !== 'PUT' || req.headers.get('content-type') !== 'text/plain')
      return new Response(null, {status:400});
    writes.push(await req.text()); return Response.json({});
  }});
  try {
    const publish = (key: string, state: 'working' | 'idle') => publishPairedActivity(server.url.origin, key, state, new AbortController().signal);
    await publish('fixture', 'working');
    await expect(publish('wrong', 'working')).rejects.toThrow('pairing');
    await publish('fixture', 'idle');
    expect(nonces.size).toBe(3);
    expect(writes).toEqual([activityPayload('working'), activityPayload('idle')]);
  } finally { server.stop(true); }
});

for (const conflict of [false, true]) test(conflict ? '409 never removes someone else’s question' : 'full queue retries and cleans only its admitted UUID', async () => {
  const ops: string[] = [], puts: string[] = [];
  const server = Bun.serve({hostname:'127.0.0.1', port:0, async fetch(req) {
    const {pathname, searchParams} = new URL(req.url);
    if (pathname === '/pair')
      return Response.json({proof:createHmac('sha256','fixture').update(searchParams.get('nonce')!).digest('hex')});
    if (req.method === 'PUT') {
      puts.push(await req.text());
      return Response.json({}, {status:conflict ? 409 : puts.length === 1 ? 429 : 200});
    }
    ops.push(`${req.method} ${pathname}?id=${searchParams.get('id')}`);
    return Response.json({index:1});
  }});
  try {
    const result = watchPaired(server.url.origin, 'fixture', '哪个？', ['甲', '乙'], new AbortController().signal, 1);
    if (conflict) {
      await expect(result).rejects.toThrow('409'); expect(puts).toHaveLength(1); expect(ops).toEqual([]);
    } else {
      expect(await result).toBe(1);
      const id = JSON.parse(puts[0]!).id;
      expect(puts).toEqual([puts[0], puts[0]]);
      expect(ops).toEqual([`GET /answer?id=${id}`, `DELETE /question?id=${id}`]);
    }
  } finally { server.stop(true); }
});
