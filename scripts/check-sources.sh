#!/usr/bin/env sh
# check-sources.sh -- the source lists of Makefile and build.bat must agree, and the
# sources must stay buildable by MSVC (build.bat), which GCC, clang and mingw do not check.
cd "$(dirname "$0")/.."
mk=$(sed -n 's/^CORE = //p; s/^APP  = //p' Makefile | tr ' ' '\n' | grep '\.c$' | sort)
bat=$(sed -n 's/^set SRC=//p' build.bat | tr ' ' '\n' | tr '\\' '/' | grep '^src/' | grep -v 'sokol_impl' | sort)
if [ "$mk" != "$bat" ]; then
    echo "check-sources: Makefile and build.bat list different sources:" >&2
    t="${TMPDIR:-/tmp}/ccxview_sources.$$"
    echo "$mk" > "$t.mk"; echo "$bat" > "$t.bat"
    diff "$t.mk" "$t.bat" >&2; rm -f "$t.mk" "$t.bat"
    exit 1
fi

# One place for the platform (see src/base.h and src/os.h). Only these files may name
# a platform or compiler, include a system header or call the C library's file,
# process and environment functions; the rest use CV_OS_* and os.h, which are UTF-8
# on Windows and the same everywhere.
PLATFORM='src/base.h src/os.c src/gpu.c src/log.c src/filedlg.c src/ndof.c src/web.c src/sokol_impl.c'
VENDOR_GLUE='src/calc.c src/report_pdf.c src/video_h264.c src/video_mp4.c src/video_impl.h'   # wrap vendored code
listed() {  # (a function: bash 3.2, macOS's sh, cannot read a case inside $(...))
    case " $PLATFORM $VENDOR_GLUE " in *" $1 "*) return 0 ;; esac
    return 1
}
others=$(for f in src/*.c src/*.h; do listed "$f" || echo "$f"; done)
glue=$(for f in $VENDOR_GLUE; do echo "$f"; done)
bad() {     # $1: what to use instead; $2: ERE; $3: files
    hits=$(grep -nE "$2" $3 /dev/null | grep -vE '^[^:]+:[0-9]+:[[:space:]]*(/\*|\*|//)')
    [ -z "$hits" ] && return 0
    echo "check-sources: $1:" >&2
    echo "$hits" >&2
    fail=1
}
fail=0
bad "name the platform with CV_OS_* (src/base.h)" \
    '(^|[^A-Za-z0-9_])(_WIN32|_WIN64|__APPLE__|__MACH__|__linux__|__unix__|__EMSCRIPTEN__|__MINGW32__|__MINGW64__|_MSC_VER|__GNUC__|__clang__|__attribute__)($|[^A-Za-z0-9_])' "$others"
bad "ask os.h, not the system" \
    '#[[:space:]]*include[[:space:]]*<(windows|unistd|pthread|dirent|direct|io|fcntl|dlfcn|signal|emscripten|strings|shellapi)\.h>|#[[:space:]]*include[[:space:]]*<(sys|mach|mach-o|emscripten|X11)/' "$others $glue"
bad "use os.h (cv_fopen, cv_remove, cv_rename, cv_mkdir, cv_getenv, cv_run ...): UTF-8 on Windows" \
    '(^|[^A-Za-z0-9_.>])(fopen|_wfopen|freopen|remove|rename|getenv|setenv|unsetenv|putenv|mkdir|_mkdir|rmdir|_rmdir|unlink|system|popen|access|lstat|opendir|realpath|getcwd|chdir|nanosleep|usleep|Sleep)\(' "$others $glue"
bad "MSVC has no __attribute__: CV_NOINLINE (src/base.h)" '__attribute__' "$glue"
[ $fail = 0 ] || exit 1
echo "check-sources: ok ($(echo "$mk" | wc -l | tr -d ' ') files)"
