import { flushEffects, hasTimers } from './globals';
import { encode, decode } from 'cborg';
import * as React from 'react';
import { create, type ReactTestRendererJSON } from 'react-test-renderer';
import { nodeModules } from './adapters';
import { createAPI, type Exchange } from './api';

type Node = ReactTestRendererJSON;
type Event = { t: string; tr?: { a?: string }; v?: { v: string | boolean }; i?: string; m?: string; f?: { i: string; v: { v: string | boolean } }[] };
type Fields = Record<string, string | boolean>;
type Handler = (fields: Fields) => unknown;
const text = (value: unknown): string => {
  if (typeof value === 'string' || typeof value === 'number') return String(value);
  if (value && typeof value === 'object' && 'value' in value) return text(value.value);
  return '';
};
function children(node: Node | undefined): Node[] {
  return (node?.children ?? []).filter((child): child is Node => typeof child !== 'string');
}
function mount(element?: React.ReactElement) {
  if (!element) return undefined;
  const tree = create(element).toJSON();
  if (Array.isArray(tree)) throw new Error('Expected one view');
  return tree ?? undefined;
}
function labels(element?: React.ReactElement) {
  return children(mount(element)).filter(node => node.type !== 'Separator').map(({ props }) => ({
    l: text(props.title), v: text(props.text ?? props.target),
  }));
}
type Shortcut = { modifiers: string[]; key: string };
function shortcut(binding?: Shortcut | { macOS?: Shortcut }) {
  if (!binding) return '';
  const key = 'key' in binding ? binding : binding.macOS;
  if (!key) return '';
  const bits = new Set(key.modifiers);
  return (bits.has('ctrl') ? '⌃' : '') + (bits.has('opt') ? '⌥' : '') +
    (bits.has('cmd') ? '⌘' : '') + (bits.has('shift') ? '⇧' : '') + key.key.toUpperCase();
}
function field({ type, props, ...node }: Node) {
  if (!['text', 'area', 'secret', 'check', 'drop'].includes(type)) throw new Error('Unsupported: Form.' + type);
  const common = { t: type, i: text(props.id), l: text(props.title ?? props.label), er: text(props.error) };
  const value = props.value ?? props.defaultValue;
  if (type === 'check') return { ...common, v: Boolean(value) };
  if (type === 'drop') return { ...common, v: text(value), o: children({ type, props, ...node }).map(({ props: choice }) => ({
    v: text(choice.value), l: text(choice.title),
  })) };
  return { ...common, ph: text(props.placeholder), ...(type === 'secret' ? {} : { v: text(value) }) };
}

