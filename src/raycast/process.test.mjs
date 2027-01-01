// Drive the actual sandboxed process. Use a different CBOR implementation from the guest.
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import assert from 'node:assert/strict';
import { test } from 'node:test';
import cbor from 'cbor';

function frame(value) {
  const body = cbor.encode(value);
  const n = Buffer.alloc(4);
  n.writeUInt32LE(body.length);
  return Buffer.concat([n, body]);
}

const prefix = Buffer.from('#');
const pin = '// github.com/raycast/extensions/' + 'a'.repeat(40) + '\n';
function invoke(input) {
  const child = spawnSync('../../.build/keystack-raycast', { input, timeout: 5000 });
  assert.ifError(child.error);
  assert.equal(child.stdout[0], 43, child.stderr.toString());
  return child;
}
function turn(source, event = { t: 'query' }, replies = []) {
  return invoke(Buffer.concat([prefix, frame(['main.ray.js', event.q ?? '', pin + source, cbor.encode(event)]), ...replies.map(frame)]));
}
function messages(child) {
  assert.equal(child.status, 0, child.stderr.toString());
  let body = child.stdout.subarray(1);
  const out = [];
  while (body.length) {
    const n = body.readUInt32LE(1);
    assert(n <= 65536 && body.length >= 5 + n);
    out.push([body[0], cbor.decodeFirstSync(body.subarray(5, n + 5))]);
    body = body.subarray(5 + n);
  }
  return out;
}

test('one child keeps mount effects, promises, timers, actions and nested navigation alive', () => {
  const command =
    'const h=React.createElement;module.exports.default=()=>{const [n,set]=React.useState(0);' +
    'React.useEffect(()=>{set(1);setTimeout(()=>set(x=>x+1),0)},[]);' +
    'return h(api.Detail,{markdown:String(n),actions:h(api.ActionPanel,null,' +
    'h(api.Action,{title:"increment",onAction:async()=>{await Promise.resolve();set(x=>x+1)}}),' +
    'h(api.Action.Push,{target:h(api.Detail,{markdown:"nested"})}))})}';
  const events = [{t:'action',i:'action-0'}, {t:'action',i:'action-1'}, {t:'back'}, {t:'query',q:'edited'}];
  const child = invoke(Buffer.concat([prefix, frame(['session.ray.js','',pin + command,cbor.encode({t:'query'})]),
    ...events.map(event => frame([event.q ?? '',cbor.encode(event)]))]));
  assert.deepEqual(messages(child).map(([,v])=>[v.md,v.bk]),[['2',false],['3',false],['nested',true],['3',false],['3',false]]);
});

test('bad length, truncation, unpinned and over-limit source never publish a frame', () => {
  for (const child of [invoke(Buffer.from([35, 1, 0, 2, 0])), invoke(Buffer.from([35, 3, 0, 0, 0, 1])),
    invoke(Buffer.concat([prefix, frame(['main.ray.js', '', 'throw 1', cbor.encode({ t: 'query' })])])),
    turn(' '.repeat(65537))]) {
    assert.notEqual(child.status, 0);
    assert.equal(child.stdout.length, 1);
  }
});

test('endless code is reaped, next command returns ABI data without ambient host globals', () => {
  const dead = turn('for (;;) {}');
  assert.notEqual(dead.status, 0);
  assert.equal(dead.stdout.length, 1);
  const [[op, view]] = messages(turn(
    'module.exports.default = () => React.createElement(api.Detail, {markdown:[typeof process,typeof Deno,typeof Bun,typeof require,typeof window].join()})'));
  assert.equal(op, 0);
  assert.equal(view.t, 'detail');
  assert.equal(view.md, Array(5).fill('undefined').join());
});

test('filter before limiting rows and replay the selected action through the broker', () => {
  const command =
    'module.exports.default = () => React.createElement(api.List, null, Array.from({length: 256}, (_,i) => ' +
    'React.createElement(api.List.Item, {key:i,title:"Row "+i, actions:React.createElement(api.Action.CopyToClipboard,{content:"✅"+i})})))';
  const [[, first]] = messages(turn(command));
  assert(first.sc[0].it.length <= 128);
  const [[, filtered]] = messages(turn(command, { t: 'query', q: '255' }));
  assert.equal(filtered.sc[0].it.length, 1);
  const [row] = filtered.sc[0].it;
  assert.equal(row.t, 'Row 255');
  const [call, [op]] = messages(turn(command, { t: 'action', q: '255', m: row.i, i: row.a[0].i }, [{ t: 'ok' }]));
  assert.deepEqual(call, [11, { c: { t: '✅255' } }]);
  assert.equal(op, 0);
});

