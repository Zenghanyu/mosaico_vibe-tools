import { execFile } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { join, isAbsolute } from 'node:path';
import { promisify } from 'node:util';
import { setTimeout as sleep } from 'node:timers/promises';

const run = promisify(execFile);
export function decodeUsb(text: string, device: string) {
  const envelope = JSON.parse(text);
  if (envelope.device_id !== device || envelope.status !== 'succeeded' || typeof envelope.response?.payload_base64 !== 'string') throw new Error('Unverified USB reply');
  const result = JSON.parse(Buffer.from(envelope.response.payload_base64, 'base64').toString('utf8'));
  if (result.status !== 200) throw new Error(`Board declined question: ${result.status}`);
  return result.index;
}
export async function watchUsb(workspace: string, title: string, options: string[], signal: AbortSignal): Promise<number> {
  const device = process.env.MOSAICO_DEVICE_ID;
  if (!isAbsolute(workspace) || !device) throw new Error('Explicit Mosaico workspace and Device ID required');
  const id = randomUUID();
  const project = join(workspace, 'projects', 'omp_reply');
  const rpc = async (method: string, body: object, cancel: AbortSignal) => {
    const { stdout } = await run(process.env.MOSAICO_PYTHON || 'python3', [join(workspace, 'mosaico.py'), 'iris', 'rpc', '0x4f4d', method, '--project', project, '--device-id', device, '--payload', JSON.stringify(body), '--json'], { cwd: workspace, signal: cancel, timeout: 10000, maxBuffer: 128*1024 });
    return decodeUsb(stdout, device);
  };
  try {
    await rpc('1', {id, title, options}, signal);
    for (;;) {
      const i = await rpc('2', {id}, signal);
      signal.throwIfAborted();
      if (Number.isInteger(i) && i >= 0 && i < options.length) return i;
      if (i !== null) throw new Error('Invalid USB selection');
      await sleep(500, undefined, {signal});
    }
  } finally {
    await rpc('3', {id}, AbortSignal.timeout(3000)).catch(() => {});
  }
}
