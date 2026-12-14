#!/usr/bin/env python3
"""Downloads the Afterlight content that examples/afterlight uses into assets/afterlight/.

Afterlight (Piscine des Ormes) is a web demo whose author allows anyone to reuse its content:
textures, layout and bake data. Only content is fetched here, never code. The files are not
committed to this repository; run this script once before building examples/afterlight:

    python3 tools/afterlight/fetch_content.py

What it writes (all under assets/afterlight/):
  - light/irradiance.webp   the baked light atlas (two 8-bit layers stacked vertically)
  - light/charts.json       the atlas layout: one planar chart (origin, u, v) per lit surface
  - charts.bin              charts.json repacked for C (see examples/afterlight/main.c)
  - surface/*.webp          material textures (color + "-n" normal maps)

Textures are served in packets listed by a catalog (surfaces.json); a packet is the
concatenation of its entries' .webp files, in order.
"""
import json, os, re, struct, sys, urllib.request

SITE = "https://afterlight-piscine-des-ormes.openai.chatgpt.site/"
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "assets", "afterlight")

TEXTURES = [
    "surface/tile", "surface/plaster", "surface/ceiling", "surface/floor", "surface/concrete",
    "surface/paint", "surface/lagoon", "surface/damaged", "surface/iron", "surface/wood",
]


def get(path):
    req = urllib.request.Request(SITE + path, headers={"User-Agent": "Mozilla/5.0 (trident content fetch)"})
    with urllib.request.urlopen(req, timeout=300) as r:
        return r.read()


def save(rel, data):
    path = os.path.join(OUT, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    print(f"  {rel}  ({len(data) // 1024} KiB)")


def main():
    os.makedirs(OUT, exist_ok=True)
    print("light data")
    charts = get("light/charts.json")
    save("light/charts.json", charts)
    save("light/irradiance.webp", get("light/irradiance.webp"))
    pack_charts(json.loads(charts))

    print("textures")
    page = get("").decode("utf-8")
    m = re.search(r'name="afterlight-surfaces" content="\./([^"]+)"', page)
    if not m:
        sys.exit("could not find the texture catalog in the page")
    catalog = json.loads(get(m.group(1)))
    wanted = set()
    for t in TEXTURES:
        wanted.add("./" + t + ".webp")
        wanted.add("./" + t + "-n.webp")
    for packet in catalog["packets"]:
        names = [e[0] for e in packet["entries"]]
        if not wanted.intersection(names):
            continue
        data = get("surfaces/tiles-%x-%s.bin" % (packet["mask"], packet["hash"]))
        offset = 0
        for name, size, _crc in packet["entries"]:
            chunk = data[offset:offset + size]
            offset += size
            if name in wanted:
                if chunk[:4] != b"RIFF":
                    sys.exit(f"{name}: not a WebP file")
                save(name[2:], chunk)
                wanted.discard(name)
    for n in sorted(wanted):
        print("  (not in the catalog: %s)" % n[2:])


def pack_charts(charts):
    """charts.bin: int32 count, int32 atlas width, height; then per chart 9 float32
    (origin, u, v in meters) and 4 int32 (atlas rect x, y, w, h in texels)."""
    out = bytearray(struct.pack("<3i", len(charts["charts"]), charts["width"], charts["height"]))
    for frame, rect in charts["charts"]:
        v = [int(x) / 10000.0 for x in frame.split(",")]
        out += struct.pack("<9f4i", *v, *rect)
    save("charts.bin", bytes(out))


if __name__ == "__main__":
    main()