function session(source: string, query: string, exchange: Exchange, initial: Event, random:(size:number)=>Uint8Array) {
  const stack: ReturnType<typeof create>[] = [];
  const push = (view: React.ReactElement) => {
    if (stack.length >= 12) throw new Error('Navigation limit');
    stack.push(create(view));
  };
  const pop = () => { if (stack.length > 1) stack.pop()?.unmount(); };
  const launch = initial.t === 'launch' ? JSON.parse(initial.tr?.a ?? '{}') : {};
  const { api, config, fetch, back } = createAPI(exchange, push, pop, launch.preferences);
  Object.assign(api,{node:nodeModules(random)});
  Object.assign(globalThis, { fetch });
  const module = { exports: { default: undefined } };
  // Code and launcher input never share a source string. There is no Node loader.
  Function('module', 'exports', 'React', 'api', source)(module, module.exports, React, api);
  const command = module.exports.default;
  if (typeof command !== 'function') throw new Error('Missing default command');
  const args = Object.fromEntries((config.arguments ?? []).map((key, i) => [key, query.split(' ')[i] ?? '']));
  const props = { arguments: launch.arguments ?? args, launchType: 'userInitiated' };
  if (config.mode !== 'no-view') push(React.createElement(command, props));
  const handlers = new Map<string, Handler>();
  let submit: Handler | undefined;
  function actions(element?: React.ReactElement, item = '') {
    const panel = mount(element);
    if (!panel) return [];
    const nodes = panel.type === 'Panel'
      ? children(panel).flatMap(n => n.type === 'Section' ? children(n) : [n])
      : [panel];
    return nodes.map(({ type, props: p }, index) => {
      const i = 'action-' + index;
      let handle: Handler;
      let title: string;
      switch (type) {
        case 'Copy':
          title = 'Copy to Clipboard';
          handle = async () => { await api.Clipboard.copy(p.content); await p.onCopy?.(); };
          break;
        case 'Paste':
          title = 'Paste';
          handle = async () => { await api.Clipboard.paste(p.content); await p.onPaste?.(); };
          break;
        case 'Open': title = 'Open in Browser'; handle = () => api.open(p.url); break;
        case 'Push': title = 'Show Details'; handle = () => push(p.target); break;
        case 'Submit': title = 'Submit'; handle = submit = p.onSubmit; break;
        case 'Action': title = 'Run'; handle = () => p.onAction(); break;
        default: throw new Error('Unsupported: Action.' + type);
      }
      handlers.set(item + ':' + i, handle);
      return { i, t: text(p.title) || title, sc: shortcut(p.shortcut) };
    });
  }
  const draw = () => {
    handlers.clear();
    submit = undefined;
    const root = stack[stack.length - 1].toJSON();
    if (!root || Array.isArray(root)) throw new Error('Missing view');
    const p = root.props;
    const common = { bk: stack.length > 1, ld: Boolean(p.isLoading), a: actions(p.actions) };
    const title = text(p.navigationTitle) || text(Reflect.get(api.environment,'subtitle'));
    if (root.type === 'Detail') return { ...common, t: 'detail', ti: title, md: text(p.markdown), mt: labels(p.metadata) };
    if (root.type === 'Form') return {
      ...common, t: 'form', ti: [title,...children(root).filter(c=>c.type==='Description').map(c=>text(c.props.text))].filter(Boolean).join(' · '),
      sb: common.a[0]?.t ?? 'Submit',
      f: children(root).filter(c => c.type !== 'Separator' && c.type !== 'Description').map(field),
    };
    if (!['List', 'Grid'].includes(root.type)) throw new Error('Unsupported view: ' + root.type);
    const needle = p.filtering === false || (p.onSearchTextChange && !p.filtering) ? '' : query.toLowerCase();
    let ordinal = 0;
    let count = 0;
    let remaining = 54000 - encode(common).length;
    function row(node: Node) {
      if (node.type !== 'Item') throw new Error('Unsupported item: ' + node.type);
      const item = node.props;
      const i = text(item.id) || 'item-' + ordinal;
      ordinal++;
      const t = text(item.title ?? item.content?.value) || i;
      const s = text(item.subtitle);
      const ac = (item.accessories ?? []).map((a: { text?: unknown; tag?: unknown }) => text(a.text ?? a.tag)).join('  ');
      if (![t, s, ac, ...(item.keywords ?? [])].join(' ').toLowerCase().includes(needle)) return [];
      if (count >= 128 || remaining <= 0) return [];
      const detail = mount(item.detail)?.props;
      const md = [text(detail?.markdown), ...labels(detail?.metadata).map(pair => pair.l + ': ' + pair.v)].filter(Boolean).join('\n\n');
      const result = { i, t, s, ac, md, a: actions(item.actions, i) };
      remaining -= encode(result).length;
      if (remaining < 0) return [];
      count++;
      return [result];
    }
    const sc: { t: string; it: ReturnType<typeof row> }[] = [];
    let plain: ReturnType<typeof row> = [];
    const flush = () => { if (plain.length) sc.push({ t: '', it: plain }); plain = []; };
    let em;
    for (const child of children(root)) {
      if (child.type === 'Empty') em = { t: text(child.props.title), m: text(child.props.description) };
      else if (child.type === 'Section') {
        flush();
        const it = children(child).flatMap(row);
        if (it.length) sc.push({ t: text(child.props.title), it });
      } else plain.push(...row(child));
    }
    flush();
    const base = { ...common, ph: text(p.searchBarPlaceholder) || 'Search…', ...(em ? { em } : {}) };
    if (root.type === 'Grid') return { ...base, t: 'grid', co: p.columns ?? 5, it: sc.flatMap(s => s.it) };
    return { ...base, t: 'list', sd: Boolean(p.isShowingDetail), sc };
  };
  let first = true;
  let pending = 0;
  let failure: unknown;
  function track(result: unknown) {
    if (!result) return;
    pending++;
    Promise.resolve(result).then(() => pending--, error => { pending--; failure = error; });
  }
  return async (newQuery: string, event: Event) => {
    query = newQuery;
    if (config.mode === 'no-view') {
      if (first) track(Reflect.apply(command, undefined, [props]));
    } else {
      if (event.t === 'back' && !first) back();
      const root = stack[stack.length - 1].toJSON();
      if (root && !Array.isArray(root) && (event.t === 'query' || (first && query))) {
        track(root.props.onSearchTextChange?.(query));
      }
      if (event.t === 'field' && root && !Array.isArray(root)) {
        const changed = children(root).find(field => field.props.id === event.i);
        if (changed && changed.type !== 'secret') track(changed.props.onChange?.(event.v?.v));
      }
      if (event.t === 'action' || event.t === 'submit') {
        const fields = Object.fromEntries((event.f ?? []).map(f => [f.i, f.v.v]));
        if (event.t === 'submit' && root && !Array.isArray(root)) {
          for (const field of children(root)) {
            if (Object.hasOwn(fields,field.props.id)) field.props.onChange?.(fields[field.props.id]);
          }
          await flushEffects();
        }
        if (first || event.t === 'submit') draw();
        const handle = event.t === 'submit' ? submit ?? handlers.get(':action-0') : handlers.get((event.m ?? '') + ':' + event.i);
        if (!handle) throw new Error('Action is no longer available');
        track(handle(fields));
      }
    }
    first = false;
    await flushEffects();
    return () => {
      if (failure) throw failure;
      // Transient action and metadata renders schedule React housekeeping.
      // They must not keep a static screen ticking forever.
      const tick = pending > 0 || hasTimers();
      const view = config.mode === 'no-view' ? { t: 'detail', md: pending ? 'Running…' : 'Done' } : draw();
      return { view, tick };
    };
  };
}