test('host denial and absent interface are visible, not process failures', () => {
  const [[, missing]] = messages(turn('module.exports.default = () => api.MenuBarExtra.Item'));
  assert.match(missing.md, /@raycast\/api.MenuBarExtra/);
  const [request, [, failure]] = messages(turn(
    'api.configure({mode:"no-view"}); module.exports.default = () => api.Clipboard.readText()',
    { t: 'query' }, [{ t: 'err' }]));
  assert.deepEqual(request, [10, { n: 32768 }]);
  assert.match(failure.md, /denied/);
});

test('form submission and no-view arguments reach their intended host operations', () => {
  const form =
    'module.exports.default = () => React.createElement(api.Form, {actions:React.createElement(api.Action.SubmitForm,' +
    '{onSubmit: fields => api.showHUD(fields.title)})}, React.createElement(api.Form.TextField,{id:"title",title:"Name"}))';
  const [toast, [, view]] = messages(turn(form, { t: 'submit', f: [{ i: 'title', v: { t: 'text', v: 'Demo' } }] }, [{ t: 'ok' }]));
  assert.deepEqual(toast, [30, { m: 'Demo' }]);
  assert.equal(view.f[0].i, 'title');
  const [open] = messages(turn(
    'api.configure({mode:"no-view",arguments:["url"]}); module.exports.default = p => api.open(p.arguments.url)',
    { t: 'query', q: 'https://example.org' }, [{ t: 'ok' }]));
  assert.deepEqual(open, [40, { u: 'https://example.org' }]);
});

test('typed launch preserves whitespace and a controlled form pushes its latest values', () => {
  const source =
    'const h=React.createElement; module.exports.default=({arguments:args})=>{const [value,set]=React.useState(args.name);' +
    'return h(api.Form,{actions:h(api.Action.Push,{target:h(api.Detail,{markdown:value})})},' +
    'h(api.Form.TextField,{id:"name",title:"Name",value,onChange:set}))}';
  const start = {t:'launch',tr:{a:JSON.stringify({arguments:{name:'two words'}})}};
  const events = [{t:'submit',f:[{i:'name',v:{t:'text',v:'Edited'}}]}, {t:'back'}];
  const [a,b,c] = messages(invoke(Buffer.concat([prefix, frame(['session.ray.js','',pin+source,cbor.encode(start)]),
    ...events.map(e => frame(['',cbor.encode(e)]))])));
  assert.equal(a[1].f[0].v,'two words');
  assert.equal(b[1].md,'Edited');
  assert.equal(c[1].f[0].v,'Edited');
});

test('idle views stop requesting ticks after passive effects and a live field change is visible', () => {
  const source =
    'const h=React.createElement;module.exports.default=()=>{const [s,set]=React.useState("");' +
    'return h(api.Form,{navigationTitle:s,actions:h(api.Action.SubmitForm,{onSubmit:()=>{}})},' +
    'h(api.Form.TextField,{id:"name",value:s,onChange:set}))}';
  const events = [{t:'field',i:'name',v:{t:'text',v:'before submit'}}, {t:'cont'}];
  const [,changed, idle] = messages(invoke(Buffer.concat([prefix,frame(['session.ray.js','',pin+source,cbor.encode({t:'query'})]),
    ...events.map(event => frame(['',cbor.encode(event)]))])));
  assert.equal(changed[1].ti, 'before submit');
  assert.equal(idle[0], 0);
});

test('Grid push and back map to plugin views; a GET uses only the request broker', () => {
  const source =
    'module.exports.default = () => React.createElement(api.Grid, {columns:3}, ' +
    'React.createElement(api.Grid.Item, {id:"one", title:"One", actions:React.createElement(api.Action.Push, ' +
    '{target:React.createElement(api.Detail,{markdown:"**Day**"})})}))';
  const [[, first]] = messages(turn(source));
  assert.equal(first.t, 'grid');
  assert.equal(first.co, 3);
  const [[, detail]] = messages(turn(source, { t: 'action', i: first.it[0].a[0].i, m: 'one' }));
  assert.equal(detail.md, '**Day**');
  assert.equal(detail.bk, true);
  assert.deepEqual(messages(turn(source, { t: 'back' })), [[0, first]]);
  const [get, toast] = messages(turn(
    'api.configure({mode:"no-view"}); module.exports.default = async () => api.showHUD(await (await fetch("https://example.org")).text())',
    { t: 'query' }, [{ t: 'b', v: cbor.encode([200,Buffer.from('Demo')]) }, { t: 'ok' }]));
  assert.deepEqual(get, [1, { u: 'https://example.org', to: 5000 }]);
  assert.deepEqual(toast, [30, { m: 'Demo' }]);
});

