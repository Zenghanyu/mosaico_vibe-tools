import { type Activity, activityPayload, questionTitle } from './session';
import { BoardStatus, watchQuestion } from './question';
import { publishUsbActivity, watchUsb } from './usb';
import { createHmac, randomUUID, timingSafeEqual } from 'node:crypto';
import { readFile, stat } from 'node:fs/promises';
import { request } from 'node:http';
import { homedir } from 'node:os';
import { join } from 'node:path';

const keyPath = join(homedir(), '.config', 'omp-mosaico-reply', 'pair-key');
const base = 'http://192.168.4.1'; // Direct to the SoftAP, never via a system HTTP proxy.

async function exchange(origin: string, method: string, path: string, signal: AbortSignal, body?: string, contentType = 'application/json') {
  const deadline = AbortSignal.any([signal, AbortSignal.timeout(1800)]);
  const { promise, resolve, reject } = Promise.withResolvers<string>();
  const req = request(new URL(path, origin), {
    method, signal: deadline, agent: false,
    headers: body ? { 'Content-Type': contentType, 'Content-Length': Buffer.byteLength(body) } : {},
  }, res => {
    if (res.statusCode !== 200) {
      res.destroy(); reject(new BoardStatus(res.statusCode ?? 0)); return;
    }
    const parts: Buffer[] = []; let size = 0;
    res.on('error', reject);
    res.on('data', (chunk: Buffer) => {
      size += chunk.length;
      if (size > 512) res.destroy(new Error('Oversized device reply'));
      else parts.push(chunk);
    });
    res.on('end', () => resolve(Buffer.concat(parts).toString('utf8')));
  });
  req.on('error', reject); req.end(body);
  return promise;
}

async function verifyPair(origin: string, key: string, signal: AbortSignal) {
  const nonce = randomUUID();
  const { proof } = JSON.parse(await exchange(origin, 'GET', `/pair?nonce=${nonce}`, signal));
  const expected = createHmac('sha256', key).update(nonce).digest();
  if (typeof proof !== 'string' || !/^[a-f0-9]{64}$/.test(proof) || !timingSafeEqual(expected, Buffer.from(proof, 'hex')))
    throw new Error('Board did not prove pairing');
}

export async function publishPairedActivity(origin: string, key: string, state: Activity, signal: AbortSignal) {
  await verifyPair(origin, key, signal);
  await exchange(origin, 'PUT', '/activity', signal, activityPayload(state), 'text/plain');
}

export async function watchPaired(origin: string, key: string, title: string, options: string[], signal: AbortSignal, interval = 300): Promise<number> {
  if (!title.trim() || Buffer.byteLength(title) > 160 || options.length < 2 || options.length > 4 ||
      options.some(x => !x.trim() || Buffer.byteLength(x) > 64 || x.includes('\0')) || title.includes('\0') || new Set(options).size !== options.length)
    throw new Error('Question cannot be represented on device');
  const id = randomUUID();
  const query = `?id=${id}`;
  const payload = JSON.stringify({ id, title, options });
  return watchQuestion({
    verify: () => verifyPair(origin, key, signal),
    put: () => exchange(origin, 'PUT', '/question', signal, payload),
    poll: async () => JSON.parse(await exchange(origin, 'GET', `/answer${query}`, signal)).index,
    clear: () => exchange(origin, 'DELETE', `/question${query}`, AbortSignal.timeout(600)),
  }, options.length, signal, interval);
}

async function pairingKey(signal: AbortSignal) {
  const meta = await stat(keyPath);
  if (!meta.isFile() || (meta.mode & 0o077) || meta.size > 65) throw new Error('Pairing file must be private (0600)');
  const key = (await readFile(keyPath, {encoding: 'utf8', signal})).trimEnd();
  if (!/^[\x21-\x7e]{8,63}$/.test(key)) throw new Error('Invalid pairing key');
  signal.throwIfAborted();
  return key;
}

export async function publishActivity(state: Activity, signal: AbortSignal): Promise<void> {
  const workspace = process.env.MOSAICO_WORKSPACE;
  if (workspace) return publishUsbActivity(workspace, state, signal);
  await publishPairedActivity(base, await pairingKey(signal), state, signal);
}

export async function watchDevice(title: string, options: string[], signal: AbortSignal): Promise<number> {
  title = questionTitle(title);
  if (process.env.MOSAICO_WORKSPACE) return watchUsb(process.env.MOSAICO_WORKSPACE, title, options, signal);
  return watchPaired(base, await pairingKey(signal), title, options, signal);
}
