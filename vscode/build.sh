#!/usr/bin/env bash
# Builds vscode/ccxview.vsix (Windows). The viewer comes from the latest GitHub
# release, or from local builds: WEB_HTML=build/web/ccxview.html EXE=build/ccxview.exe
#   vscode/build.sh            package
#   vscode/build.sh --install  package and install into VS Code
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

web="${WEB_HTML:-}"
exe="${EXE:-}"
if [ -z "$web" ]; then
    gh release download -R BasemRajjoub/ccxview -D "$tmp" -p ccxview-web.zip
    unzip -q "$tmp/ccxview-web.zip" -d "$tmp/web"
    web="$tmp/web/ccxview-web/ccxview.html"
fi
if [ -z "$exe" ]; then
    gh release download -R BasemRajjoub/ccxview -D "$tmp" -p ccxview-windows-x86_64.zip
    unzip -q "$tmp/ccxview-windows-x86_64.zip" -d "$tmp/win"
    exe="$tmp/win/ccxview-windows-x86_64/ccxview.exe"
fi

mkdir -p "$here/bin" "$here/media"
cp "$exe" "$here/bin/ccxview.exe"
# the Emscripten script out of the one-file page; media/boot.js loads it
(cd "$tmp" && cp "$(cd "$OLDPWD" && realpath "$web")" page.html && node -e '
    const fs = require("fs"), h = fs.readFileSync("page.html", "utf8");
    const open = "<script id=mainScript>", a = h.indexOf(open), b = h.indexOf("</script>", a);
    if (a < 0 || b < 0) { console.error("no mainScript in the web build"); process.exit(1); }
    fs.writeFileSync("ccxview.js", h.slice(a + open.length, b));
')
cp "$tmp/ccxview.js" "$here/media/ccxview.js"

cd "$here"
npx --yes @vscode/vsce package --allow-missing-repository --skip-license -o ccxview.vsix
if [ "${1:-}" = "--install" ]; then
    code --install-extension ccxview.vsix --force
fi
