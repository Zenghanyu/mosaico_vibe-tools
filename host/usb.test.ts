import { expect, test } from 'bun:test';
import { mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { decodeUsb } from './usb';
const response = (status: number, index: null | number) => JSON.stringify({ ok: true, status: 'succeeded', device_id: 'board-a', response: { payload_base64: Buffer.from(JSON.stringify({status,index})).toString('base64') } });
test('wired reply belongs to selected device and current question', () => {
  expect(decodeUsb(response(200, 0), 'board-a')).toBe(0);
  expect(decodeUsb(response(200, null), 'board-a')).toBeNull();
  expect(() => decodeUsb(response(404, null), 'board-a')).toThrow();
  expect(() => decodeUsb(response(200, 0), 'board-b')).toThrow();
});

test('two OMP processes in the same project keep distinct method 4 leases and label only their own asks', async () => {
  const root = await mkdtemp(join(tmpdir(), 'mosaico-host-test-'));
  try {
    // Replace the entire Iris CLI. These children cannot target a real device.
    await writeFile(join(root, 'mosaico.py'), `import base64, json, os, sys
assert sys.argv[1:4] == ['iris', 'rpc', '0x4f4d']
method = int(sys.argv[4]); device = sys.argv[sys.argv.index('--device-id')+1]
body = sys.argv[sys.argv.index('--payload')+1]
with open(os.environ['TRACE'], 'a') as f: f.write(json.dumps([method, body])+'\\n')
reply = base64.b64encode(json.dumps({'status':200, 'index':0 if method==2 else None}).encode()).decode()
print(json.dumps({'device_id':device, 'status':'succeeded', 'response':{'payload_base64':reply}}))
`);
    const modulePath = import.meta.resolve('./transport.ts');
    const script = `import { publishActivity, watchDevice } from ${JSON.stringify(modulePath)};
      const signal = new AbortController().signal;
      await publishActivity('working', signal);
      await watchDevice('继续？', ['甲', '乙'], signal);
      await publishActivity('idle', signal);`;
    async function session(trace: string) {
      const proc = Bun.spawn([process.execPath, '-e', script], {cwd:root, stdout:'ignore', stderr:'pipe', env:{
        PATH:process.env.PATH, MOSAICO_PYTHON:'python3', MOSAICO_WORKSPACE:root,
        MOSAICO_DEVICE_ID:'test-board', MOSAICO_FLOW_NAME:'/private/项目', MOSAICO_GESTURES:'0', TRACE:join(root, trace),
      }});
      const errors = await new Response(proc.stderr).text();
      expect(await proc.exited, errors).toBe(0);
      const calls: [number, string][] = (await readFile(join(root, trace), 'utf8')).trimEnd().split('\n').map(line => JSON.parse(line));
      expect(calls.map(([m]) => m)).toEqual([4, 1, 2, 3, 4]);
      const [id, state, label] = calls[0]![1].split(' ');
      expect(state).toBe('working'); expect(label).toBe(`项目-${id!.slice(0,6)}`);
      expect(calls[4]![1]).toBe(`${id} idle ${label}`);
      const q = JSON.parse(calls[1]![1]);
      expect(q.title).toBe(`[${label}] 继续？`); expect(q.id).not.toBe(id);
      expect(calls.slice(2,4).map(([,body]) => JSON.parse(body))).toEqual([{id:q.id},{id:q.id}]);
      return id;
    }
    const [a,b] = await Promise.all([session('a'), session('b')]);
    expect(a).not.toBe(b);
  } finally { await rm(root, {recursive:true, force:true}); }
});
