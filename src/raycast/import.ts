// Run only as an explicit command of the optional runtime. No package code
// runs in this process: GitHub inputs are data, esbuild transforms the TSX.
import { createHash } from 'node:crypto';
import { mkdir, mkdtemp, realpath, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join, dirname, resolve, sep } from 'node:path';
import { build } from 'esbuild';
import { installLocked, licenseNotice } from './packages.ts';

type Entry = { name: string; title: string; type?: string; default?: unknown; required?: boolean };
type Command = Entry & { mode: string; arguments?: Entry[]; preferences?: Entry[] };
type Package = { name: string; title: string; license: string; commands: Command[]; dependencies?: Record<string,string>; preferences?: Entry[] };
type Blob = { path: string; mode: string; type: string; size: number; sha: string };
const namePattern = /^[a-z0-9][a-z0-9_-]{0,62}$/;

const digest = (bytes: Uint8Array) => createHash('sha256').update(bytes).digest('hex');
const quote = (s: string) => JSON.stringify(s);

/** Read a bounded public GitHub response without following redirects. */
export async function download(url: string, limit: number) {
  const r = await fetch(url, { redirect:'error', signal:AbortSignal.timeout(20000) });
  if (!r.ok || !r.body) throw new Error('GitHub HTTP ' + r.status + ': ' + url);
  const chunks: Uint8Array[] = [];
  let size = 0;
  for await (const chunk of r.body) {
    size += chunk.byteLength;
    if (size > limit) throw new Error('Import size limit');
    chunks.push(chunk);
  }
  return Buffer.concat(chunks);
}

function manifest(pkg: Package, command: Command, folder: string, rights: string[]) {
  const commandName = command.name;
  const hosts = rights.filter(r => r.startsWith('https:')).map(r => r.slice(6));
  if (hosts.some(h => !/^[a-z0-9.-]+$/.test(h)) || rights.some(r =>
      !r.startsWith('https:') && !['store','notify','open','copy','clipboard'].includes(r))) throw new Error('Unknown permission');
  const lines = ['schema = 3','version = "0.1.0"','run = "main.raycast"',
    'slug = ' + quote(folder), 'title = ' + quote(pkg.title), '[needs]'];
  if (rights.includes('store')) lines.push('store = true');
  if (rights.includes('notify')) lines.push('notices = true');
  if (rights.includes('clipboard')) lines.push('clipboard = "read_write"');
  else if (rights.includes('copy')) lines.push('clipboard = "write"');
  if (rights.includes('open')) lines.push('open = ["https"]');
  if (hosts.length) lines.push('internet = ' + JSON.stringify(hosts));
  lines.push('[[commands]]', 'name = ' + quote(commandName), 'title = ' + quote(command.title), 'mode = ' + quote(command.mode));
  for (const arg of command.arguments ?? []) {
    if (!/^[A-Za-z0-9_-]+$/.test(arg.name) || !['text','password'].includes(arg.type ?? 'text')) throw new Error('Unsupported argument: ' + arg.name);
    lines.push('[[commands.arguments]]', 'name = ' + quote(arg.name), 'optional = ' + !arg.required);
    if (arg.type === 'password') lines.push('type = "password"');
  }
  return lines.join('\n') + '\n';
}

