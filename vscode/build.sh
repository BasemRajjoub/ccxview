#!/usr/bin/env bash
# Builds vscode/ccxview.vsix: one package for Windows x64, Linux x64 and macOS
# Apple Silicon (bin/<platform>-<arch>/). Runs in Git Bash, on Linux and on macOS;
# needs node, unzip, tar and, unless every part is given locally, gh.
# Each part comes from the latest GitHub release, or from a local build:
#   WEB_HTML=build/web/ccxview.html   the WebAssembly page
#   WIN_EXE=build/ccxview.exe         (EXE= is the same)
#   LINUX_DIR=dist/ccxview-linux-x86_64   ccxview with its lib/ folder
#   MAC_EXE=build/ccxview
#   vscode/build.sh            package
#   vscode/build.sh --install  package and install into VS Code
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
get() { gh release download ${TAG:+"$TAG"} -R BasemRajjoub/ccxview -D "$tmp" -p "$1"; }   # TAG unset: the latest

web="${WEB_HTML:-}"
win="${WIN_EXE:-${EXE:-}}"
lin="${LINUX_DIR:-}"
mac="${MAC_EXE:-}"
if [ -z "$web" ]; then
    get ccxview-web.zip
    unzip -q "$tmp/ccxview-web.zip" -d "$tmp/web"
    web="$tmp/web/ccxview-web/ccxview.html"
fi
if [ -z "$win" ]; then
    get ccxview-windows-x86_64.zip
    unzip -q "$tmp/ccxview-windows-x86_64.zip" -d "$tmp/win"
    win="$tmp/win/ccxview-windows-x86_64/ccxview.exe"
fi
if [ -z "$lin" ]; then
    get ccxview-linux-x86_64.tar.gz
    mkdir -p "$tmp/lin" && tar -xzf "$tmp/ccxview-linux-x86_64.tar.gz" -C "$tmp/lin"
    lin="$tmp/lin/ccxview-linux-x86_64"
fi
if [ -z "$mac" ]; then
    get ccxview-macos-arm64.tar.gz
    mkdir -p "$tmp/mac" && tar -xzf "$tmp/ccxview-macos-arm64.tar.gz" -C "$tmp/mac"
    mac="$tmp/mac/ccxview-macos-arm64/ccxview"
fi
for f in "$web" "$win" "$lin/ccxview" "$mac"; do [ -f "$f" ] || { echo "build.sh: missing $f" >&2; exit 1; }; done

# bin/<platform>-<arch>/; .vscodeignore keeps the ccxview.ini of local runs out
rm -rf "$here/bin/ccxview.exe" "$here/bin/linux-x64/lib"   # the 0.2 layout; libraries of an older release
mkdir -p "$here/bin/win32-x64" "$here/bin/linux-x64/lib" "$here/bin/darwin-arm64" "$here/media"
cp "$win" "$here/bin/win32-x64/ccxview.exe"
cp "$lin/ccxview" "$here/bin/linux-x64/ccxview"
cp "$lin"/lib/*.so* "$here/bin/linux-x64/lib/"
cp "$mac" "$here/bin/darwin-arm64/ccxview"
chmod 755 "$here/bin/linux-x64/ccxview" "$here/bin/darwin-arm64/ccxview"   # kept where the file system has the bit
# the Emscripten script out of the one-file page; media/boot.js loads it
# (newer Emscripten writes <script id="mainScript">, older <script id=mainScript>)
node -e '
    const fs = require("fs"), h = fs.readFileSync(process.argv[1], "utf8");
    const m = /<script id="?mainScript"?>/.exec(h);
    if (!m) { console.error("no mainScript in the web build"); process.exit(1); }
    const a = m.index + m[0].length, b = h.indexOf("</script>", a);
    if (b < 0) { console.error("no mainScript in the web build"); process.exit(1); }
    fs.writeFileSync(process.argv[2], h.slice(a, b));
' "$web" "$here/media/ccxview.js"

cd "$here"
npx --yes @vscode/vsce package --allow-missing-repository --skip-license -o ccxview.vsix
if [ "${1:-}" = "--install" ]; then
    code --install-extension ccxview.vsix --force
fi
