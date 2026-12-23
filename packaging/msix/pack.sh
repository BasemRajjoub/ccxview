#!/usr/bin/env bash
# pack.sh EXE [OUT_DIR] -- the Microsoft Store package of an already built ccxview.exe:
#   OUT_DIR/ccxview-<version>-x64.msix   (default OUT_DIR: dist), unsigned: the Store signs it
# The version is (major+1).minor.patch.0 of VERSION: the Store refuses a first number 0.
# Needs makeappx.exe and makepri.exe of the Windows SDK: found under Program Files on
# Windows, else named by SDK_BIN (the folder holding them). RUN=wine runs them on Linux.
set -euo pipefail
exe=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
mkdir -p "${2:-dist}"
out=$(cd "${2:-dist}" && pwd)
root=$(cd "$(dirname "$0")/../.." && pwd)
RUN=${RUN:-}
export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'    # Git Bash: /d is an option, not a path

IFS=. read -r major minor patch < <(tr -d ' \r\n' < "$root/VERSION"; echo)
version="$((major + 1)).$minor.$patch.0"

if [ -z "${SDK_BIN:-}" ]; then
    SDK_BIN=$(ls -d "/c/Program Files (x86)/Windows Kits/10/bin"/10.*/x64 2>/dev/null | sort -V | tail -1)
fi
[ -e "$SDK_BIN/makeappx.exe" ] && [ -e "$SDK_BIN/makepri.exe" ] || {
    echo "pack.sh: makeappx.exe / makepri.exe not found; set SDK_BIN" >&2; exit 1; }

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir "$stage/pkg" "$stage/pkg/licenses"
cp -R "$root/packaging/msix/Assets" "$stage/pkg/"
cp "$exe" "$stage/pkg/ccxview.exe"
cp "$root/LICENSE" "$stage/pkg/licenses/LICENSE-ccxview.txt"
cp "$root"/vendor/fonts/*.txt "$root"/vendor/licenses/*.txt "$stage/pkg/licenses/"
sed "s/Version=\"0\.0\.0\.0\"/Version=\"$version\"/" "$root/packaging/msix/AppxManifest.xml" > "$stage/pkg/AppxManifest.xml"
grep -q "Version=\"$version\"" "$stage/pkg/AppxManifest.xml"

# relative names only from here on: the same words work natively and under wine
cd "$stage"
# resources.pri tells Windows which scale and targetsize picture to take
$RUN "$SDK_BIN/makepri.exe" createconfig /cf priconfig.xml /dq en-US /o
sed -i '/<packaging>/,/<\/packaging>/d' priconfig.xml    # one resources.pri, no split per scale
$RUN "$SDK_BIN/makepri.exe" new /pr pkg /cf priconfig.xml /mn pkg/AppxManifest.xml /of pkg/resources.pri /o
name="ccxview-$version-x64.msix"
$RUN "$SDK_BIN/makeappx.exe" pack /d pkg /p "$name" /o
mv "$name" "$out/"
echo "packed $out/$name"
