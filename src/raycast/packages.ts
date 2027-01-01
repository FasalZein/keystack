// Runtime importer only. No project lifecycle hook, package bin, .npmrc or
// package manager configuration from the extension is ever executed.
import { execFileSync } from 'node:child_process';
import { mkdir, writeFile, mkdtemp } from 'node:fs/promises';
import { join } from 'node:path';

/** Render license data before the compiled command. */
export function licenseNotice(notice: Buffer) {
  return notice.toString().split(/\r\n|[\r\n\u2028\u2029]/).map(line => '// ' + line).join('\n');
}

type Dependencies = Record<string, string>;
type Package = { version: string; resolved: string; integrity: string; dependencies?: Dependencies;
  optionalDependencies?: Dependencies; peerDependencies?: Dependencies; license?: string };
export type Lock = { lockfileVersion: number; packages: Record<string, Package> };
const aliases = new Set(['@raycast/api', '@raycast/utils', 'react']);
const safeName = /^(?:@[a-z0-9][a-z0-9._-]*\/)?[a-z0-9][a-z0-9._-]*$/;

export async function installLocked(dir: string, manifest: { dependencies?: Dependencies }, lock: Lock) {
  if (![2,3].includes(lock.lockfileVersion) || !lock.packages?.['']) throw new Error('Need npm lockfile v2 or v3');
  const pinned: Record<string, object> = Object.create(null);
  const top: Dependencies = Object.create(null);
  const notices: string[] = [];
  function add(name: string, parent: string): string {
    if (!safeName.test(name) || name.startsWith('@raycast/')) throw new Error('Unsupported package name: ' + name);
    let base = parent;
    let key;
    for (;;) {
      key = base + 'node_modules/' + name;
      if (Object.hasOwn(lock.packages, key)) break;
      if (!base) throw new Error('Missing locked dependency: ' + name);
      base = base.slice(0, base.lastIndexOf('node_modules/'));
    }
    const pkg = lock.packages[key];
    if (pinned[key]) return pkg.version;
    if (!/^sha512-[A-Za-z0-9+/]{86}==$/.test(pkg.integrity) ||
        !/^https:\/\/registry\.npmjs\.org\/[@a-zA-Z0-9._/-]+\.tgz$/.test(pkg.resolved) ||
        !/^\d+\.\d+\.\d+[-.a-zA-Z0-9]*$/.test(pkg.version) || pkg.resolved.includes('/../')) {
      throw new Error('Unverified dependency: ' + name);
    }
    if (Object.keys(pinned).length >= 128) throw new Error('Dependency count limit');
    if (Object.keys(pkg.optionalDependencies ?? {}).length || Object.keys(pkg.peerDependencies ?? {}).length) {
      throw new Error('Unsupported optional or peer dependencies: ' + name);
    }
    const dependencies: Dependencies = Object.create(null);
    pinned[key] = { version: pkg.version, integrity: pkg.integrity, resolved: pkg.resolved, dependencies };
    notices.push(name + '@' + pkg.version + ' ' + (pkg.license ?? 'license review required'));
    for (const child of Object.keys(pkg.dependencies ?? {})) dependencies[child] = add(child, key + '/');
    return pkg.version;
  }
  for (const [name, range] of Object.entries(manifest.dependencies ?? {})) {
    if (aliases.has(name)) continue;
    if (lock.packages[''].dependencies?.[name] !== range) throw new Error('Dependency manifest differs from lock: ' + name);
    top[name] = add(name, '');
  }
  if (!Object.keys(top).length) return notices;
  // Use a cold cache on every import. Do not carry a Git checkout's npm
  // configuration, auth, scripts, file descriptors or environment across.
  const cache = await mkdtemp(join(dir, 'cache-'));
  const root = { name: 'isolated-command', version: '0.0.0', dependencies: top, private: true };
  await mkdir(join(dir,'home'), {recursive:true,mode:0o700});
  await writeFile(join(dir, 'package.json'), JSON.stringify(root));
  await writeFile(join(dir, 'package-lock.json'), JSON.stringify({
    name: root.name, version: root.version, lockfileVersion: 3, packages: { '': root, ...pinned },
  }));
  try {
    execFileSync('npm', ['ci','--ignore-scripts','--no-bin-links','--no-audit','--no-fund','--omit=dev',
      '--fetch-retries=0','--cache',cache,'--userconfig=/dev/null','--globalconfig='+join(dir,'home','empty.npmrc')], {
      cwd:dir, env:{ PATH:process.env.PATH, HOME:join(dir,'home') }, timeout:90000, stdio:'pipe', maxBuffer:65536,
    });
  } catch (error) {
    const integrity = error instanceof Error && error.message.includes('EINTEGRITY');
    throw new Error(integrity ? 'Dependency integrity mismatch' : 'Locked dependency install failed');
  }
  return notices;
}
