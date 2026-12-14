#!/usr/bin/env bash
# Builds the WebAssembly examples and compares each one, pixel by pixel, with the same
# scene rendered by the real three.js in headless Chromium.
# Needs: emcc on PATH, Node.js, and Playwright with Chromium
#   (npm i -g playwright && npx playwright install chromium).
set -euo pipefail
cd "$(dirname "$0")/.."
./build_web.sh
if [ ! -d tests/node_modules/three ]; then (cd tests && npm install --silent); fi
NODE_PATH=${NODE_PATH:-$(npm root -g)} node tests/web_test.mjs "$@"
