#!/usr/bin/env python3
"""macOS: run `python3 host/verify-extension.py` with Bun and omp 19.4.0 on PATH."""
import asyncio
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


async def exercise(cmd, cwd, env, simulated_board):
    # Stdio is the documented JSON RPC API. No terminal or model service.
    proc = await asyncio.create_subprocess_exec(*cmd, cwd=cwd, env=env,
        stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
        stderr=asyncio.subprocess.PIPE, limit=2**21)
    def send(**packet):
        proc.stdin.write((json.dumps(packet) + '\n').encode())
    form_id = None
    dismissed = answered = False
    value, label = ('ny', '纽约') if simulated_board else ('bj', '北京')
    try:
        while line := await proc.stdout.readline():
            event = json.loads(line)
            kind = event['type']
            if kind == 'ready':
                send(type='get_state', id='inspect')
            elif event.get('id') == 'inspect':
                tools = [t for t in event['data']['dumpTools'] if t['name'] == 'ask']
                assert len(tools) == 1 and 'paired Mosaico' in tools[0]['description'], 'Extension did not own active ask'
                assert tools[0]['parameters']['properties']['html']['type'] == 'string'
                send(type='set_model', id='model', provider='offline-probe', modelId='probe')
            elif event.get('id') == 'model':
                assert event.get('success'), event
                send(type='prompt', id='run', message='/mosaico-test')
            elif kind == 'extension_ui_request' and event.get('method') == 'form':
                assert '选择城市' in event['html'] and form_id is None
                form_id = event['id']
                if not simulated_board:
                    send(type='extension_ui_response', id=form_id, data={'city': value})
            elif kind == 'extension_ui_request' and event.get('method') == 'cancel':
                assert event['targetId'] == form_id
                dismissed = True
            elif kind == 'tool_execution_end' and event.get('toolName') == 'ask':
                assert form_id and not answered and not event.get('isError'), event
                result = event['result']
                assert json.loads(result['content'][0]['text'].split('\n', 1)[1]) == {'city': value}, result
                assert result['details']['answers'] == [{'name': 'city', 'question': '选择城市', 'answer': label}], result
                answered = True
            elif kind == 'agent_end':
                assert answered and dismissed == simulated_board, 'Ask did not settle exactly once as expected'
                reply = event['messages'][-1]
                assert reply['role'] == 'assistant' and reply['stopReason'] == 'stop', reply
                assert any(c.get('text') == f'已收到：{value}' for c in reply['content']), reply
                if simulated_board:
                    # The RPC end event and the extension notification have separate
                    # delivery queues. Wait for the fixture, not a delay or process exit.
                    states = []
                    while line := await proc.stderr.readline():
                        if line.startswith(b'probe-activity:'):
                            states.append(line.strip().split(b':', 1)[1])
                            if states[-1] == b'done':
                                break
                    assert states[-1:] == [b'done'] and set(states[:-1]) == {b'working'}, states
                return
            elif (kind == 'prompt_result' and event.get('status') != 'completed') or event.get('success') is False:
                raise RuntimeError(f'No successful ask: {event}')
        raise RuntimeError((await proc.stderr.read()).decode()[-2000:] or 'CLI closed before ask')
    finally:
        if proc.returncode is None:
            proc.kill()
        await proc.wait()


def main():
    cli, bun = (shutil.which(cmd) for cmd in ('omp', 'bun'))
    if not cli or not bun:
        raise SystemExit('Need installed omp 19.4.0 and bun on PATH')
    extension = Path(__file__).resolve().with_name('extension.ts')
    with tempfile.TemporaryDirectory(prefix='omp-mosaico-smoke-') as tmp:
        root = Path(tmp).resolve()
        for d in ('home', 'work', 'tmp'):
            (root / d).mkdir()
        # --offline is NOT a firewall. Require a real OS network deny; pass no
        # credentials or inherited OMP/Bun config and explicitly isolate state.
        policy = '(version 1)(allow default)(deny network*)(deny file-write* (subpath %s))' % json.dumps(str(Path.home().resolve()))
        base = ['/usr/bin/sandbox-exec', '-p', policy, cli]
        env = {'PATH': f'{Path(bun).parent}:/usr/bin:/bin:/usr/sbin:/sbin',
               'HOME': str(root / 'home'), 'TMPDIR': str(root / 'tmp'),
               'PI_CODING_AGENT_DIR': str(root / 'home/.omp/agent'), 'CI': '1',
               'OPENAI_API_KEY': 'offline-placeholder-not-a-key'}
        version = subprocess.run([*base, '--version'], cwd=root / 'work', env=env,
                                 check=True, text=True, capture_output=True, timeout=10).stdout.strip()
        if version.split('/')[-1] != '19.4.0':
            raise ValueError(f'Expected OMP 19.4.0, got {version!r}')
        flags = ['--mode', 'rpc-ui', '--offline', '--no-extensions', '--no-session', '--no-lsp',
                 '--no-pty', '--no-skills', '--no-rules', '--no-context-files', '--tools', 'ask',
                 '--model', 'openai/gpt-4.1']
        # Resolve the shipped mock provider from the installed OMP (no package install).
        modules = next(p for p in Path(cli).resolve().parents if p.name == 'node_modules')
        (root / 'node_modules').symlink_to(modules, target_is_directory=True)
        provider = root / 'offline-provider.ts'
        shutil.copyfile(extension.parent / 'tests/offline-provider.ts', provider)
        sim = root / 'sim'
        sim.mkdir()
        shutil.copy2(extension, sim / extension.name)
        shutil.copy2(extension.with_name('choice-form.ts'), sim / 'choice-form.ts')
        shutil.copy2(extension.with_name('activity.ts'), sim / 'activity.ts')
        shutil.copy2(extension.with_name('session.ts'), sim / 'session.ts')
        # Only the second run substitutes device I/O. The real native dialog,
        # tool runner, assistant turn, and extension logic run in both cases.
        (sim / 'transport.ts').write_text(
            'import { writeSync } from "node:fs";\n'
            'export async function publishActivity(state) { writeSync(2, "probe-activity:" + state + "\\n"); }\n'
            'export async function watchDevice() { return 0; }\n')
        for entry in (extension, sim / extension.name):
            simulated = entry != extension
            cmd = [*base, *flags, '-e', str(entry), '-e', str(provider)]
            asyncio.run(asyncio.wait_for(exercise(cmd, root / 'work', env, simulated), 20))
            route = 'simulated button 0 → 纽约 (city=ny); native dialog dismissed' if simulated else 'actual extension, no board → local 北京 (city=bj)'
            print(f'PASS: {version} /mosaico-test → native ask; {route}; turn continued.')


if __name__ == '__main__':
    main()
