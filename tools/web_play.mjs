#!/usr/bin/env node
// Live browser test of the WebAssembly player: headless Chrome driven over the DevTools protocol, dependency-free (Node 22: fetch, WebSocket).
//
//   web_play.mjs [--bench[=STEP]] <dist directory> <chrome executable> [seconds of the run = 28] [resolution = 640x360]
//
// What it does, in order: loads the page, clicks the Start button with a real input event (so Chrome's autoplay policy is the one a visitor
// meets, no --autoplay-policy flag), and watches the player: the loading screen's progress (it must advance in many small steps, never go
// back, and the page must stay responsive: that is what time slicing is for), the start of the demo, and then runs the player's --self-check for
// the given time (the clock against the sound and the wall, pause, resume and 'j' through the real key path). Software WebGL (SwiftShader) is
// slow, so the picture runs at a few frames per second, but the demo clock must still follow the sound.
// Prints the numbers (load time, steps, heap, frames); exit status 0 passed, 1 failed, 77 skipped (no WebGL 2 in the browser).
import { spawn } from 'node:child_process';
import { createReadStream } from 'node:fs';
import { stat } from 'node:fs/promises';
import { createServer } from 'node:http';
import { extname, resolve, sep } from 'node:path';

// --bench: no sound and no click: the player's `--smoke --bench --sweep STEP` (the whole demo drawn at STEP-second steps with the GPU waited for, the frame
// times by part of the demo), at the given resolution. CUBE_CHROME_FLAGS replaces the default software WebGL flags (see below).
const benchArg = process.argv.find((a) => a === '--bench' || a.startsWith('--bench='));
const benchStep = benchArg ? Number(benchArg.split('=')[1] ?? 2) : 0;
const [distArg, chrome, secondsArg, resArg] = process.argv.slice(2).filter((a) => !a.startsWith('--bench'));
if (!distArg || !chrome) {
  console.error('usage: web_play.mjs <dist directory> <chrome executable> [seconds] [WxH]');
  process.exit(2);
}
const seconds = Number(secondsArg ?? 28);
const res = resArg ?? '640x360';
const dist = resolve(distArg);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm' };
const sleep = (ms) => new Promise((ok) => setTimeout(ok, ms));

const server = createServer(async (req, resp) => {
  const path = resolve(dist, '.' + decodeURIComponent(new URL(req.url, 'http://x').pathname));
  if (path !== dist && !path.startsWith(dist + sep)) { resp.writeHead(403).end(); return; }
  try {
    const target = (await stat(path)).isDirectory() ? resolve(path, 'index.html') : path;
    resp.writeHead(200, { 'content-type': types[extname(target)] ?? 'application/octet-stream' });
    createReadStream(target).pipe(resp);
  } catch {
    resp.writeHead(404).end();
  }
});
await new Promise((ok) => server.listen(0, '127.0.0.1', ok));
const url = benchStep
  ? `http://127.0.0.1:${server.address().port}/index.html?res=${res}&smoke=1&bench=${benchStep}`
  : `http://127.0.0.1:${server.address().port}/index.html?res=${res}&selfcheck=1&exitafter=${seconds}`;

const profile = (process.env.TMPDIR ?? '/tmp') + '/cube-web-play-' + process.pid;
const child = spawn(chrome, [
  '--headless=new', '--no-sandbox', '--disable-gpu-sandbox', '--no-first-run', '--no-default-browser-check', '--window-size=1280,720',
  ...(process.env.CUBE_CHROME_FLAGS ? process.env.CUBE_CHROME_FLAGS.split(/\s+/).filter(Boolean) : ['--use-angle=swiftshader', '--enable-unsafe-swiftshader']),
  '--ignore-gpu-blocklist', '--user-data-dir=' + profile,
  '--remote-debugging-port=0', 'about:blank',
], { stdio: ['ignore', 'ignore', 'pipe'] });
const killer = setTimeout(() => child.kill('SIGKILL'), (seconds + 240) * 1000);
const done = (code) => { clearTimeout(killer); child.kill('SIGKILL'); server.close(); process.exit(code); };

const wsUrl = await new Promise((ok, fail) => {
  let buf = '';
  child.stderr.on('data', (d) => {
    buf += d;
    const m = buf.match(/DevTools listening on (ws:\/\/\S+)/);
    if (m) ok(m[1]);
  });
  child.on('close', () => fail(new Error('Chrome ended before it listened')));
});

const ws = new WebSocket(wsUrl);
await new Promise((ok, fail) => { ws.onopen = ok; ws.onerror = () => fail(new Error('no DevTools connection')); });
let nextId = 1;
const pending = new Map();
ws.onmessage = (m) => {
  const msg = JSON.parse(m.data);
  if (msg.id && pending.has(msg.id)) { pending.get(msg.id)(msg); pending.delete(msg.id); }
};
const send = (method, params = {}, sessionId) => new Promise((ok) => {
  const id = nextId++;
  pending.set(id, ok);
  ws.send(JSON.stringify({ id, method, params, sessionId }));
});
const { result: { targetId } } = await send('Target.createTarget', { url: 'about:blank' });
const { result: { sessionId } } = await send('Target.attachToTarget', { targetId, flatten: true });
const page = (method, params) => send(method, params, sessionId);
const evaluate = async (expression) => {
  const r = await page('Runtime.evaluate', { expression, returnByValue: true });
  return r.result?.result?.value;
};
await page('Page.enable');
await page('Page.navigate', { url });
for (let i = 0; i < 200 && (await evaluate('document.readyState')) !== 'complete'; i++) await sleep(100);

