import { randomUUID } from 'node:crypto';

// Launch-scoped, never read from a session file. Do not use the question UUID:
// every ask needs a fresh ID, but all leases and questions need the same label.
const sessionId = randomUUID();
let label: string | undefined;

export function formatFlowLabel(source: string, id: string): string {
  const leaf = source.trim().split(/[/\\]+/).filter(Boolean).at(-1) ?? '';
  const safe = leaf.normalize('NFC').replace(/[^a-zA-Z0-9._\-\u3400-\u4dbf\u4e00-\u9fff]+/gu, ' ').trim();
  const suffix = `-${id.slice(0, 6)}`;
  let name = '', bytes = suffix.length;
  for (const c of safe) {
    bytes += Buffer.byteLength(c);
    if (bytes > 32) break;
    name += c;
  }
  return (/^[.\s]*$/.test(name) ? 'OMP' : name.trimEnd()) + suffix;
}

export function flowLabel(cwd = process.cwd()): string {
  return label ??= formatFlowLabel(process.env.MOSAICO_FLOW_NAME?.trim() || cwd, sessionId);
}

export type Activity = 'working' | 'idle';
export function activityPayload(state: Activity): string {
  return `${sessionId} ${state} ${flowLabel()}`;
}

export function questionTitle(title: string): string {
  const decorated = `[${flowLabel()}] ${title}`;
  // Never lose the end of a question (negation, units, etc.) just to fit.
  if (Buffer.byteLength(decorated) > 160) throw new Error('Labeled question does not fit on device');
  return decorated;
}
