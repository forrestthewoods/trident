#!/usr/bin/env python3
"""Fetches and prepares the Afterlight content that examples/afterlight uses, into
assets/afterlight/.

Afterlight (Piscine des Ormes) is a web demo whose author allows anyone to reuse its content:
scene, textures and bake data. Only content is fetched, never code. Nothing here is committed
to this repository (assets/afterlight/ is git-ignored). Run once before building
examples/afterlight:

    python3 tools/afterlight/fetch_content.py            # textures + scene export + pack

Steps:
  1. textures: every texture in the site's catalog, into assets/afterlight/<path>.webp.
     The catalog (surfaces.json) lists packets; a packet is its entries' .webp files
     concatenated in order.
  2. scene: Afterlight generates its scene in code at load time, so the geometry, materials
     and decoded probe grid are copied out of a running page by export_scene.mjs (needs
     Node and Playwright; NODE_PATH must reach the playwright package).
  3. pack: pack_scene.py turns the export into assets/afterlight/scene.bin and
     assets/afterlight/light/volume.rgba, plus .gz copies for the web build.
  4. loose textures: a few textures the scene uses (the graffiti sheets) are served as
     plain files rather than in a packet; any the scene names that are still missing are
     fetched one by one (a few are drawn by the page at run time and stay missing), along
     with light/specular.webp, the baked reflection probes.
"""
import gzip, json, os, re, shutil, subprocess, sys, tempfile, urllib.request

SITE = "https://afterlight-piscine-des-ormes.openai.chatgpt.site/"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "assets", "afterlight")


def get(path):
    req = urllib.request.Request(SITE + path, headers={"User-Agent": "Mozilla/5.0 (trident content fetch)"})
    with urllib.request.urlopen(req, timeout=300) as r:
        return r.read()


def save(rel, data):
    path = os.path.join(OUT, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def fetch_textures():
    page = get("").decode("utf-8")
    m = re.search(r'name="afterlight-surfaces" content="\./([^"]+)"', page)
    if not m:
        sys.exit("could not find the texture catalog in the page")
    catalog = json.loads(get(m.group(1)))
    count = 0
    for packet in catalog["packets"]:
        data = get("surfaces/tiles-%x-%s.bin" % (packet["mask"], packet["hash"]))
        offset = 0
        for name, size, _crc in packet["entries"]:
            chunk = data[offset:offset + size]
            offset += size
            if chunk[:4] != b"RIFF":
                sys.exit(f"{name}: not a WebP file")
            save(name[2:], chunk)
            count += 1
    print(f"textures: {count}")


def scene_texture_paths():
    """The map and normalMap paths of scene.bin's materials (layout: see pack_scene.py)."""
    import struct
    with open(os.path.join(OUT, "scene.bin"), "rb") as f:
        data = f.read()
    materials = struct.unpack_from("<I", data, 4)[0]
    paths = set()
    for i in range(materials):
        o = 16 + i * 224
        for start, size in ((32, 64), (96, 64)):
            p = data[o + start:o + start + size].split(b"\0")[0].decode()
            if p:
                paths.add(p)
    return sorted(paths)


def fetch_loose_textures():
    count = 0
    # light/specular.webp: the baked reflection probes (octahedral maps, 5 roughness levels)
    for p in scene_texture_paths() + ["/light/specular.webp"]:
        if os.path.exists(os.path.join(OUT, p.lstrip("/"))):
            continue
        try:
            data = get(p.lstrip("/"))
        except Exception:
            continue
        if data[:4] == b"RIFF" and data[8:12] == b"WEBP":
            save(p.lstrip("/"), data)
            count += 1
    print(f"loose textures: {count}")


def gzip_copy(rel):
    src = os.path.join(OUT, rel)
    with open(src, "rb") as f, gzip.open(src + ".gz", "wb", compresslevel=9) as g:
        shutil.copyfileobj(f, g)


def main():
    os.makedirs(OUT, exist_ok=True)
    fetch_textures()
    export = tempfile.mkdtemp(prefix="afterlight-export-")
    try:
        subprocess.check_call(["node", os.path.join(HERE, "export_scene.mjs"), export])
        subprocess.check_call([sys.executable, os.path.join(HERE, "pack_scene.py"), export, os.path.join(OUT, "scene.bin")])
    finally:
        shutil.rmtree(export, ignore_errors=True)
    fetch_loose_textures()
    gzip_copy("scene.bin")
    gzip_copy(os.path.join("light", "volume.rgba"))
    print("done:", OUT)


if __name__ == "__main__":
    main()
