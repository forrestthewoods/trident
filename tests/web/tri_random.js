// tri_random.js -- the same seedable generator as trident's tri_math_random()
// (sfc32), so reference pages and the cross-check produce identical "random" scenes.
// Usage: import { seedRandom } from './tri_random.js'; seedRandom(1); // replaces Math.random
export function makeRandom(seed) {
  let a = 0x9E3779B9 | 0, b = 0x243F6A88 | 0, c = 0xB7E15162 | 0, d = seed | 0;
  const next = () => {
    const t = (((a + b) | 0) + d) | 0;
    d = (d + 1) | 0;
    a = b ^ (b >>> 9);
    b = (c + (c << 3)) | 0;
    c = (c << 21) | (c >>> 11);
    c = (c + t) | 0;
    return (t >>> 0) / 4294967296;
  };
  for (let i = 0; i < 15; i++) next();
  return next;
}

export function seedRandom(seed = 1) {
  Math.random = makeRandom(seed);
}
