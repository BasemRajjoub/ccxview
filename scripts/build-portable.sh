#!/usr/bin/env bash
# build-portable.sh -- the released Linux archive, dist/ccxview-linux-x86_64.tar.gz.
#
# A program needs at least the glibc it was built on, so it is built in a container with
# an old one: manylinux_2_28 (AlmaLinux 8, glibc 2.28 of 2018, GCC 14). The image is pinned;
# a newer one is a change of IMG here. Needs podman or docker. The build runs on a copy
# inside the container: build/ stays as it is.
set -euo pipefail
cd "$(dirname "$0")/.."
IMG=quay.io/pypa/manylinux_2_28_x86_64:2026.12.11-1
RUN=${CONTAINER:-$(command -v docker || command -v podman)} || { echo "podman or docker needed" >&2; exit 1; }
mkdir -p dist
# Built once and kept: the image with the headers and ccache, and the compiled objects
# (ccache, in $CACHE). A rebuild compiles only what changed; the link (LTO) is redone.
CACHE=${CCXVIEW_CACHE:-$HOME/.cache/ccxview-portable}
mkdir -p "$CACHE"
# ccache is unpacked without owners: its rpm wants a group of its own, which a rootless
# podman with only one user mapped (no sub-UID range, or a sandbox) cannot give.
$RUN build -t "ccxview-build:${IMG##*:}" - <<EOF
FROM $IMG
RUN yum install -y -q libX11-devel libXi-devel libXcursor-devel mesa-libGL-devel cpio >/dev/null \\
    && cd /tmp && yum download -q ccache && rpm2cpio ccache-*.rpm | (cd / && cpio -idm --quiet --no-preserve-owner) \\
    && rm ccache-*.rpm && ccache --version >/dev/null
EOF
$RUN run --rm -v "$PWD:/src:ro" -v "$PWD/dist:/out" -v "$CACHE:/ccache" -e CCACHE_DIR=/ccache "ccxview-build:${IMG##*:}" bash -euo pipefail -c '
    mkdir /w && cd /w
    tar -C /src --exclude=./build --exclude=./dist --exclude=./.git --exclude=./.claude -cf - . | tar -xf -
    make -j"$(nproc)" CC="ccache cc" RELEASE=1 all build/bench

    # the program as built: every sample file is read, and a crash report names the
    # culprit (the function; LTO leaves no line numbers here)
    for f in samples/*/*.frd samples/*/*.inp; do ./build/bench --quiet "$f"; done
    ! ./build/bin/ccxview --crash-test
    scripts/symbolize.sh ccxview-crash.txt build/bin/ccxview | tee crash.txt
    grep -q "crash_test_b at " crash.txt

    scripts/pack-binaries.sh
    cp dist/*.tar.gz /out/'
