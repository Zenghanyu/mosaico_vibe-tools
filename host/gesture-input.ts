import { randomBytes } from 'node:crypto';
import { spawn } from 'node:child_process';
import { existsSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { gestureChoices } from './gesture-map';

// Optional USB-only path. The anonymous pipe is the only image sink. Never
// log subprocess output, frame bytes, model prompts or pairing credentials.
export function startGestureInput(id: string, device: string, options: string[], signal: AbortSignal,
  submit: (i: number, session: string) => Promise<unknown>,
  scroll: (direction: 'up' | 'down', session: string, signal: AbortSignal) => Promise<unknown>): () => void {
  const noop = () => {};
  if (process.env.MOSAICO_GESTURES !== '1' || signal.aborted || !/^[a-f0-9]{32}$/i.test(device)) return noop;
  const tool = fileURLToPath(new URL('../vision/.build/release/mosaico-vision', import.meta.url));
  const script = fileURLToPath(new URL('../vision/read_frames.py', import.meta.url));
  if (!existsSync(tool) || !existsSync(script)) return noop;
  const map = gestureChoices(options);
  const diagnostics = process.env.MOSAICO_GESTURE_DIAG === '1';
  const session = randomBytes(16).toString('hex');
  const env = { PATH:process.env.PATH, HOME:process.env.HOME, PYTHONDONTWRITEBYTECODE:'1', PYTHONNOUSERSITE:'1', MOSAICO_GESTURE_DIAG:diagnostics?'1':'0' };
  const capture = spawn(process.env.MOSAICO_VISION_PYTHON || process.env.MOSAICO_PYTHON || 'python3',
    [script, '--serial', device.slice(-12), '--question', id, '--session', session], { env, stdio:['ignore','pipe',diagnostics?'inherit':'ignore'] });
  const recognizer = spawn(tool, [map.mode], { env, stdio:['pipe','pipe',diagnostics?'inherit':'ignore'] });
  const scrolling = new AbortController();
  let stopped = false, committing = false, moving = false, last = '', tail = '';
  function stop() {
    if (stopped) return;
    stopped = true; signal.removeEventListener('abort',stop);
    scrolling.abort();
    capture.kill(); recognizer.kill();
  }
  // Preserve the optical lease until the board accepts or rejects method 8.
  function disconnected() { if (!committing) stop(); }
  capture.on('error',stop).on('exit',disconnected);
  recognizer.on('error',stop).on('close',disconnected);
  recognizer.stdin.on('error',disconnected); capture.stdout.on('error',stop);
  capture.stdout.pipe(recognizer.stdin);
  recognizer.stdout.setEncoding('utf8').on('data',(s:string) => {
    if (stopped || committing) return;
    tail += s;
    if (tail.length > 4096) return stop();
    let end;
    while ((end=tail.indexOf('\n')) >= 0) {
      const line=tail.slice(0,end); tail=tail.slice(end+1);
      let e; try {e=JSON.parse(line);} catch {return stop();}
      if (!e || typeof e !== 'object') return stop();
      if (e.phase === 'scroll') {
        last = '';
        if (!moving && !signal.aborted && (e.gesture === 'up' || e.gesture === 'down')) {
          moving = true;
          void scroll(e.gesture, session, scrolling.signal).then(
            () => { if (diagnostics) console.error('gesture: board_scrolled', e.gesture); },
            () => { if (diagnostics && !stopped) console.error('gesture: scroll_rejected', e.gesture); },
          ).finally(() => { moving = false; });
        }
        continue;
      }
      const i=map.index(e.gesture);
      if (e.phase==='candidate') {last=i===undefined?'':e.gesture;continue;}
      if (e.phase==='confirm' && i!==undefined && e.gesture===last && !signal.aborted) {
        committing=true; void submit(i, session).then(() => {if (diagnostics) console.error('gesture: board_accepted',i);}, () => {if (diagnostics) console.error('gesture: board_rejected');}).finally(stop); return;
      }
      last='';
    }
  });
  signal.addEventListener('abort',stop,{once:true});
  return stop;
}
