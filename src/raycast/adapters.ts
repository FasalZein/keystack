import path from 'path-browserify';
import querystring from 'querystring-es3';
import { Buffer } from 'buffer';
import { EventEmitter } from 'events';
import { StringDecoder } from 'string_decoder';
import { sha256, sha384, sha512 } from '@noble/hashes/sha2.js';

// Query data only. URL authority and grants are checked by the launcher, not here.
class SearchParams {
  private entriesList:[string,string][]=[];
  constructor(init:string|Record<string,string>|[string,string][]='') {
    if (typeof init==='string') {
      for (const part of init.replace(/^\?/,'').split('&')) {
        if (!part) continue;
        const [key,...values]=part.split('=');
        const decode=(value:string)=>decodeURIComponent(value.replace(/\+/g,' '));
        this.append(decode(key),decode(values.join('=')));
      }
    } else for (const [key,value] of Array.isArray(init)?init:Object.entries(init)) this.append(key,value);
  }
  append(key:string,value:string) { this.entriesList.push([String(key),String(value)]); }
  delete(key:string) { this.entriesList=this.entriesList.filter(([k])=>k!==key); }
  set(key:string,value:string) { this.delete(key); this.append(key,value); }
  get(key:string) { return this.entriesList.find(([k])=>k===key)?.[1]??null; }
  getAll(key:string) { return this.entriesList.filter(([k])=>k===key).map(([,v])=>v); }
  has(key:string) { return this.get(key)!==null; }
  [Symbol.iterator]() { return this.entriesList[Symbol.iterator](); }
  toString() {
    const encode=(s:string)=>encodeURIComponent(s).replace(/%20/g,'+').replace(/[!'()~]/g,c=>'%'+c.charCodeAt(0).toString(16).toUpperCase());
    return this.entriesList.map(([k,v])=>encode(k)+'='+encode(v)).join('&');
  }
}
class WebAddress {
  readonly protocol:string;
  readonly host:string;
  readonly hostname:string;
  readonly origin:string;
  readonly searchParams:SearchParams;
  pathname:string;
  hash:string;
  constructor(value:string,base?:string) {
    if (base && value.startsWith('/') && !value.startsWith('//')) value=new WebAddress(base).origin+value;
    const parts=/^(https?:)\/\/([a-z0-9.-]+)(:\d+)?(\/[^?#]*)?(\?[^#]*)?(#.*)?$/i.exec(value);
    if (!parts) throw new TypeError('Unsupported URL');
    this.protocol=parts[1].toLowerCase(); this.hostname=parts[2].toLowerCase();
    this.host=this.hostname+(parts[3]??''); this.origin=this.protocol+'//'+this.host;
    this.pathname=parts[4]??'/'; this.searchParams=new SearchParams(parts[5]); this.hash=parts[6]??'';
  }
  get search() { const q=this.searchParams.toString(); return q?'?'+q:''; }
  get href() { return this.origin+this.pathname+this.search+this.hash; }
  toString() { return this.href; }
}

function unsupported(name:string): never { throw new Error('Unsupported: node:'+name); }
function assert(value:unknown,message='Assertion failed'): asserts value {
  if (!value) throw new Error(message);
}
const strict = Object.assign(assert, {
  ok:assert,
  strictEqual:(a:unknown,b:unknown,message?:string)=>assert(Object.is(a,b),message),
  notStrictEqual:(a:unknown,b:unknown,message?:string)=>assert(!Object.is(a,b),message),
  fail:(message='Assertion failed')=>{throw new Error(message);},
});
function promisify(fn:(...args:unknown[])=>void) {
  return function(this:unknown,...args:unknown[]) {
    return new Promise((resolve,reject)=>fn.call(this,...args,(error:unknown,result:unknown)=>error?reject(error):resolve(result)));
  };
}
function createHash(name:string) {
  const algorithm = name.toLowerCase().replace('-','');
  const hash = algorithm==='sha256'?sha256.create():algorithm==='sha384'?sha384.create():algorithm==='sha512'?sha512.create():unsupported('crypto.createHash('+name+')');
  return {
    update(value:string|Uint8Array) { hash.update(typeof value==='string'?Buffer.from(value):value); return this; },
    digest(format?:BufferEncoding) { const bytes=Buffer.from(hash.digest()); return format?bytes.toString(format):bytes; },
  };
}

/** Pure browser adapters. No loader, environment, working directory or machine identity. */
export function nodeModules(random:(length:number)=>Uint8Array) {
  function randomBytes(size:number) {
    if (!Number.isInteger(size) || size<0 || size>65536) throw new RangeError('Random byte limit');
    return size===0?Buffer.alloc(0):Buffer.from(random(size));
  }
  function randomUUID() {
    const b=randomBytes(16);
    b[6]=(b[6]&15)|64; b[8]=(b[8]&63)|128;
    return b.toString('hex').replace(/^(.{8})(.{4})(.{4})(.{4})(.{12})$/,'$1-$2-$3-$4-$5');
  }
  const posix = {...path,resolve:(...parts:string[])=>path.resolve('/',...parts),
    relative:(from:string,to:string)=>path.relative(path.resolve('/',from),path.resolve('/',to))};
  const os = {platform:()=> 'darwin',type:()=> 'Darwin',arch:()=> 'arm64',endianness:()=> 'LE',EOL:'\n',
    homedir:()=>unsupported('os.homedir (private)'),tmpdir:()=>unsupported('os.tmpdir (private)')};
  const modules = new Map<string,unknown>([
    ['url',{URL:WebAddress,URLSearchParams:SearchParams}],['path',Object.assign(posix,{posix})],['path/posix',posix],['querystring',querystring],['os',os],
    ['buffer',{Buffer}],['events',Object.assign(EventEmitter,{EventEmitter})],['string_decoder',{StringDecoder}],
    ['assert',Object.assign(strict,{strict})],['assert/strict',strict],['util',{promisify,TextEncoder,TextDecoder}],
    ['crypto',{createHash,randomBytes,randomUUID}],['timers',{setTimeout,setInterval,clearTimeout,clearInterval}],
    ['timers/promises',{setTimeout:(ms:number,value:unknown)=>new Promise(resolve=>setTimeout(()=>resolve(value),ms))}],
  ]);
  Object.assign(globalThis,{URL:WebAddress,URLSearchParams:SearchParams,Buffer,crypto:{randomUUID},
    btoa:(s:string)=>Buffer.from(s,'latin1').toString('base64'),atob:(s:string)=>Buffer.from(s,'base64').toString('latin1')});
  return (name:string)=>modules.get(name)??unsupported(name);
}
