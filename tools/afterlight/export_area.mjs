// Exports one of Afterlight's other areas ("second", "theatre" or "marees") from the running
// demo, as content. Like export_scene.mjs (the pool hall), it opens the demo in headless
// Chromium with its ?qa hook and copies out data only: every batch's vertex and index arrays,
// its material fields and the area's collision boxes. No code is read or copied.
//
//   NODE_PATH=$(npm root -g) node tools/afterlight/export_area.mjs <area> <out dir>
//
// Output: <out>/meta.json, <out>/<batch>_<attribute>.bin, <out>/<batch>_index.bin
import { createRequire } from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
const require = createRequire(process.env.NODE_PATH ? process.env.NODE_PATH + '/' : import.meta.url);
const { chromium } = require('playwright');

const SITE = 'https://afterlight-piscine-des-ormes.openai.chatgpt.site/?qa';
const [area, out] = process.argv.slice(2);
if (!['second', 'theatre', 'marees'].includes(area) || !out) {
  console.error('usage: export_area.mjs <second|theatre|marees> <out dir>');
  process.exit(1);
}
fs.mkdirSync(out, { recursive: true });

const browser = await chromium.launch({ args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'] });
const page = await browser.newPage({ viewport: { width: 960, height: 540 } });
await page.goto(SITE, { timeout: 180000 });
for (let i = 0; i < 60; i++) {
  await page.waitForTimeout(3000);
  if (await page.evaluate(a => !!(window.afterlight && window.afterlight.world && window.afterlight.world[a] && window.afterlight.world[a].batches), area)) break;
}
await page.waitForTimeout(15000);

const AREA = `window.afterlight.world['${area}']`;
const b64 = expr => page.evaluate(`(() => { const a = ${expr}; const u8 = new Uint8Array(a.buffer, a.byteOffset, a.byteLength);
  let s = ''; for (let j = 0; j < u8.length; j += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(j, j + 0x8000)); return btoa(s); })()`);

const count = await page.evaluate(`${AREA}.batches.length`);
const meta = await page.evaluate(`(() => {
  const v = ${AREA}, l = v.lighting || {}, m = { area: '${area}', blockers: v.blockers, lighting: {}, batches: [] };
  for (const k of Object.keys(l)) if (typeof l[k] !== 'object') m.lighting[k] = l[k];
  return JSON.parse(JSON.stringify(m));
})()`);
for (let i = 0; i < count; i++) {
  const info = await page.evaluate(`(() => {
    const x = ${AREA}.batches[${i}], g = x.geometry, attrs = {}, fields = {};
    for (const k in x) if (k !== 'geometry' && (x[k] === null || typeof x[k] !== 'object')) fields[k] = x[k];
    for (const k in g.attributes) { const a = g.attributes[k]; attrs[k] = { size: a.itemSize, type: a.array.constructor.name, normalized: a.normalized, count: a.count }; }
    return { fields, attrs, index: g.index ? g.index.count : 0, indexType: g.index ? g.index.array.constructor.name : null };
  })()`);
  for (const k of Object.keys(info.attrs))
    fs.writeFileSync(path.join(out, `${i}_${k}.bin`), Buffer.from(await b64(`${AREA}.batches[${i}].geometry.attributes['${k}'].array`), 'base64'));
  if (info.index) fs.writeFileSync(path.join(out, `${i}_index.bin`), Buffer.from(await b64(`${AREA}.batches[${i}].geometry.index.array`), 'base64'));
  meta.batches.push(info);
  if (i % 40 === 0) console.log(`${area}: batch ${i}/${count}`);
}
fs.writeFileSync(path.join(out, 'meta.json'), JSON.stringify(meta, null, 1));
console.log(`exported ${count} batches of ${area} to ${out}`);
await browser.close();
