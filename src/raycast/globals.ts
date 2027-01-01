// JavaScriptCore has no DOM. Only UTF-8 is needed by the wire codec.
class Encoder {
  encode(value: string) {
    const binary = unescape(encodeURIComponent(value));
    return Uint8Array.from(binary, c => c.charCodeAt(0));
  }
}
class Decoder {
  decode(bytes: Uint8Array) {
    let binary = '';
    for (let i = 0; i < bytes.length; i += 4096) {
      binary += String.fromCharCode(...bytes.subarray(i, i + 4096));
    }
    return decodeURIComponent(escape(binary));
  }
}
type Timer = { due: number; period: number; fire: () => void };
const queue = new Map<number, Timer>();
let serial = 0;
function schedule(repeat: boolean) {
  return (fn: (...args: unknown[]) => void, delay = 0, ...args: unknown[]) => {
    if (typeof fn !== 'function' || queue.size >= 256) throw new Error('Extension timer limit');
    const id = ++serial;
    const wait = Math.max(0, Number(delay) || 0);
    queue.set(id, { due: Date.now() + wait, period: repeat ? Math.max(16, wait) : 0, fire: () => fn(...args) });
    return id;
  };
}
export function hasTimers() { return queue.size > 0; }
export async function flushEffects() {
  // React schedules passive effects on its host task queue. Give promise
  // continuations a checkpoint between tasks and bound work even at delay 0.
  for (let i = 0; i < 64; i++) {
    await Promise.resolve();
    const now = Date.now();
    let found = false;
    for (const [id, timer] of queue) {
      if (timer.due > now) continue;
      if (timer.period) timer.due = now + timer.period;
      else queue.delete(id);
      timer.fire();
      found = true;
      break;
    }
    if (!found && i >= 3) break;
  }
}
Object.assign(globalThis, {
  TextEncoder: Encoder, TextDecoder: Decoder,
  console: { log() {}, warn() {}, error() {}, info() {} },
  setTimeout: schedule(false), setInterval: schedule(true),
  clearTimeout: (id: number) => queue.delete(id), clearInterval: (id: number) => queue.delete(id),
});
