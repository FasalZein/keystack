import { encode, decode } from 'cborg';
import * as React from 'react';
import { FormValidation, useForm, usePromise } from './hooks';

export type Exchange = (op: number, bytes: Uint8Array) => Uint8Array;
interface Reply { t: string; v?: Uint8Array; c?: { t?: string } }
type Content = string | { text: string };
type Options = { preferences?: object; extensionName?: string; commandName?: string; mode?: string; arguments?: string[] };

function component(name: string, children: object = {}) {
  const render = (props: Record<string, unknown>) => React.createElement(name, props);
  return new Proxy(Object.assign(render, children), {
    get(target, key, receiver) {
      if (typeof key === 'string' && /^[A-Z]/.test(key) && !(key in target)) {
        throw new Error('Unsupported: ' + name + '.' + key);
      }
      return Reflect.get(target, key, receiver);
    },
  });
}
type AlertAction = {title:string; onAction?:()=>unknown};
type Prompt = {title:string;message?:string;primaryAction?:AlertAction;dismissAction?:AlertAction};
const symbols = new Proxy({}, { get: (_, key) => String(key) });
const metadata = component('Metadata', {
  Label: component('Label'), Separator: component('Separator'), Link: component('Link'),
});
const Item = component('Item', { Detail: component('ItemDetail', { Metadata: metadata }) });
const section = component('Section');
const collection = { Item, Section: section, EmptyView: component('Empty') };
const contentText = (input: Content) => typeof input === 'string' ? input : input.text;

