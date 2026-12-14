import { startGestureInput } from './gesture-input';
import { BoardStatus, watchQuestion } from './question';
import { type Activity, activityPayload } from './session';
import { execFile } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { join, isAbsolute } from 'node:path';
import { promisify } from 'node:util';

const run = promisify(execFile);
export function decodeUsb(text: string, device: string) {
  const envelope = JSON.parse(text);
  if (envelope.device_id !== device || envelope.status !== 'succeeded' || typeof envelope.response?.payload_base64 !== 'string') throw new Error('Unverified USB reply');
  const result = JSON.parse(Buffer.from(envelope.response.payload_base64, 'base64').toString('utf8'));
  if (result.status !== 200) throw new BoardStatus(result.status);
  return result.index;
}
function usbRpc(workspace: string, device: string | undefined) {
  if (!isAbsolute(workspace) || !device) throw new Error('Explicit Mosaico workspace and Device ID required');
  const project = join(workspace, 'projects', 'omp_reply');
  return async (method: string, payload: string, signal: AbortSignal, deadlineMs = 3000) => {
    const args = [join(workspace, 'mosaico.py'), 'iris', 'rpc', '0x4f4d', method,
      '--project', project, '--device-id', device, '--payload', payload, '--deadline-ms', String(deadlineMs), '--json'];
    const { stdout } = await run(process.env.MOSAICO_PYTHON || 'python3', args,
      {cwd: workspace, signal, timeout: 10000, maxBuffer: 128*1024});
    return decodeUsb(stdout, device);
  };
}

export async function publishUsbActivity(workspace: string, state: Activity, signal: AbortSignal): Promise<void> {
  await usbRpc(workspace, process.env.MOSAICO_DEVICE_ID)('4', activityPayload(state), signal, 1500);
}

export async function watchUsb(workspace: string, title: string, options: string[], signal: AbortSignal): Promise<number> {
  const device = process.env.MOSAICO_DEVICE_ID;
  if (!device) throw new Error('Explicit Device ID required');
  const rpc = usbRpc(workspace, device);
  const id = randomUUID();
  const query = JSON.stringify({id});
  const payload = JSON.stringify({id, title, options});
  return watchQuestion({
    put: () => rpc('1', payload, signal),
    poll: () => rpc('2', query, signal),
    clear: () => rpc('3', query, AbortSignal.timeout(3000)),
    onAdmitted: () => startGestureInput(id, device, options, signal,
      (index, session) => rpc('8', JSON.stringify({id, index, session}), signal),
      (direction, session, cancel) => rpc('9', JSON.stringify({id, index: direction === 'up' ? 0 : 1, session}), cancel)),
  }, options.length, signal, 500);
}
