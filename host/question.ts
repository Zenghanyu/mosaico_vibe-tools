import { setTimeout as sleep } from 'node:timers/promises';

export class BoardStatus extends Error {
  constructor(readonly status: number) { super(`Board declined request: ${status}`); }
}

interface QuestionLink {
  verify?(): Promise<void>;
  put(): Promise<unknown>;
  poll(): Promise<unknown>;
  clear(): Promise<unknown>;
  onAdmitted?(): () => void;
}

// All operations are bound to the same question UUID. 200 reserves a slot,
// not necessarily the screen. A queued question polls just like the front one.
export async function watchQuestion(link: QuestionLink, choices: number, signal: AbortSignal, interval: number): Promise<number> {
  let mayOwnSlot = false, delay = interval;
  let stop: (() => void) | undefined;
  try {
    for (;;) {
      signal.throwIfAborted();
      await link.verify?.(); // A full queue may outlast the current Wi-Fi connection.
      mayOwnSlot = true; // A timeout can lose the response after admission.
      try { await link.put(); break; }
      catch (error) {
        if (!(error instanceof BoardStatus)) throw error;
        mayOwnSlot = false; // In particular, never delete a conflicting UUID.
        if (error.status !== 429) throw error;
        await sleep(delay, undefined, {signal});
        delay = Math.min(2000, 2 * delay);
      }
    }
    signal.throwIfAborted();
    stop = link.onAdmitted?.();
    for (;;) {
      const index = await link.poll();
      signal.throwIfAborted();
      if (typeof index === 'number' && Number.isInteger(index) && index >= 0 && index < choices) return index;
      if (index !== null) throw new Error('Invalid device selection');
      await sleep(interval, undefined, {signal});
    }
  } finally {
    stop?.();
    if (mayOwnSlot) await link.clear().catch(() => {});
  }
}