let live: ReturnType<typeof session> | undefined;
let persistent = false;
export function run(bytes: Uint8Array, exchange: Exchange, random:(size:number)=>Uint8Array) {
  const message = decode(bytes);
  if (!Array.isArray(message)) return;
  let query, payload;
  if (!live) {
    const [file, initial, source, data] = message;
    persistent = file === 'session.ray.js';
    if ((!persistent && file !== 'main.ray.js') || typeof initial !== 'string' || typeof source !== 'string' ||
        !/^\/\/ github\.com\/raycast\/extensions\/[0-9a-f]{40}\n/.test(source) || new TextEncoder().encode(source).length > 65536) return;
    query = initial;
    payload = data;
    try { live = session(source, query, exchange, decode(payload), random); }
    catch (error) {
      exchange(0, encode({ t: 'detail', ti: 'Extension unavailable', md: String(error).slice(0, 256) }));
      return;
    }
  } else {
    [query, payload] = message;
    if (message.length !== 2 || typeof query !== 'string' || !persistent) return;
  }
  const event = decode(payload);
  // JSC drains promises when control returns to C. Publish only after that
  // checkpoint, so a continuation cannot emit a call after a final frame.
  let snapshot: Awaited<ReturnType<typeof live>> | undefined;
  let fault: unknown;
  live(query, event).then(next => { snapshot = next; }, error => { fault = error; });
  return () => {
    try {
      if (!snapshot) throw fault ?? new Error('Extension did not finish rendering');
      const { view, tick } = snapshot();
      const body = encode(view);
      if (body.length > 65536) throw new Error('View exceeds 64 KiB');
      exchange(persistent && tick ? 254 : 0, body);
    } catch (error) {
      exchange(0, encode({ t: 'detail', ti: 'Extension unavailable', md: String(error).slice(0, 256) }));
    }
    return persistent;
  };
}
