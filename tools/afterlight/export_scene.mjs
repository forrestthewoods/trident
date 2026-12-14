// Exports Afterlight's generated pool-hall scene from the running demo, as content.
//
// Afterlight builds its scene in code at load time, so its geometry only exists in a running
// page. This script opens the demo in headless Chromium (Playwright) with its ?qa hook, waits
// for the scene, and copies out data only: each mesh batch's vertex and index arrays, its
// material parameters, the wall collision boxes and the decoded probe-grid texture. No code is
// read or copied. Then run tools/afterlight/pack_scene.py on the output folder.
//
//   NODE_PATH=$(npm root -g) node tools/afterlight/export_scene.mjs <out dir>
//
// Output: <out>/meta.json, <out>/<batch>_<attribute>.bin, <out>/<batch>_index.bin,
//         <out>/volume_rgba.bin, <out>/spec_centers.json
import { createRequire } from 'node:module';
import fs from 'node:fs';
import path from 'node:path';
const require = createRequire(process.env.NODE_PATH ? process.env.NODE_PATH + '/' : import.meta.url);
const { chromium } = require('playwright');

const SITE = 'https://afterlight-piscine-des-ormes.openai.chatgpt.site/?qa';
const out = process.argv[2];
if (!out) { console.error('usage: export_scene.mjs <out dir>'); process.exit(1); }
fs.mkdirSync(out, { recursive: true });

const browser = await chromium.launch({ args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'] });
const page = await browser.newPage({ viewport: { width: 960, height: 540 } });
await page.goto(SITE, { timeout: 180000 });
for (let i = 0; i < 60; i++) {
  await page.waitForTimeout(3000);
  if (await page.evaluate(() => !!(window.afterlight && window.afterlight.world && window.afterlight.world.batches))) break;
}
await page.waitForTimeout(20000);

// typed array -> base64 inside the page, in chunks
const b64 = expr => page.evaluate(`(() => { const a = ${expr}; const u8 = new Uint8Array(a.buffer, a.byteOffset, a.byteLength);
  let s = ''; for (let j = 0; j < u8.length; j += 0x8000) s += String.fromCharCode.apply(null, u8.subarray(j, j + 0x8000)); return btoa(s); })()`);

const count = await page.evaluate(() => window.afterlight.world.batches.length);
const meta = { batches: [], blockers: await page.evaluate(() => JSON.parse(JSON.stringify(window.afterlight.world.blockers))) };
for (let i = 0; i < count; i++) {
  const info = await page.evaluate(i => {
    const x = window.afterlight.world.batches[i], m = x.material, g = x.geometry, attrs = {};
    for (const k in g.attributes) { const a = g.attributes[k]; attrs[k] = { size: a.itemSize, type: a.array.constructor.name, normalized: a.normalized, count: a.count }; }
    return { sector: x.sector, shadow: x.shadow, bake: x.bake, wet: x.wet, outside: x.outside, order: x.order, attrs, index: g.index ? g.index.count : 0,
      material: { name: m.name, color: [m.color.r, m.color.g, m.color.b], roughness: m.roughness, metalness: m.metalness, side: m.side,
        transparent: m.transparent, opacity: m.opacity, depthWrite: m.depthWrite, emissive: [m.emissive.r, m.emissive.g, m.emissive.b],
        emissiveIntensity: m.emissiveIntensity, alphaTest: m.alphaTest, userData: m.userData } };
  }, i);
  for (const k of Object.keys(info.attrs))
    fs.writeFileSync(path.join(out, `${i}_${k}.bin`), Buffer.from(await b64(`window.afterlight.world.batches[${i}].geometry.attributes['${k}'].array`), 'base64'));
  if (info.index) fs.writeFileSync(path.join(out, `${i}_index.bin`), Buffer.from(await b64(`window.afterlight.world.batches[${i}].geometry.index.array`), 'base64'));
  meta.batches.push(info);
}
fs.writeFileSync(path.join(out, 'meta.json'), JSON.stringify(meta, null, 1));
fs.writeFileSync(path.join(out, 'volume_rgba.bin'), Buffer.from(await b64('window.afterlight.pipeline.uniforms.volume.value.image.data'), 'base64'));
fs.writeFileSync(path.join(out, 'spec_centers.json'), await page.evaluate(() => JSON.stringify(window.afterlight.pipeline.uniforms.centers.value)));
console.log(`exported ${count} batches to ${out}`);
await browser.close();
