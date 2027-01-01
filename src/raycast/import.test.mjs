import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, existsSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { installLocked, licenseNotice } from './packages.ts';

test('license notices remain data across every JavaScript line ending', () => {
  for (const end of ['\n','\r\n','\r','\u2028','\u2029']) {
    const notice = licenseNotice(Buffer.from('MIT' + end + 'return 17;'));
    assert.equal(new Function(notice + '\nreturn 23;')(), 23);
  }
});

// Compare installer behavior with the declared lock, not an npm cache hit.
test('reject off-registry, missing integrity and altered integrity; ignore every install script', async t => {
  const dir = mkdtempSync(join(tmpdir(), 'ray-import-'));
  t.after(() => rmSync(dir, {recursive:true,force:true}));
  const fake = {name:'demo',dependencies:{'js-tokens':'4.0.0'},scripts:{install:'touch hook'}};
  const descriptor = {version:'4.0.0',resolved:'https://registry.npmjs.org/js-tokens/-/js-tokens-4.0.0.tgz'};
  const lock = entry => ({lockfileVersion:3,packages:{'':fake,'node_modules/js-tokens':entry}});
  for(const item of [descriptor,{...descriptor,resolved:'file:demo',integrity:'sha512-'+'A'.repeat(86)+'=='}]) {
    await assert.rejects(installLocked(dir, fake, lock(item)), /Unverified dependency/);
  }
  await assert.rejects(installLocked(dir, fake, lock({...descriptor,integrity:'sha512-'+'A'.repeat(86)+'=='})), /integrity/i);
  await installLocked(dir, fake, lock({...descriptor,integrity:'sha512-RdJUflcE3cUzKiMqQgsCu06FPu9UdIJO0beYbPhHN4k6apgJtifcoCtT9bcxOpYBtpD2kCM6Sbzg4CausW/PKQ=='}));
  assert.equal(existsSync(join(dir,'node_modules/js-tokens/index.js')),true);
  assert.equal(existsSync(join(dir,'hook')), false);
});