async function bundle(work: string, args: string[], download: (url:string, limit:number)=>Promise<Buffer>) {
  const [revision, folder, commandName, destination, ...rights] = args;
  const root = 'https://raw.githubusercontent.com/raycast/extensions/' + revision + '/';
  if (!/^[a-f0-9]{40}$/.test(revision) || !namePattern.test(folder) || !namePattern.test(commandName) || !destination) {
    if (!namePattern.test(folder)) throw new Error('Unsupported extension identifier: '+folder);
    if (!namePattern.test(commandName)) throw new Error('Unsupported command identifier: '+commandName);
    throw new Error('Usage: node import.ts COMMIT EXTENSION COMMAND OUTPUT [copy clipboard notify store open https:HOST ...]');
  }
  const tree = JSON.parse((await download('https://api.github.com/repos/raycast/extensions/git/trees/' +
    revision + ':extensions/' + folder + '?recursive=1', 2_000_000)).toString());
  if (tree.truncated || !Array.isArray(tree.tree)) throw new Error('Incomplete tree');
  const files: Blob[] = tree.tree.filter((f: Blob) => f.type === 'blob' &&
    (/^(package(-lock)?\.json|license(\.md|\.txt)?)$/i.test(f.path) || /^src\/.*\.(tsx?|jsx?|json)$/.test(f.path)));
  if (files.length > 256 || files.reduce((n,f) => n+f.size,0) > 8000000) throw new Error('Import size limit');
  const sources = new Map<string,Buffer>();
  for (const file of files) {
    if (!['100644','100755'].includes(file.mode) || file.path.split('/').some(p => !/^[a-zA-Z0-9_-][a-zA-Z0-9_.-]*$/.test(p))) {
      throw new Error('Unsafe source path');
    }
    const data = await download(root + 'extensions/' + folder + '/' + file.path, 2_000_000);
    const actual = createHash('sha1').update('blob ' + data.length + '\0').update(data).digest('hex');
    if (actual !== file.sha) throw new Error('Source digest mismatch: ' + file.path);
    sources.set(file.path,data);
  }
  const pkg: Package = JSON.parse(sources.get('package.json')?.toString() ?? '{}');
  if (pkg.license !== 'MIT' || pkg.name !== folder) throw new Error('Review extension license and identity');
  const command = pkg.commands.find(c => c.name === commandName);
  if (!command || !['view','no-view'].includes(command.mode)) throw new Error('Unsupported command or mode');
  const toml = manifest(pkg, command, folder, rights);
  const entry = ['tsx','ts','jsx','js'].map(x => 'src/'+commandName+'.'+x).find(x => sources.has(x));
  if (!entry) throw new Error('Missing command source');
  const lock = JSON.parse(sources.get('package-lock.json')?.toString() ?? '{}');
  const dependencies = await installLocked(work, pkg, lock);
  const notices: Buffer[] = [await download(root+'LICENSE',30000)];
  for (const [path, data] of sources) {
    if (/^license/i.test(path)) notices.push(data);
    if (!path.startsWith('src/')) continue;
    const target = join(work,path);
    await mkdir(dirname(target), { recursive:true });
    await writeFile(target, data, {flag:'wx'});
  }
  const preferences = Object.fromEntries([...(pkg.preferences ?? []), ...(command.preferences ?? [])]
    .filter(pref => pref.type !== 'password').map(pref => [pref.name,pref.default]));
  const options = {extensionName:folder,commandName,mode:command.mode,preferences,arguments:command.arguments?.map(a=>a.name)};
  const result = await build({ absWorkingDir:work, entryPoints:[entry], bundle:true, platform:'browser', format:'cjs',
    target:'safari16', minify:true, write:false, legalComments:'inline', tsconfigRaw:{}, logLevel:'silent',
    plugins:[{name:'isolated-command',setup(builder){
      builder.onResolve({filter:/^(@raycast\/(api|utils)|react)$/}, args => ({path:args.path,namespace:'adapter'}));
      builder.onLoad({filter:/.*/,namespace:'adapter'}, args => ({contents:'module.exports='+(args.path==='react'?'React':'api')}));
      builder.onResolve({filter:/^(node:)?(path(\/posix)?|url|buffer|events|crypto|querystring|string_decoder|util|os|assert(\/strict)?|timers(\/promises)?)$/},
        args => ({path:args.path.replace(/^node:/,''),namespace:'pure-node'}));
      builder.onLoad({filter:/.*/,namespace:'pure-node'},args => ({contents:'module.exports=api.node('+JSON.stringify(args.path)+')'}));
      builder.onResolve({filter:/.*/}, args => {
        if (args.path.startsWith('/') || args.path.includes('\\') || args.path.startsWith('node:') ||
            (args.path.startsWith('.') && !resolve(args.resolveDir,args.path).startsWith(work+sep))) {
          throw new Error('Unsupported import: '+args.path);
        }
        return undefined;
      });
      builder.onLoad({filter:/.*/,namespace:'file'}, async args => {
        if (!(await realpath(args.path)).startsWith(work+sep)) throw new Error('Unsupported import outside staging');
        return undefined;
      });
    }}],
  });
  const header = '// github.com/raycast/extensions/' + revision + '\napi.configure(' + JSON.stringify(options) + ');\n';
  const code = Buffer.from(header+notices.map(licenseNotice).join('\n')+'\n'+result.outputFiles[0].text);
  if (code.length > 65536) throw new Error('Command exceeds 64 KiB');
  const record = { revision,folder,commandName,rights,dependencies,sha256:digest(code),
    inputs:Object.fromEntries([...sources].map(([k,v])=>[k,digest(v)])) };
  await mkdir(destination,{mode:0o700});
  const output = (file:string, data:string|Buffer) => writeFile(join(destination,file),data,{flag:'wx',mode:0o600});
  await output('main.raycast',code);
  await output('source.json',JSON.stringify(record,null,2));
  await output('switchblade.toml',toml);
  return record;
}

/** Use the same verification and bundling path for a single import and a census. */
export async function importCommand(args: string[], load: (url:string, limit:number)=>Promise<Buffer> = download) {
  const work = await realpath(await mkdtemp(join(tmpdir(),'keystack-import-')));
  try { return await bundle(work,args,load); }
  finally { await rm(work,{recursive:true,force:true}); }
}
if (import.meta.main) {
  const {folder,commandName,sha256,rights,dependencies} = await importCommand(process.argv.slice(2));
  console.log(folder,commandName,sha256,rights,dependencies);
}
