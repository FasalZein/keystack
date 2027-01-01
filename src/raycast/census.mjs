// Opt-in compatibility census. No guest JavaScript runs in this Node process.
import { spawn } from 'node:child_process';
import { readFile, writeFile, mkdir, mkdtemp, rm } from 'node:fs/promises';
import { join } from 'node:path';
import { tmpdir } from 'node:os';
import { createHash } from 'node:crypto';
import cbor from 'cbor';
import { importCommand, download } from './import.ts';

const pin = '8f7ec57a2d499b462710acc00f82e5ef7e5803dd';
const [sample, cache, output, ...subset] = process.argv.slice(2);
const { rows } = JSON.parse(await readFile(sample,'utf8'));
if (rows.length !== 224 || new Set(rows.map(r=>r.name)).size !== 224) throw Error('Expected 224 distinct folders');
await mkdir(join(cache,'survey-cache'),{recursive:true});
async function cached(path,url,limit) {
  try { return await readFile(path); }
  catch (err) { if (err.code !== 'ENOENT') throw err; }
  const bytes = await download(url,limit);
  await writeFile(path,bytes,{flag:'wx'});
  return bytes;
}
const tree = JSON.parse(await cached(join(cache,'recursive.json'),
  'https://api.github.com/repos/raycast/extensions/git/trees/'+pin+':extensions?recursive=1',32000000)).tree;
const names = tree.filter(b=>b.type==='tree' && !b.path.includes('/')).slice(0,2016).filter((_,i)=>i%9===0).map(b=>b.path);
if (!rows.every(r=>names.includes(r.name))) throw Error('Folders do not match the pinned sample');
const root = 'https://raw.githubusercontent.com/raycast/extensions/'+pin+'/';
function sourceFor(name) {
  const prefix = name+'/';
  const files = tree.filter(b=>b.path.startsWith(prefix)).map(b=>({...b,path:b.path.slice(prefix.length)}));
  return async (url,limit) => {
    if (url==='https://api.github.com/repos/raycast/extensions/git/trees/'+pin+':extensions/'+name+'?recursive=1') {
      return Buffer.from(JSON.stringify({tree:files}));
    }
    if (url===root+'LICENSE') return cached(join(cache,'LICENSE'),url,limit);
    const file = files.find(b=>root+'extensions/'+prefix+b.path===url);
    if (!file || !/^[a-f0-9]{40}$/.test(file.sha)) throw Error('Missing Git object');
    const bytes = await cached(join(cache,'survey-cache',file.sha),url,limit);
    if (bytes.length>limit || createHash('sha1').update('blob '+bytes.length+'\0').update(bytes).digest('hex')!==file.sha) throw Error('Invalid cached blob');
    return bytes;
  };
}

function frame(value) {
  const bytes = cbor.encode(value);
  const h = Buffer.alloc(4);
  h.writeUInt32LE(bytes.length);
  return Buffer.concat([h,bytes]);
}
async function start(code,mode) {
  const worker = spawn('../../.build/keystack-raycast',[],{env:{},timeout:10000,killSignal:'SIGKILL',stdio:['pipe','pipe','ignore']});
  const closed = new Promise((resolve,reject)=>{ worker.on('error',reject); worker.on('close',(status,signal)=>resolve(signal??status)); });
  worker.stdin.on('error',()=>{});
  const launch = cbor.encode({t:'launch',tr:{a:JSON.stringify({arguments:{},preferences:{}})}});
  worker.stdin.write(Buffer.concat([Buffer.from('#'),frame(['session.ray.js','',code,launch])]));
  const calls = [], kv = new Map();
  let buffer=Buffer.alloc(0), ready=false, ticks=0;
  try {
    for await (const chunk of worker.stdout) {
      buffer=Buffer.concat([buffer,chunk]);
      if (!ready) {
        if (buffer[0]!==43) throw Error('Worker not ready');
        buffer=buffer.subarray(1); ready=true;
      }
      if (buffer.length<5) continue;
      const size=buffer.readUInt32LE(1);
      if (size>65536) throw Error('Worker frame limit');
      if (buffer.length<5+size) continue;
      const op=buffer[0], msg=cbor.decodeFirstSync(buffer.subarray(5,5+size));
      buffer=buffer.subarray(5+size);
      if (op===0 || op===254) {
        if (msg.ti==='Extension unavailable') return {calls,reason:msg.md};
        if (op===254 && (msg.ld || mode==='no-view') && ticks++<3) {
          worker.stdin.write(frame(['',cbor.encode({t:'cont'})])); continue;
        }
        if (mode==='no-view') return {calls,reason:op===254?'No-view command pending':'No-view command finished'};
        if (msg.ld) return {calls,reason:'Still loading'};
        if (!['list','form','grid','detail'].includes(msg.t)) return {calls,reason:'Unknown view'};
        return {calls,view:msg.t,items:msg.sc?.flatMap(s=>s.it).length??msg.it?.length??msg.f?.length};
      }
      calls.push(op);
      let response={t:'ok'};
      if (op===1) response={t:'b',v:cbor.encode([200,Buffer.from('[]')])};
      else if (op===10) response={t:'clip',c:{t:'Demo'}};
      else if (op===20) response={t:'b',v:kv.get(msg.k)??Buffer.alloc(0)};
      else if (op===21) for(const item of msg.o) kv.set(item.k,item.v);
      else if (op===22) response={t:'ent',v:[]};
      else if (![11,12,23,30,40].includes(op)) response={t:'err'}; // No external program can run.
      worker.stdin.write(frame(response));
    }
    return {calls,reason:'Worker exit '+await closed};
  } finally { worker.stdin.end(); worker.kill(); await closed; }
}

const results=[];
for (const {name} of rows) {
  if (subset.length && !subset.includes(name)) continue;
  const stage = await mkdtemp(join(tmpdir(),'ray-census-'));
  const row={name};
  try {
    const load=sourceFor(name);
    const pkg=JSON.parse(await load(root+'extensions/'+name+'/package.json',2000000));
    const command=pkg.commands?.[0];
    if (!command) throw Error('Missing first command');
    row.command=command.name; row.mode=command.mode;
    const dest=join(stage,'out');
    const record=await importCommand([pin,name,command.name,dest,'store','notify','clipboard','open'],load);
    row.sha256=record.sha256;
    Object.assign(row,await start(await readFile(join(dest,'main.raycast'),'utf8'),command.mode));
  } catch(err) { row.reason=(err.errors?.[0]?.text??err.message).slice(0,256); }
  finally { await rm(stage,{force:true,recursive:true}); }
  results.push(row);
  console.log(name,row.view??row.reason);
}
await writeFile(output,JSON.stringify({pin,results},null,2),{flag:'wx'});
console.log(results.filter(r=>r.view).length,'views of',results.length);
