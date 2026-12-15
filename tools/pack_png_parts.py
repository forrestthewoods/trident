#!/usr/bin/env python3
"""Carry a binary file as PNG parts for hosts that serve only text and media types.

usage: pack_png_parts.py <file> <out-prefix> [part-bytes]
Writes <out-prefix>.png-0.png, .png-1.png, ...: 8-bit grayscale PNGs, 4096 pixels wide, whose
pixels are the file's bytes in order (filter 0 on every row), with the real byte count in a
tEXt chunk "bytes". web/png_parts.js reads them back.
"""
import struct, sys, zlib

WIDTH = 4096

def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)

def png(data):
    rows = (len(data) + WIDTH - 1) // WIDTH
    padded = data + bytes(rows * WIDTH - len(data))
    raw = b''.join(b'\0' + padded[y * WIDTH:(y + 1) * WIDTH] for y in range(rows))
    return (b'\x89PNG\r\n\x1a\n'
            + chunk(b'IHDR', struct.pack('>IIBBBBB', WIDTH, rows, 8, 0, 0, 0, 0))
            + chunk(b'tEXt', b'bytes\0' + str(len(data)).encode())
            + chunk(b'IDAT', zlib.compress(raw, 6))
            + chunk(b'IEND', b''))

def main():
    src, prefix = sys.argv[1], sys.argv[2]
    part = int(sys.argv[3]) if len(sys.argv) > 3 else 4 * 1024 * 1024
    data = open(src, 'rb').read()
    for i in range(max(1, (len(data) + part - 1) // part)):
        with open(f'{prefix}.png-{i}.png', 'wb') as f:
            f.write(png(data[i * part:(i + 1) * part]))

if __name__ == '__main__':
    main()
