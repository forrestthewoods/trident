// trident: streams large assets into the in-memory file system before main() runs.
// build_web.sh prepends `Module.triStreamAssets = [[url, bytes], ...]` (from
// examples/<name>/stream.txt) to this file and passes it with --pre-js. Each url is a path under
// assets/, served next to the page. A url ending in .gz is inflated in the browser
// (DecompressionStream) and stored without the .gz, so the C code opens the plain file as usual.
// Hosts that only serve text and media types can carry a binary file as base64 text parts
// (<url>.b64-0.txt, <url>.b64-1.txt, ...): when <url> itself is missing, the parts are tried.
(function () {
  var list = Module.triStreamAssets;
  if (!list || !list.length) return;
  Module.preRun = Module.preRun || [];
  Module.preRun.push(function () {
    addRunDependency('triStreamAssets');
    var overlay = document.createElement('div');
    overlay.style.cssText = 'position:fixed;left:0;right:0;bottom:12%;text-align:center;color:#f4efe6;' +
      'font:15px/1.4 system-ui,sans-serif;letter-spacing:.04em;pointer-events:none;text-shadow:0 1px 3px #000';
    document.body.appendChild(overlay);
    var total = 0, done = 0;
    function show() { overlay.textContent = 'Loading ' + (total ? Math.round(100 * done / total) : 0) + '%'; }
    // Reads a body into one array. With the size known up front the chunks go straight into
    // it, so a 100 MB file never exists twice (phones have little memory to spare).
    function read(response, expected) {
      var reader = response.body.getReader(), chunks = [], size = 0;
      var out = expected > 0 ? new Uint8Array(expected) : null;
      function pump() {
        return reader.read().then(function (r) {
          if (r.done) {
            if (out && size === out.length) return out;
            if (out) return out.slice(0, size);
            out = new Uint8Array(size);
            var at = 0;
            chunks.forEach(function (c) { out.set(c, at); at += c.length; });
            return out;
          }
          if (out && size + r.value.length <= out.length) out.set(r.value, size);
          else {
            if (out) { chunks = [out.subarray(0, size)]; out = null; }
            chunks.push(r.value);
          }
          size += r.value.length;
          return pump();
        });
      }
      return pump();
    }
    function looksLikeHtml(b) { return b.length > 0 && b[0] === 0x3c; } // '<': a server's fallback page
    function fetchBytes(url, expected) {
      return fetch(url).then(function (r) {
        if (!r.ok) return null;
        var counted = new TransformStream({ transform: function (chunk, c) { done += chunk.length; show(); c.enqueue(chunk); } });
        return read(new Response(r.body.pipeThrough(counted)), expected);
      }).then(function (b) { return b && !looksLikeHtml(b) ? b : null; }, function () { return null; });
    }
    function fetchParts(url) {
      var parts = [];
      function more(i) {
        return fetch(url + '.b64-' + i + '.txt').then(function (r) {
          if (!r.ok) return null;
          return r.text().then(function (t) {
            if (t.charAt(0) === '<') return null;
            var bin = atob(t.replace(/\s+/g, '')), b = new Uint8Array(bin.length);
            for (var k = 0; k < bin.length; k++) b[k] = bin.charCodeAt(k);
            done += b.length; show();
            parts.push(b);
            return more(i + 1);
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
    }
    function inflate(bytes) {
      // a server may already have undone the gzip (Content-Encoding): check the magic number
      if (!(bytes[0] === 0x1f && bytes[1] === 0x8b)) return Promise.resolve(bytes);
      // the gzip trailer's last four bytes give the inflated size (mod 4 GB)
      var n = bytes.length, isize = (bytes[n - 4] | (bytes[n - 3] << 8) | (bytes[n - 2] << 16) | (bytes[n - 1] << 24)) >>> 0;
      var stream = new Blob([bytes]).stream();
      bytes = null;   // the Blob holds the compressed bytes now
      return read(new Response(stream.pipeThrough(new DecompressionStream('gzip'))), isize);
    }
    function fetchOne(entry) {
      var url = entry[0], path = url.replace(/\.gz$/, '');
      return fetchBytes(url, entry[1]).then(function (b) {
        return b || fetchParts(url);
      }).then(function (b) {
        if (!b) throw new Error(url + ' not found');
        return url !== path ? inflate(b) : b;
      }).then(function (bytes) {
        var dir = path.substring(0, path.lastIndexOf('/'));
        if (dir) FS.mkdirTree(dir);
        FS.writeFile(path, bytes, { canOwn: true });   // the file system keeps this array, no copy
      });
    }
    list.forEach(function (e) { total += e[1] || 0; });
    Promise.resolve().then(function () {
      show();
      var next = 0;   // six downloads at a time
      function worker() { return next < list.length ? fetchOne(list[next++]).then(worker) : null; }
      return Promise.all([worker(), worker(), worker(), worker(), worker(), worker()]);
    }).then(function () {
      overlay.remove();
      removeRunDependency('triStreamAssets');
    }).catch(function (e) {
      overlay.textContent = 'Could not load the scene: ' + e.message;
      console.error(e);
    });
  });
})();