test('promise and form hooks render data, validate submission, and dismiss confirmation safely', () => {
  const source =
    'const h=React.createElement;module.exports.default=()=>{'+
    'const {data}=api.usePromise(async a=>a+1,[6]);'+
    'const f=api.useForm({validation:{name:api.FormValidation.Required},onSubmit:async v=>{'+
    'if(await api.confirmAlert({title:"Save?"}))await api.showHUD(v.name)}});'+
    'return h(api.Form,{navigationTitle:String(data),actions:h(api.Action.SubmitForm,{onSubmit:f.handleSubmit})},'+
    'h(api.Form.TextField,{...f.itemProps.name,title:"Name"}))}';
  const submit = v=>frame(['',cbor.encode({t:'submit',f:[{i:'name',v:{t:'text',v}}]})]);
  const child = invoke(Buffer.concat([prefix,frame(['session.ray.js','',pin+source,cbor.encode({t:'launch'})]),
    submit(''),submit('Demo'),frame(['',cbor.encode({t:'back'})]),submit('Demo'),
    frame(['',cbor.encode({t:'action',i:'action-1'})]),frame({t:'ok'})]));
  const [start,invalid,prompt,dismissed,,toast,done]=messages(child);
  assert.equal(start[1].ti,'7');
  assert.match(invalid[1].f[0].er,/required/i);
  assert.equal(prompt[1].a[0].t,'Cancel');
  assert.equal(dismissed[1].t,'form');
  assert.deepEqual(toast,[30,{m:'Demo'}]);
  assert.equal(done[1].t,'form');
});

test('pure Node adapters agree with local Node without exposing a host process', () => {
  const [[,view]]=messages(turn(
    'const node=api.node;const c=node("crypto"),p=node("path");'+
    'module.exports.default=()=>React.createElement(api.Detail,{markdown:JSON.stringify(['+
    'p.join("a","b","..","c"),p.resolve("a"),node("querystring").stringify({a:"A B"}),'+
    'node("buffer").Buffer.from("abc").toString("base64"),c.createHash("sha256").update("abc").digest("hex"),'+
    'typeof process,c.randomUUID(),c.randomBytes(16).length])})'));
  const [path,resolved,query,b64,hash,processType,uuid,count]=JSON.parse(view.md);
  assert.deepEqual([path,resolved,query,b64,hash,processType,count],['a/c','/a','a=A%20B',Buffer.from('abc').toString('base64'),
    createHash('sha256').update('abc').digest('hex'),'undefined',16]);
  assert.match(uuid,/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/);
});

test('POST forwards its bounded bytes, method and headers through the same broker as GET', () => {
  const [request,[,result]]=messages(turn(
    'api.configure({mode:"no-view"});module.exports.default=()=>fetch("https://example.org/",'+
    '{method:"post",headers:{"Content-Type":"application/json"},body:"{}"})',
    {t:'launch'},[{t:'b',v:cbor.encode([201,Buffer.from('[]')])}]));
  assert.deepEqual(request,[1,{u:'https://example.org/',m:'POST',to:5000,h:[{n:'content-type',v:'application/json'}],b:Buffer.from('{}')}]);
  assert.equal(result.md,'Done');
});

test('storage namespaces differ, and a guest cannot flood the broker beyond 32 calls', () => {
  const prefix = 'api.configure({mode:"no-view"}); module.exports.default = async () => {';
  const [local, cache] = messages(turn(prefix +
    'await api.LocalStorage.setItem("n",42);new api.Cache().set("n","42");}', { t: 'query' }, [{t:'ok'}, {t:'ok'}]));
  assert.deepEqual(local, [21, { o: [{ k: 'local:n', v: Buffer.from('42') }] }]);
  assert.deepEqual(cache, [21, { o: [{ k: 'cache::n', v: Buffer.from('"42"') }] }]);
  const flood = turn(prefix + 'for(let i=0;i<33;i++) await api.showHUD("demo");}',
    { t: 'query' }, Array(33).fill({ t: 'ok' }));
  assert.notEqual(flood.status, 0);
  const one = Buffer.concat([Buffer.from([30]), frame({m: 'demo'})]);
  assert.deepEqual(flood.stdout.subarray(1), Buffer.concat(Array(32).fill(one)));
});
