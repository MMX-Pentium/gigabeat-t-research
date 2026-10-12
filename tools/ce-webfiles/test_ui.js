// Exercise the shipped browser script with a small in-memory DOM and HTTP fixture.
// No device connection or filesystem mutation is performed by the UI fixture.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const html = fs.readFileSync(__dirname + '/index.html', 'utf8');
const scripts = [...html.matchAll(/<script\b[^>]*>([\s\S]*?)<\/script>/gi)].map(x => x[1]);
assert.equal(scripts.length, 1);
class Element {
  constructor(tag) { this.tagName = tag; this.children = []; this.hidden = false; this.value = ''; this.files = []; this.textContent = ''; }
  append(...items) { this.children.push(...items); }
  replaceChildren(...items) { this.children = items; }
}
const elements = new Map(['#key', '#msg', '#login', 'main', '#where', '#rows', '#file'].map(k => [k, new Element(k)]));
const requests = [];
let confirmation = true, prompted = null;
const context = vm.createContext({
  URLSearchParams, location: {search: ''},
  document: {querySelector: s => { assert(elements.has(s), 'Unexpected selector: ' + s); return elements.get(s); }, createElement: s => new Element(s)},
  confirm: () => confirmation, prompt: () => prompted,
  fetch: async (target, options) => {
    const u = new URL(target, 'http://fixture:8080');
    requests.push({target, options, op: u.pathname.slice(1), query: u.searchParams});
    const authorized = u.searchParams.get('token') === '1234567890abcdef1234567890abcdef';
    const path = u.searchParams.get('path');
    const files = path === '' ? [{name: 'Hard Disk', directory: true}, {name: 'Hard Disk2', directory: true}] : [{name: '日本語 & test.bin', directory: false, size: 1536}, {name: '<img onerror=alert(1)>', directory: false, size: 0}, {name: 'folder', directory: true}];
    return {ok: authorized, json: async () => authorized ? {files, truncated: false} : {error: 'Token required', code: 5}};
  }
});
vm.runInContext(scripts[0], context, {filename: 'index.html'});
const evaluate = code => vm.runInContext(code, context);
const el = key => elements.get(key);
async function main() {
  el('#key').value = 'bad';
  evaluate('login()');
  await new Promise(setImmediate);
  assert.match(el('#msg').textContent, /Token required/);
  el('#key').value = '1234567890abcdef\n1234567890abcdef';
  evaluate('path=""; login()');
  await new Promise(setImmediate);
  assert.equal(el('#rows').children.length, 2);
  assert.equal(el('#login').hidden, true);
  await evaluate('path="Hard Disk2/firmware"; load()');
  assert.equal(requests.at(-1).query.get('path'), 'Hard Disk2/firmware');
  assert(!requests.at(-1).target.includes('+'), 'Backend URL decoder must receive percent-encoded spaces');
  const rows = el('#rows').children;
  assert.equal(rows[0].children[0].children[0].textContent, '日本語 & test.bin');
  assert.equal(rows[1].children[0].children[0].textContent, '<img onerror=alert(1)>');
  const download = new URL(rows[0].children[0].children[0].href, 'http://fixture:8080');
  assert.equal(download.searchParams.get('path'), 'Hard Disk2/firmware/日本語 & test.bin');
  confirmation = false;
  const before = requests.length;
  await evaluate('remove("Hard Disk2/firmware/test.bin", "test.bin", false)');
  assert.equal(requests.length, before, 'Cancelled deletion must send no request');
  confirmation = true;
  await evaluate('remove("Hard Disk2/firmware/test.bin", "test.bin", false)');
  assert(requests.some(x => x.op === 'delete' && x.options.method === 'POST'));
  prompted = '変更後.bin';
  await evaluate('rename("Hard Disk2/firmware/test.bin", "test.bin")');
  assert(requests.some(x => x.op === 'rename' && x.query.get('name') === '変更後.bin'));
  prompted = '新規フォルダー';
  await evaluate('mkdir()');
  assert(requests.some(x => x.op === 'mkdir' && x.query.get('name') === '新規フォルダー'));
  const file = {name: '転送 & test.bin'};
  el('#file').files = [file];
  await evaluate('upload()');
  assert(requests.some(x => x.op === 'upload' && x.query.get('name') === file.name && x.options.body === file));
  await evaluate('up()');
  await new Promise(setImmediate);
  assert.equal(requests.at(-1).query.get('path'), 'Hard Disk2');
  console.log('Browser script: token login, disk navigation, UTF-8 names, safe text rendering, download URL, upload, rename, mkdir and confirmed deletion passed.');
}
main().catch(e => { console.error(e); process.exitCode = 1; });
