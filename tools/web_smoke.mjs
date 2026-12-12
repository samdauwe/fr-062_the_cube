#!/usr/bin/env node
// Dependency-free browser smoke test of the WebAssembly player.
//
//   web_smoke.mjs <dist directory> <chrome executable>
//
// Serves <dist> over HTTP, loads index.html?smoke=1 in headless Chrome (software WebGL 2 through SwiftShader, so no GPU is needed),
// lets the player run its self-test (cube --smoke: context, one frame judged by pixels, capability probe, data package) and reads the
// resulting page (&fxtest=1 also runs the post effects against the original's HLSL evaluated in software): the player's output must say "smoke: ok", the data package must have 11 files, and the page must report success.
// Exit status 0 passed, 1 failed, 77 skipped (no browser or no WebGL 2).
import { spawn } from 'node:child_process';
import { createReadStream } from 'node:fs';
import { stat } from 'node:fs/promises';
import { createServer } from 'node:http';
import { extname, resolve, sep } from 'node:path';

const [distArg, chrome] = process.argv.slice(2);
if (!distArg || !chrome) {
  console.error('usage: web_smoke.mjs <dist directory> <chrome executable>');
  process.exit(2);
}
const dist = resolve(distArg);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm' };

const server = createServer(async (req, res) => {
  const path = resolve(dist, '.' + decodeURIComponent(new URL(req.url, 'http://x').pathname));
  if (path !== dist && !path.startsWith(dist + sep)) { res.writeHead(403).end(); return; }
  try {
    const target = (await stat(path)).isDirectory() ? resolve(path, 'index.html') : path;
    res.writeHead(200, { 'content-type': types[extname(target)] ?? 'application/octet-stream' });
    createReadStream(target).pipe(res);
  } catch {
    res.writeHead(404).end();
  }
});
await new Promise((ok) => server.listen(0, '127.0.0.1', ok));
const url = `http://127.0.0.1:${server.address().port}/index.html?smoke=1&fxtest=1&res=640x360`;

const args = [
  '--headless=new', '--no-sandbox', '--disable-gpu-sandbox', '--no-first-run', '--no-default-browser-check',
  '--window-size=1280,720', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist',
  '--user-data-dir=' + (process.env.TMPDIR ?? '/tmp') + '/cube-web-smoke-' + process.pid,
  '--virtual-time-budget=60000', '--dump-dom', url,
];
let dom = '';
const child = spawn(chrome, args, { stdio: ['ignore', 'pipe', 'ignore'] });
child.stdout.on('data', (d) => { dom += d; });
const timer = setTimeout(() => child.kill('SIGKILL'), 150000);
await new Promise((ok) => child.on('close', ok));
clearTimeout(timer);
server.close();

const text = dom.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&amp;/g, '&');
const log = (text.match(/<pre id="log"[^>]*>([\s\S]*?)<\/pre>/) ?? [, ''])[1];
console.log(log.trim() || '(no player output)');
const status = (text.match(/<p id="status"[^>]*>([\s\S]*?)<\/p>/) ?? [, ''])[1];
if (/does not offer WebGL 2/.test(status)) { console.log('no WebGL 2 in this browser: skipped'); process.exit(77); }
const failures = [];
if (!/smoke: ok/.test(log)) failures.push('the player did not report "smoke: ok"');
if (!/data package 11 files/.test(log)) failures.push('the data package was not opened (11 files expected)');
if (!/document 883 ops on 16 pages, 51 stores, 395 ops reached from root/.test(log)) failures.push('the document was not loaded (883 ops, 395 reached from root expected)');
if (!/textures 10 bitmap and 14 texture operators run \(10 bitmaps, 14 textures, 8 imported\), 16\.7 MB/.test(log)) failures.push('the bitmaps and textures were not built (10 bitmaps, 14 textures, 8 imported, 16.7 MB expected)');
if (!/meshes 63 mesh and 2 BSP operators run \(21 meshes kept, 3158772 faces, 4673104 vertices\), 357\.5 MB/.test(log)) failures.push('the meshes were not built (63 mesh and 2 BSP operators, 21 meshes kept, 3158772 faces, 4673104 vertices, 357.5 MB expected)');
if (!/render graph 196 nodes; 7 frames: 13 cameras rendered, 11 meshes drawn \(11 clusters in view\), 10 effects, 1 2D layers/.test(log)) failures.push('the render graph did not run (196 nodes, 7 frames: 13 cameras, 11 meshes drawn, 10 effects, 1 layer expected)');
// the geometry line: the picture is the 16:9 letterbox of the window, centred; 640x360 was asked for, so it is rendered small and scaled
const g = log.match(/window (\d+)x(\d+), picture (\d+)x(\d+) at \((-?\d+),(-?\d+)\), render 640x360 \(scaled to the picture\)/);
if (!g) {
  failures.push('no geometry line "window WxH, picture ... at (x,y), render 640x360 (scaled to the picture)" (a negative offset is accepted)');
} else {
  const [w, h, pw, ph, x, y] = g.slice(1).map(Number);
  if (w < 200 || h < 150) failures.push(`the window is ${w}x${h}`);
  if (Math.abs(pw * 9 - ph * 16) > 25) failures.push(`the picture ${pw}x${ph} is not 16:9`);
  if (x + pw > w || y + ph > h || Math.abs(x - (w - x - pw)) > 1 || Math.abs(y - (h - y - ph)) > 1) failures.push('the picture is not centred in the window');
  if (pw !== w && ph !== h) failures.push('the picture touches no pair of window edges');
}
if (!/WebGL 2\.0/.test(log)) failures.push('the context is not WebGL 2');
// the post effects: drawn in the demo frames without a GL error, and every shader computes what the original's HLSL does (software evaluation in the player)
if (!/12 effects of 12 drawn, 0 GL errors/.test(log)) failures.push('the effects of the demo frames were not drawn without a GL error (12 of 12 expected)');
if (!/fx-selftest: 28 checks, 0 failed/.test(log)) failures.push('the post-effect shaders do not compute what the original\'s HLSL does (28 checks, 0 failed expected)');
if (!/data-result="ok"/.test(text)) failures.push('the page did not report success');
if (failures.length) {
  for (const f of failures) console.error('FAIL: ' + f);
  process.exit(1);
}
console.log('web smoke test passed');
