#!/usr/bin/env bash
# make wasm, then take its script into the extension's media/ (as vscode/build.sh does)
set -euo pipefail
cd "$(dirname "$0")/.."
make -j8 wasm >/dev/null
node -e '
    const fs = require("fs"), h = fs.readFileSync("build/web/ccxview.html", "utf8");
    const m = /<script id="?mainScript"?>/.exec(h), a = m.index + m[0].length;
    fs.writeFileSync("vscode/media/ccxview.js", h.slice(a, h.indexOf("</script>", a)));
'