export function createAPI(exchange: Exchange, push: (view: React.ReactElement) => void, pop: () => void, preferences: object = {}) {
  const config: Options = {};
  const call = (op: number, value: object) => {
    const reply: Reply = decode(exchange(op, encode(value)));
    if (reply.t === 'err') throw new Error('Host denied or failed operation ' + op);
    return reply;
  };
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();
  const read = (k: string) => {
    const bytes = call(20, { k }).v;
    return bytes?.length ? decoder.decode(bytes) : undefined;
  };
  const write = (k: string, text: string) => { call(21, { o: [{ k, v: encoder.encode(text) }] }); };
  class Cache {
    private readonly prefix: string;
    constructor(options?: { namespace?: string }) {
      this.prefix = 'cache:' + encodeURIComponent(options?.namespace ?? '') + ':';
    }
    get(key: string) {
      const value = read(this.prefix + key);
      return value === undefined ? undefined : JSON.parse(value);
    }
    set(key: string, value: unknown) { write(this.prefix + key, JSON.stringify(value)); }
    remove(key: string) { write(this.prefix + key, ''); }
    has(key: string) { return this.get(key) !== undefined; }
    clear() { call(23, { p: this.prefix }); }
  }
  const LocalStorage = {
    async getItem(key: string) {
      const text = read('local:' + key);
      return text === undefined ? undefined : JSON.parse(text);
    },
    async setItem(key: string, value: string | number | boolean) { write('local:' + key, JSON.stringify(value)); },
    async removeItem(key: string) { write('local:' + key, ''); },
    async clear() { call(23, { p: 'local:' }); },
    async allItems() {
      const result = Object.create(null);
      let after = '';
      for (;;) {
        const entries = decode(exchange(22, encode({ p:'local:', a:after, l:64 })));
        if (entries.t !== 'ent') throw new Error('LocalStorage.allItems denied');
        for (const entry of entries.v) {
          after = entry.k;
          if (entry.v.length) result[entry.k.slice(6)] = JSON.parse(decoder.decode(entry.v));
        }
        if (entries.v.length < 64) return result;
      }
    },
  };
  function useCachedState<T>(key: string, initial: T) {
    const [value, set] = React.useState<T>(() => {
      const text = read('state:' + key);
      return text === undefined ? initial : JSON.parse(text);
    });
    return [value, (next: React.SetStateAction<T>) => {
      const updated = typeof next === 'function' ? (next as (old: T) => T)(value) : next;
      write('state:' + key, JSON.stringify(updated));
      set(() => updated);
    }] as const;
  }
  const Clipboard = {
    async readText() { return call(10, { n: 32768 }).c?.t; },
    async read() { return { text: await Clipboard.readText() }; },
    async copy(input: Content) { call(11, { c: { t: contentText(input) } }); },
    async paste(input: Content) { call(12, { c: { t: contentText(input) }, h: true }); },
  };
  const showHUD = async (message: string) => { call(30, { m: message }); };
  const showToast = async (toast: string | { title: string; message?: string; style?:string }, title?: string, message?:string) => {
    let visible = true;
    const value = typeof toast==='string' ? {style:toast,title:title??toast,message} : {...toast};
    const show = async () => { visible=true; await showHUD([value.title,value.message].filter(Boolean).join(': ')); };
    await show();
    return new Proxy(Object.assign(value,{show, hide:async()=>{visible=false;}}), {
      set(target,key,next) {
        const ok = Reflect.set(target,key,next);
        if (ok && visible && (key==='title' || key==='message')) void show();
        return ok;
      },
    });
  };
  function useCachedPromise(fn:Parameters<typeof usePromise>[0], args:unknown[]=[], options:Parameters<typeof usePromise>[2]={}) {
    const cache = new Cache({namespace:'promise:'+environment.commandName});
    // The storage right is optional. Never transfer cached content between extensions.
    const key = (args:string) => JSON.stringify([String(fn),args]);
    return usePromise(fn,args,options,{
      get(args) { try { return cache.get(key(args)); } catch { return undefined; } },
      set(args,value) { try { if (value!==undefined) cache.set(key(args),value); } catch { /* optional cache */ } },
    });
  }
  let dismiss: (()=>void)|undefined;
  function confirmAlert(prompt:Prompt) {
    if (dismiss || config.mode==='no-view') throw new Error('Unsupported: confirmAlert without an available view');
    return new Promise<boolean>((resolve,reject)=>{
      const finish = (yes:boolean) => {
        if (!dismiss) return;
        dismiss=undefined;
        pop();
        const action = yes ? prompt.primaryAction : prompt.dismissAction;
        Promise.resolve().then(()=>action?.onAction?.()).then(()=>resolve(yes),reject);
      };
      dismiss=()=>finish(false);
      const h=React.createElement;
      push(h(api.Detail,{markdown:[prompt.title,prompt.message].filter(Boolean).join('\n\n'),
        actions:h(api.ActionPanel,null,
          h(api.Action,{title:prompt.dismissAction?.title??'Cancel',onAction:()=>finish(false)}),
          h(api.Action,{title:prompt.primaryAction?.title??'Confirm',onAction:()=>finish(true)}))}));
    });
  }
  const open = async (url: string) => { call(40, { u: url }); };
  const fetch = async (url: string, init: RequestInit = {}) => {
    const method=(init.method??'GET').toUpperCase();
    const entries = Array.isArray(init.headers) ? init.headers : Object.entries(init.headers ?? {});
    const headers = entries.map(([name,v]) => ({ n:name.toLowerCase(), v:String(v) }));
    const body = typeof init.body==='string' ? encoder.encode(init.body) : init.body;
    if (typeof url !== 'string' || Object.keys(init).some(k => !['method','headers','body'].includes(k)) ||
        !['GET','HEAD','POST','PUT','PATCH','DELETE'].includes(method) || headers.length>16 ||
        (body!=null && (!(body instanceof Uint8Array) || body.length>32768 || method==='GET' || method==='HEAD'))) {
      throw new Error('Unsupported: fetch options (text or byte bodies up to 32 KiB)');
    }
    const bytes = call(1, { u:url, to:5000, ...(method==='GET'?{}:{m:method}),
      ...(headers.length?{h:headers}:{}), ...(body?{b:body}:{}) }).v;
    if (!bytes) throw new Error('Missing HTTP body');
    const [status, data] = decode(bytes);
    const text = decoder.decode(data);
    return { status, ok:status >= 200 && status < 300, url, text: async () => text, json: async () => JSON.parse(text) };
  };
  function useFetch(url: string, options: RequestInit & { execute?: boolean; parseResponse?: (response: Awaited<ReturnType<typeof fetch>>) => Promise<unknown> } = {}) {
    const [state, set] = React.useState<{isLoading:boolean;data?:unknown;error?:unknown}>({isLoading:true});
    const generation = React.useRef(0);
    const revalidate = async () => {
      const version = ++generation.current;
      set(old => ({...old,isLoading:true}));
      try {
        const response = await fetch(url, {method:options.method,headers:options.headers,body:options.body});
        if (!response.ok && !options.parseResponse) throw new Error('HTTP ' + response.status);
        const data = await (options.parseResponse ? options.parseResponse(response) : response.json());
        if (generation.current === version) set({isLoading:false,data});
      } catch(error) {
        if (generation.current === version) set({isLoading:false,error});
      }
    };
    React.useEffect(() => {
      if (options.execute !== false) void revalidate();
      return () => { generation.current++; };
    }, [url,options.execute]);
    return {...state,revalidate};
  }
  const environment = { extensionName: '', commandName: '', isDevelopment: false, appearance: 'dark', launchType: 'userInitiated' };
  const api = {
    // Keep named imports on the proxy instead of a bundler-generated copy.
    __esModule:true,
    configure(options: Options) {
      Object.assign(config, options);
      environment.extensionName = config.extensionName ?? '';
      environment.commandName = config.commandName ?? '';
    },
    environment, Cache, LocalStorage, Clipboard, open, showHUD, showToast, useCachedState,
    async updateCommandMetadata({subtitle}:{subtitle?:string}) { Object.assign(environment,{subtitle}); },
    // Use local symbols. Looking up a remote icon would disclose the requested address.
    getFavicon:()=> 'Globe', getAvatarIcon:()=> 'Person',
    async getSelectedText():Promise<never> { throw new Error('Selected text is not available to Raycast commands'); },
    async launchCommand():Promise<never> { throw new Error('Launching another command is not supported'); },
    async openExtensionPreferences():Promise<never> { throw new Error('Open Settings, then Extensions to change this command'); },
    usePromise, useCachedPromise, FormValidation, useForm, confirmAlert,
    Alert:{ActionStyle:symbols}, Image:{Mask:symbols},
    useLocalStorage(key:string,initial:unknown) {
      const [value,set] = React.useState<unknown>(()=>{
        const entry=read('local:'+key);
        return entry===undefined ? initial : JSON.parse(entry);
      });
      return {value,isLoading:false,
        async setValue(next:string|number|boolean){ await LocalStorage.setItem(key,next); set(next); },
        async removeValue(){ await LocalStorage.removeItem(key); set(undefined); },
      };
    },
    getPreferenceValues: () => ({ ...config.preferences, ...preferences }), useNavigation: () => ({ push, pop }),
    useFetch, showFailureToast: (error: unknown) => showHUD(String(error)), LaunchType: { UserInitiated:'userInitiated' },
    Icon: symbols, Color: symbols, Toast: { Style: symbols },
    Keyboard: { Shortcut: { Common: { Copy: { modifiers: ['cmd'], key: 'c' }, CopyName: { modifiers: ['cmd','shift'], key: 'c' } } } },
    List: component('List', collection), Grid: component('Grid', {...collection,Inset:symbols}),
    Detail: component('Detail', { Metadata: metadata }),
    Form: component('Form', {
      TextField: component('text'), TextArea: component('area'), PasswordField: component('secret'),
      Checkbox: component('check'), Dropdown: component('drop', { Item: component('Choice') }),
      Separator: component('Separator'), Description: component('Description'),
    }),
    ActionPanel: component('Panel', { Section: section }),
    Action: component('Action', {
      CopyToClipboard: component('Copy'), Paste: component('Paste'), OpenInBrowser: component('Open'),
      Push: component('Push'), SubmitForm: component('Submit'),
    }),
  };
  const exposed = new Proxy(api, {
    get(target, key, receiver) {
      if (typeof key === 'string' && !(key in target)) throw new Error('Unsupported: @raycast/api.' + key);
      return Reflect.get(target, key, receiver);
    },
  });
  return { api: exposed, config, fetch, back:()=>dismiss ? dismiss() : pop() };
}
