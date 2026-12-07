"""Physical USB smoke test. Requires MOSAICO_WORKSPACE, MOSAICO_DEVICE_ID and MOSAICO_PYTHON."""
import asyncio
import json
import os
from pathlib import Path
import shutil
import tempfile


async def run(root, cli):
    host = Path(__file__).resolve().parent
    (root/'node_modules').symlink_to(next(p for p in Path(cli).resolve().parents if p.name == 'node_modules'))
    provider = root/'offline-provider.ts'
    shutil.copyfile(host/'tests/offline-provider.ts', provider)
    env = {k: os.environ[k] for k in ('HOME','PATH','MOSAICO_WORKSPACE','MOSAICO_DEVICE_ID','MOSAICO_PYTHON')}
    for k in ('MOSAICO_GESTURES', 'MOSAICO_VISION_PYTHON', 'MOSAICO_FLOW_NAME', 'MOSAICO_GESTURE_DIAG'):
        if k in os.environ:
            env[k] = os.environ[k]
    env.update(PI_CODING_AGENT_DIR=str(root/'omp-state'), OPENAI_API_KEY='offline-placeholder-not-a-key')
    proc = await asyncio.create_subprocess_exec(cli, '--mode', 'rpc-ui', '--offline', '--no-extensions', '--no-session', '--no-lsp', '--no-pty', '--no-rules', '--no-context-files', '--no-skills', '--tools', 'ask', '--model', 'openai/gpt-4.1', '-e', str(host/'extension.ts'), '-e', str(provider), cwd=root, env=env, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, limit=2**21)
    value = None
    dismissed = False
    try:
        while line := await proc.stdout.readline():
            event = json.loads(line)
            kind = event['type']
            if kind == 'ready':
                proc.stdin.write(b'{"type":"set_model","id":"model","provider":"offline-probe","modelId":"probe"}\n')
            elif event.get('id') == 'model' and event.get('success'):
                proc.stdin.write(b'{"type":"prompt","id":"demo","message":"/mosaico-test"}\n')
            elif kind == 'extension_ui_request':
                if event.get('method') == 'form': print('OMP waiting. Tap a city on the board (no response will be sent from this script).', flush=True)
                if event.get('method') == 'cancel': dismissed = True
            elif kind == 'tool_execution_end' and event.get('toolName') == 'ask':
                result = event['result']['content'][0]['text']
                value = json.loads(result.split('\n', 1)[1])['city']
            elif kind == 'agent_end':
                msg = event['messages'][-1]
                assert dismissed and value in ('ny','bj') and any(c.get('text') == f'已收到：{value}' for c in msg['content']), 'Not a verified board reply'
                print('PASS: physical board → OMP ask → same agent turn:', value, flush=True)
                return
            elif event.get('success') is False:
                raise RuntimeError(event.get('error'))
        raise RuntimeError('OMP closed without board response')
    finally:
        if proc.returncode is None: proc.kill()
        await proc.wait()


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='omp-hardware-') as tmp:
        asyncio.run(asyncio.wait_for(run(Path(tmp), shutil.which('omp')), timeout=150))