if ((await evaluate('document.getElementById("go").disabled')) === true) {
  console.log('no WebGL 2 in this browser: skipped');
  done(77);
}
if (benchStep) {
  // the smoke path starts by itself
}
// the click: a real input event, so that it counts as the user's gesture
const box = await evaluate('(() => { const r = document.getElementById("go").getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()');
const click = (type) => page('Input.dispatchMouseEvent', { type, x: box[0], y: box[1], button: 'left', clickCount: 1 });
if (!benchStep) { // the bench runs the player's smoke path, which starts by itself
  await click('mouseMoved');
  await click('mousePressed');
  await click('mouseReleased');
}
const t0 = Date.now();

const samples = [];
let playingAt = 0, result = null, longestGap = 0, lastPoll = Date.now(), responsive = 0;
for (;;) {
  await sleep(100);
  const now = Date.now();
  // the page answers while the player loads: the gap between two answers is the longest the main thread was blocked
  longestGap = Math.max(longestGap, now - lastPoll);
  lastPoll = now;
  responsive++;
  const state = await evaluate('JSON.stringify({ p: document.body.dataset.progress ?? null, playing: document.body.dataset.playing ?? null, result: document.body.dataset.result ?? null })');
  if (!state) { if (now - t0 > (seconds + 200) * 1000) break; continue; }
  const s = JSON.parse(state);
  if (s.p !== null && (samples.length === 0 || samples[samples.length - 1] !== Number(s.p))) samples.push(Number(s.p));
  if (s.playing && !playingAt) playingAt = now;
  if (s.result) { result = s.result; break; }
  if (now - t0 > (seconds + 200) * 1000) break;
}
const log = (await evaluate('document.getElementById("log").textContent')) ?? '';
const status = (await evaluate('document.getElementById("status").textContent')) ?? '';
if (!benchStep) console.log(log.trim() || '(no player output)');

const failures = [];
const renderer = (await evaluate(`(() => { const gl = document.createElement('canvas').getContext('webgl2'); if (!gl) return 'no WebGL 2'; const e = gl.getExtension('WEBGL_debug_renderer_info'); return e ? gl.getParameter(e.UNMASKED_RENDERER_WEBGL) : '?'; })()`)) ?? '?';
console.log('web_play: browser GPU: ' + renderer);
if (benchStep) {
  if (result === null) failures.push('the bench did not finish in time');
  if (!/smoke: ok/.test(log)) failures.push('the player did not report "smoke: ok"');
  if (!/bench: all/.test(log)) failures.push('no bench table');
  if (!/0 GL errors/.test(log)) failures.push('GL errors in the bench run');
  console.log((log.match(/bench: .*/g) ?? []).join('\n'));
  if (failures.length) {
    for (const f of failures) console.error('FAIL: ' + f);
    done(1);
  }
  console.log('web bench passed');
  done(0);
}
if (result === null) failures.push('the player did not finish in time');
if (!playingAt) failures.push('the demo never started playing (no Module.onPlaying)');
for (let i = 1; i < samples.length; i++) if (samples[i] < samples[i - 1] - 1e-9) failures.push(`the progress went back: ${samples[i - 1]} -> ${samples[i]}`);
if (samples.length < 6) failures.push(`the loading progress moved in only ${samples.length} distinct steps (time slicing should give dozens)`);
if (!/self-check: ok: 0 violations/.test(log)) failures.push('the self-check did not pass: ' + (log.match(/self-check: .*/g) ?? ['no self-check line']).join(' | '));
if (!/pause, resume and 'j' checked/.test(log)) failures.push('the pause / resume / j scenario was not reached (raise the seconds)');
if (!/memory after the warm-up: \d+ MB \(WebAssembly heap/.test(log)) failures.push('no memory report');
if (/GL error|does not compile|failed/i.test(log.replace(/0 failed/g, '').replace(/0 GL errors/g, ''))) failures.push('the log mentions an error');
if (!/cube: drawer: \d+ programs, \d+ geometries, \d+ textures, 0 clusters without usable geometry, 0 GL errors/.test(log)) failures.push('the drawer reports lost geometry or GL errors');
const heap = Number((log.match(/memory at the end: (\d+) MB/) ?? [, '0'])[1]);
if (heap > 1024) failures.push(`the heap is ${heap} MB (budget: under 1 GB)`);
console.log(`web_play: loaded and warmed up in ${playingAt ? ((playingAt - t0) / 1000).toFixed(1) : '?'} s; ${samples.length} progress steps; the page answered every ${longestGap} ms at worst; heap ${heap} MB; page says "${status}"`);
if (failures.length) {
  for (const f of failures) console.error('FAIL: ' + f);
  done(1);
}
console.log('web play test passed');
done(0);
