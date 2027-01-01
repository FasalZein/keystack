// node tests/pi_guard.mjs — execute the embedded extension without starting Pi.
import assert from 'node:assert/strict';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, symlinkSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';

const source = readFileSync(new URL('../src/agent/acp_pi.blood', import.meta.url), 'utf8');
const literal = source.match(/ACP_PI_GUARD_TS: str = ("[\s\S]*?\n")/)[1];
const home = mkdtempSync(join(tmpdir(), 'ks-guard-'));
try {
  process.env.HOME = process.env.USERPROFILE = home;
  const cwd = join(home, 'work');
  mkdirSync(cwd);
  mkdirSync(join(home, 'work-other'));
  writeFileSync(join(cwd, 'ok'), 'demo');
  symlinkSync('../work-other', join(cwd, 'link'), 'dir');
  symlinkSync('ok', join(cwd, 'local'));
  const file = join(home, 'guard.mts');
  writeFileSync(file, JSON.parse(literal.replaceAll('\n', '\\n')));
  const handlers = {};
  (await import(pathToFileURL(file))).default({ on(key, fn) { handlers[key] = fn; } });
  async function check(toolName, input, asks) {
    for (const allow of [false, true]) {
      let count = 0;
      const ui = { confirm() { count++; return allow; } };
      const result = await handlers.tool_call({ toolName, input, toolCallId: 'demo' }, { cwd, ui });
      assert.equal(count, Number(asks), JSON.stringify({ toolName, input }));
      assert.equal(result?.block === true, asks && !allow);
    }
  }
  for (const tool of ['ls', 'read', 'grep', 'find']) {
    for (const path of ['..', '~/work-other', 'link', 'missing', join(home, 'work-other'), pathToFileURL(home).href]) {
      await check(tool, { path, pattern: '*' }, true);
    }
    for (const path of ['ok', './local', '~/work/ok', join(cwd, 'ok')]) {
      await check(tool, { path, pattern: '*' }, false);
    }
    await check(tool, { pattern: '*' }, tool === 'read');
  }
  await check('find', { pattern: '**/../../*' }, true);
  await check('grep', { glob: '../*', pattern: 'text' }, true);
  await check('write', { path: 'ok' }, true);
  console.log('Pi guard: prompts and decisions match the fixture boundary');
} finally {
  rmSync(home, { recursive: true });
}
