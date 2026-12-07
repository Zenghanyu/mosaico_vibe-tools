"""Usage: python3 scripts/omp-usb.py /path/to/esp-mosaico-vibe [OMP args]."""
import json
import os
from pathlib import Path
import subprocess
import sys


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    workspace = Path(sys.argv[1]).resolve(strict=True)
    project = workspace / 'projects/omp_reply'
    py = os.environ.get('MOSAICO_PYTHON', sys.executable)
    args = [py, str(workspace / 'mosaico.py'), 'iris', 'device-status', '--project', str(project), '--json']
    if device := os.environ.get('MOSAICO_DEVICE_ID'):
        args.extend(['--device-id', device])
    data = json.loads(subprocess.check_output(args, cwd=workspace, timeout=30))
    board = data['device']
    if (not data.get('ok') or board.get('stale') is not False or
            board.get('firmware_mode') != 'normal' or board.get('project_name') not in ('omp_reply', 'omp_vision') or
            not board.get('device_id') or board['device_id'] != data['device_id']):
        raise SystemExit('Connect a live USB board running omp_reply or omp_vision; no OMP session was started.')
    env = dict(os.environ, MOSAICO_WORKSPACE=str(workspace), MOSAICO_DEVICE_ID=board['device_id'], MOSAICO_PYTHON=py)
    if board['project_name'] == 'omp_vision':
        env.setdefault('MOSAICO_GESTURES', '1')
    ext = Path(__file__).resolve().parents[1] / 'host/extension.ts'
    os.execvpe('omp', ['omp', '-e', str(ext), *sys.argv[2:]], env)


if __name__ == '__main__':
    main()
