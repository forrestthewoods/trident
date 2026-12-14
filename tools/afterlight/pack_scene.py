#!/usr/bin/env python3
"""Packs an export of Afterlight's pool hall (tools/afterlight/export_scene.mjs) into
assets/afterlight/scene.bin, the compact scene file examples/afterlight loads.

Content only: geometry, materials and the baked probe grid come from the export. The probe
grid is written as-is to assets/afterlight/light/volume.rgba; the example turns it into
per-vertex irradiance at load.

Sections are byte-plane shuffled (all low bytes, then all high bytes) and indices are delta
coded, which roughly halves their gzip size.

Layout (little endian), all sections 4-byte aligned:
  'TSP2', u32 materialCount, u32 batchCount, u32 blockerCount
  materialCount x 224-byte material records, batchCount x 96-byte batch records,
  blockerCount x 28-byte wall boxes (x, z, width, depth, rotationY, minY, maxY), then the blob
  (offsets in batch records are from the start of the blob). See examples/afterlight/main.c.
  per batch in the blob:
    position   int16 x3 per vertex, mapped linearly onto the batch bounding box
    normal     int8  x4 (normalized, w = 0)
    uv         int16 x2 mapped onto uvRange
    color      uint8 x4 (sqrt of the vertex tint, a = contact factor)
    index      uint32 deltas from the previous index (wrapping)
  each section is stored byte-plane shuffled: byte k of every element, for k = 0..size-1
usage: pack_scene.py <export dir> <out file>
"""
import json, os, sys, struct
import numpy as np

def read_attr(d, i, name, info):
    a = info['attrs'][name]
    dt = {'Float32Array': np.float32, 'Int16Array': np.int16, 'Uint16Array': np.float16}[a['type']]
    if a['type'] == 'Uint16Array' and a['normalized']: dt = np.uint16
    arr = np.fromfile(os.path.join(d, f'{i}_{name}.bin'), dt).reshape(-1, a['size'])
    if dt == np.int16 and a['normalized']: return arr.astype(np.float32) / 32767.0
    if dt == np.uint16: return arr.astype(np.float32) / 65535.0
    return arr.astype(np.float32)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    meta = json.load(open(os.path.join(src, 'meta.json')))
    vol = os.path.join(os.path.dirname(dst), 'light', 'volume.rgba')
    os.makedirs(os.path.dirname(vol), exist_ok=True)
    with open(os.path.join(src, 'volume_rgba.bin'), 'rb') as f, open(vol, 'wb') as o: o.write(f.read())
    materials, matIndex = [], {}
    blob = bytearray()
    batches = []

    def put(arr, width):
        while len(blob) % 4: blob.append(0)
        raw = np.frombuffer(np.ascontiguousarray(arr).tobytes(), np.uint8).reshape(-1, width)
        off = len(blob); blob.extend(raw.T.copy().tobytes()); return off

    for i, b in enumerate(meta['batches']):
        m = b['material']
        key = json.dumps(m, sort_keys=True)
        if key not in matIndex:
            matIndex[key] = len(materials); materials.append(m)
        P = read_attr(src, i, 'position', b)
        N = read_attr(src, i, 'normal', b)
        N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-6)
        UV = read_attr(src, i, 'uv', b)
        COL = read_attr(src, i, 'color', b)
        LD = read_attr(src, i, 'lightData', b)
        isz = os.path.getsize(os.path.join(src, f'{i}_index.bin')) // max(b['index'], 1)
        I = np.fromfile(os.path.join(src, f'{i}_index.bin'), np.uint16 if isz == 2 else np.uint32)
        lo, hi = P.min(0), P.max(0)
        ext = np.maximum(hi - lo, 1e-6)
        qp = np.round((P - lo) / ext * 65535 - 32768).astype(np.int16)
        qn = np.zeros((len(N), 4), np.int8); qn[:, :3] = np.round(N * 127)
        ulo, uhi = UV.min(0), UV.max(0)
        uext = np.maximum(uhi - ulo, 1e-6)
        qu = np.round((UV - ulo) / uext * 65535 - 32768).astype(np.int16)
        # light address < 0: -1 - contact factor in x
        contact = np.where(LD[:, 0] < 0, np.clip(-LD[:, 0] - 1, 0, 1), 0)
        qc = np.zeros((len(P), 4), np.uint8)
        qc[:, :3] = np.round(np.sqrt(np.clip(COL, 0, 1)) * 255)
        qc[:, 3] = np.round(contact * 255)
        di = np.diff(I.astype(np.uint32), prepend=np.uint32(0)).astype(np.uint32)
        rec = dict(material=matIndex[key], sector=b['sector'], shadow=b['shadow'], bake=b['bake'], wet=b['wet'],
                   outside=b['outside'], vertexCount=len(P), indexCount=len(I),
                   bboxMin=lo.tolist(), bboxMax=hi.tolist(), uvMin=ulo.tolist(), uvMax=uhi.tolist())
        rec['position'] = put(qp, 2); rec['normal'] = put(qn, 1); rec['uv'] = put(qu, 2)
        rec['color'] = put(qc, 1); rec['index'] = put(di, 4)
        batches.append(rec)
        if i % 40 == 0: print(i, b['sector'], m['name'], len(P), flush=True)
    # binary header, so the C loader needs no JSON parser
    def cstr(t, n):
        t = (t or '').encode()[:n - 1]; return t + b'\0' * (n - len(t))
    head = bytearray(b'TSP2' + struct.pack('<3I', len(materials), len(batches), len(meta['blockers'])))
    for m in materials:
        u = m['userData']
        flags = (1 if m['transparent'] else 0) | (2 if m['depthWrite'] else 0) | (4 if u.get('repeat') else 0)
        head += cstr(m['name'], 32) + cstr(u.get('map'), 64) + cstr(u.get('normalMap'), 64)
        head += struct.pack('<3f7f3f f2I', *m['color'], m['roughness'], m['metalness'], u.get('size', 1.0), u.get('bump', 1.0),
                            m['opacity'], m.get('alphaTest') or 0.0, 0.0, *m['emissive'], m['emissiveIntensity'], m['side'], flags)
    for r in batches:
        flags = (1 if r['shadow'] else 0) | (2 if r['bake'] else 0) | (4 if r['outside'] else 0)
        head += cstr(r['sector'], 16) + struct.pack('<4I f 3f3f2f2f 5I', r['material'], flags, r['vertexCount'], r['indexCount'], float(r['wet'] or 0),
                                                    *r['bboxMin'], *r['bboxMax'], *r['uvMin'], *r['uvMax'],
                                                    r['position'], r['normal'], r['uv'], r['color'], r['index'])
    for k in meta['blockers']:
        head += struct.pack('<7f', k['x'], k['z'], k['width'], k['depth'], k['rotationY'], k['minY'], k['maxY'])
    while len(head) % 4: head.append(0)
    with open(dst, 'wb') as f:
        f.write(head); f.write(blob)
    print('wrote', dst, os.path.getsize(dst))


if __name__ == '__main__':
    main()
