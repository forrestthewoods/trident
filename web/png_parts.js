// trident: reads a binary file carried as PNG parts (<url>.png-0.png, <url>.png-1.png, ...), for
// hosts that serve only text and media types and review what they serve. Each part is an 8-bit
// grayscale PNG whose pixels, row by row, are the file's bytes (every row uses filter 0); a tEXt
// chunk "bytes" holds how many of them are real. tools/pack_png_parts.py makes the parts.
// triPngParts(url, onBytes) resolves to the whole file as a Uint8Array, or null if there is no part 0.
var triPngParts = (function () {
  function u32(b, o) { return ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0; }
  function inflate(bytes) {
    return new Response(new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate')))
      .arrayBuffer().then(function (a) { return new Uint8Array(a); });
  }
  function decode(png) {
    var sig = [137, 80, 78, 71, 13, 10, 26, 10];
    for (var i = 0; i < 8; i++) if (png[i] !== sig[i]) return Promise.reject(new Error('not a PNG'));
    var width = 0, count = -1, idat = [], idatSize = 0;
    for (var at = 8; at + 8 <= png.length;) {
      var len = u32(png, at), type = String.fromCharCode(png[at + 4], png[at + 5], png[at + 6], png[at + 7]);
      var data = png.subarray(at + 8, at + 8 + len);
      if (type === 'IHDR') {
        width = u32(data, 0);
        if (data[8] !== 8 || data[9] !== 0 || data[12] !== 0) return Promise.reject(new Error('unexpected PNG layout'));
      } else if (type === 'IDAT') { idat.push(data); idatSize += len; }
      else if (type === 'tEXt') {
        var text = String.fromCharCode.apply(null, data), z = text.indexOf('\0');
        if (text.substring(0, z) === 'bytes') count = parseInt(text.substring(z + 1), 10);
      } else if (type === 'IEND') break;
      at += 12 + len;
    }
    var zlib = new Uint8Array(idatSize), o = 0;
    idat.forEach(function (d) { zlib.set(d, o); o += d.length; });
    return inflate(zlib).then(function (raw) {
      var rows = Math.floor(raw.length / (width + 1));
      if (count < 0) count = rows * width;
      var out = new Uint8Array(count);
      for (var y = 0, w = 0; y < rows && w < count; y++) {
        var r = y * (width + 1);
        if (raw[r] !== 0) throw new Error('unexpected PNG filter');
        var n = Math.min(width, count - w);
        out.set(raw.subarray(r + 1, r + 1 + n), w); w += n;
      }
      return out;
    });
  }
  return function (url, onBytes) {
    var parts = [];
    function more(i) {
      return fetch(url + '.png-' + i + '.png').then(function (r) {
        if (!r.ok) return null;
        return r.arrayBuffer().then(function (a) {
          var png = new Uint8Array(a);
          if (png[0] !== 137) return null;   // a server's fallback page, not a part
          if (onBytes) onBytes(png.length);
          return decode(png).then(function (b) { parts.push(b); return more(i + 1); });
        });
      }, function () { return null; });
    }
    return more(0).then(function () {
      if (!parts.length) return null;
      var n = 0; parts.forEach(function (p) { n += p.length; });
      var out = new Uint8Array(n), at = 0;
      parts.forEach(function (p) { out.set(p, at); at += p.length; });
      return out;
    });
  };
})();
