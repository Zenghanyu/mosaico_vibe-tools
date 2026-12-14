import { randomUUID } from 'node:crypto';

// Launch-scoped, never read from a session file. Do not use the question UUID:
// every ask needs a fresh ID, but all leases and questions need the same label.
const sessionId = randomUUID();
let label: string | undefined;

// Wire envelope only: removing it on the board also fixes already-open OMP sessions.
const topicMarker = 'ESP：';
const topicBytes = 112 - Buffer.byteLength(topicMarker); // FLOW_LABEL_BYTES includes the marker.
const fallback = '处理任务';

export function formatFlowLabel(source?: string): string | undefined {
  const topic = source?.trim();
  // Only curated titles, not prompt text, paths, or command/credential dumps.
  if (!topic || /[\\/\r\n`=@<>\p{Cc}\p{Cf}]|#[a-f0-9]{4,}\b|[a-z0-9_-]{24,}/iu.test(topic)) return;
  const safe = topic.normalize('NFC').replace(/[^a-zA-Z0-9._:：\-\u3400-\u4dbf\u4e00-\u9fff]+/gu, ' ').trim();
  let name = '', bytes = 0;
  for (const c of safe) {
    bytes += Buffer.byteLength(c);
    if (bytes > topicBytes) break;
    name += c;
  }
  if (!/[\p{L}\p{N}]/u.test(name)) return;
  return name.trimEnd();
}

export function setFlowTopic(task?: string, sessionName?: string): boolean {
  const next = formatFlowLabel(process.env.MOSAICO_FLOW_NAME) ?? formatFlowLabel(task) ??
    formatFlowLabel(sessionName) ?? fallback;
  const changed = next !== flowLabel();
  label = next;
  return changed;
}

export function flowLabel(): string {
  return label ?? (formatFlowLabel(process.env.MOSAICO_FLOW_NAME) ?? fallback);
}

export type Activity = 'working' | 'idle' | 'done';
export function activityPayload(state: Activity): string {
  return `${sessionId} ${state} ${topicMarker}${flowLabel()}`;
}

export function questionTitle(title: string): string {
  const decorated = `[${topicMarker}${flowLabel()}] ${title}`;
  if (Buffer.byteLength(title) > 160) throw new Error('Question does not fit on device');
  // Prefer the full question over its optional display title.
  return Buffer.byteLength(decorated) <= 160 ? decorated : title;
}
