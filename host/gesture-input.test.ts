import { expect, test } from 'bun:test';
import { copyFile, mkdir, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

test.each([200, 409])('scrolls independently of answering (device scroll status %i)', async status => {
  const root = await mkdtemp(join(tmpdir(), 'mosaico-scroll-'));
  const source = dirname(fileURLToPath(import.meta.url));
  try {
    const bin = join(root, 'vision', '.build', 'release');
    await mkdir(bin, {recursive:true});
    await mkdir(join(root, 'host'));
    for (const file of ['usb.ts', 'question.ts', 'session.ts', 'gesture-input.ts', 'gesture-map.ts'])
      await copyFile(join(source, file), join(root, 'host', file));
    await writeFile(join(root, 'vision', 'read_frames.py'), 'import time; time.sleep(12)\n');
    // The recognizer's synthetic events exercise the real USB watcher and its
    // subprocess lifecycle. The Python CLI below cannot access any hardware.
    await writeFile(join(bin, 'mosaico-vision'), `#!/usr/bin/env python3
import json, pathlib, time

def emit(phase, gesture):
    print(json.dumps(dict(phase=phase, gesture=gesture)), flush=True)

def wait_for_scrolls(count):
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        if pathlib.Path('scrolls').exists() and pathlib.Path('scrolls').read_text().count('\\n') >= count:
            time.sleep(.2)
            return
        time.sleep(.03)
    raise SystemExit('Missing scroll command')

emit('candidate', 'finger1')
emit('scroll', 'sideways')
emit('scroll', 'down')
emit('confirm', 'finger1')  # A scroll invalidates any pending candidate.
wait_for_scrolls(1)
emit('scroll', 'up')
wait_for_scrolls(2)
emit('candidate', 'finger2')
emit('confirm', 'finger2')
time.sleep(10)
`, {mode:0o700});
    await writeFile(join(root, 'mosaico.py'), `import base64, json, pathlib, sys
method = sys.argv[4]
body = json.loads(sys.argv[sys.argv.index('--payload')+1])
with open('calls', 'a') as f: f.write(json.dumps([method, body])+'\\n')
if method == '9':
    with open('scrolls','a') as f: f.write(str(body['index'])+'\\n')
if method == '8': pathlib.Path('reply').write_text(str(body['index']))
index = int(pathlib.Path('reply').read_text()) if method == '2' and pathlib.Path('reply').exists() else None
response = base64.b64encode(json.dumps(dict(status=${status} if method=='9' else 200, index=index)).encode()).decode()
print(json.dumps(dict(device_id='a'*32, status='succeeded', response=dict(payload_base64=response))))
`);
    const child = Bun.spawn([process.execPath, '-e', `import {watchUsb} from './host/usb';
      if (await watchUsb(process.cwd(),'Pick one',['A','B'],AbortSignal.timeout(7000)) !== 1) process.exit(1);`],
      {cwd:root, stdout:'ignore', stderr:'pipe', env:{PATH:process.env.PATH, MOSAICO_DEVICE_ID:'a'.repeat(32), MOSAICO_GESTURES:'1', MOSAICO_PYTHON:'python3'}});
    const errors = await new Response(child.stderr).text();
    expect(await child.exited, errors).toBe(0);
    const calls = (await readFile(join(root,'calls'),'utf8')).trim().split('\n').map(line => JSON.parse(line));
    const id = calls[0][1].id;
    const commands = calls.filter(([m]) => ['8','9'].includes(m));
    const session = commands[0][1].session;
    expect(session).toMatch(/^[0-9a-f]{32}$/);
    expect(commands).toEqual([['9',{id,index:1,session}],['9',{id,index:0,session}],['8',{id,index:1,session}]]);
    expect(calls.at(-1)).toEqual(['3',{id}]);
  } finally { await rm(root, {recursive:true, force:true}); }
}, 10000);
