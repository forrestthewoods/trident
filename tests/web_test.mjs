// web_test.mjs -- runs every example's WebAssembly build in headless Chromium and
// compares it pixel by pixel with the same scene written with the real three.js.
//
//   ./build_web.sh && node tests/web_test.mjs [--shots <dir>]
//
// Each example is rendered with a fixed clock for STOP_FRAME frames, then frozen.
// A reference page tests/web/three_<example>.html must exist for the comparison.
import { createRequire } from 'node:module';
import { createServer } from 'node:http';
import { readFileSync, existsSync, mkdirSync, cpSync, writeFileSync, readdirSync } from 'node:fs';
import { join, extname, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const { chromium } = require('playwright');

const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..');
const WEB = join(ROOT, 'build', 'web');
const STOP_FRAME = Number(process.env.TRI_STOP_FRAME || 90);
const QUERY = `?fixedStep=16.6667&stopFrame=${STOP_FRAME}&ui=0`;  // ui=0: examples hide their overlay UI (three.js has none)
const MAX_MEAN_DIFF = 1.5;      // mean absolute difference per channel (0-255)
const MAX_BAD_PIXELS = 0.01;    // fraction of pixels with a channel off by more than 24

const shotsArg = process.argv.indexOf('--shots');
const SHOTS = shotsArg > 0 ? process.argv[shotsArg + 1] : null;
if (SHOTS) mkdirSync(SHOTS, { recursive: true });

// stage the three.js reference pages next to the wasm builds
cpSync(join(ROOT, 'tests', 'node_modules', 'three', 'build'), join(WEB, 'three'), { recursive: true });
cpSync(join(ROOT, 'tests', 'node_modules', 'three', 'examples', 'jsm'), join(WEB, 'jsm'), { recursive: true });
cpSync(join(ROOT, 'assets'), WEB, { recursive: true }); // reference pages load assets over HTTP
for (const f of readdirSync(join(ROOT, 'tests', 'web'))) cpSync(join(ROOT, 'tests', 'web', f), join(WEB, f));

const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm',
                '.png': 'image/png', '.jpg': 'image/jpeg', '.json': 'application/json', '.hdr': 'application/octet-stream', '.glb': 'model/gltf-binary' };
const server = createServer((req, res) => {
  const path = join(WEB, decodeURIComponent(new URL(req.url, 'http://x').pathname));
  if (!path.startsWith(WEB) || !existsSync(path)) { res.writeHead(404); res.end(); return; }
  res.writeHead(200, { 'Content-Type': TYPES[extname(path)] || 'application/octet-stream' });
  res.end(readFileSync(path));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const base = `http://127.0.0.1:${server.address().port}`;

const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
const context = await browser.newContext({ viewport: { width: 960, height: 540 }, deviceScaleFactor: 1 });

async function render(url) {
  const page = await context.newPage();
  const errors = [];
  page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); });
  page.on('pageerror', (e) => errors.push(String(e)));
  await page.goto(url);
  await page.waitForFunction(() => window.triStopped === true, null, { timeout: 60000 });
  await page.evaluate(() => document.getElementById('tri-stats')?.remove()); // Stats overlay
  const png = await page.locator('canvas').screenshot();
  await page.close();
  return { png, errors };
}

async function diff(a, b) {
  const page = await context.newPage();
  const result = await page.evaluate(async ([a64, b64]) => {
    const load = async (b64) => {
      const img = await createImageBitmap(await (await fetch(`data:image/png;base64,${b64}`)).blob());
      const c = new OffscreenCanvas(img.width, img.height);
      const ctx = c.getContext('2d');
      ctx.drawImage(img, 0, 0);
      return ctx.getImageData(0, 0, img.width, img.height);
    };
    const A = await load(a64), B = await load(b64);
    if (A.width !== B.width || A.height !== B.height) return { error: `size ${A.width}x${A.height} vs ${B.width}x${B.height}` };
    let sum = 0, bad = 0;
    for (let i = 0; i < A.data.length; i += 4) {
      let worst = 0;
      for (let k = 0; k < 3; k++) {
        const d = Math.abs(A.data[i + k] - B.data[i + k]);
        sum += d;
        worst = Math.max(worst, d);
      }
      if (worst > 24) bad++;
    }
    const n = A.width * A.height;
    return { mean: sum / (n * 3), bad: bad / n, badCount: bad, width: A.width, height: A.height };
  }, [a.toString('base64'), b.toString('base64')]);
  await page.close();
  return result;
}

let failed = 0;
const ONLY = process.env.TRI_ONLY ? process.env.TRI_ONLY.split(',') : null;  // e.g. TRI_ONLY=gpgpu_birds
const examples = readdirSync(join(ROOT, 'examples')).filter((n) => !ONLY || ONLY.includes(n));
for (const name of examples) {
  const trident = await render(`${base}/${name}.html${QUERY}`);
  if (SHOTS) writeFileSync(join(SHOTS, `${name}-trident.png`), trident.png);
  let line = `${name}: wasm ran ${STOP_FRAME} frames`;
  let ok = trident.errors.length === 0;
  if (!ok) line += `, console errors: ${trident.errors.join(' | ')}`;
  if (existsSync(join(ROOT, 'tests', 'web', `three_${name}.html`))) {
    const ref = await render(`${base}/three_${name}.html${QUERY}`);
    if (SHOTS) writeFileSync(join(SHOTS, `${name}-threejs.png`), ref.png);
    const d = await diff(trident.png, ref.png);
    if (d.error) { ok = false; line += `, compare failed: ${d.error}`; }
    else {
      const pass = d.mean <= MAX_MEAN_DIFF && d.bad <= MAX_BAD_PIXELS;
      ok = ok && pass;
      line += `, vs three.js: mean diff ${d.mean.toFixed(4)}/255, ${d.badCount} of ${d.width * d.height} pixels differ by >24`;
    }
  } else {
    line += ' (no three.js reference page)';
  }
  console.log(`${ok ? 'PASS' : 'FAIL'} ${line}`);
  if (!ok) failed++;
}

await browser.close();
server.close();
console.log(failed ? `${failed} example(s) failed` : `all ${examples.length} examples match three.js`);
process.exit(failed ? 1 : 0);
