# ccxview -- Linux / macOS build. Windows: build.bat
#   make            standalone build -> build/ccxview (Linux: launcher + bin/ + lib/)
#   make RELEASE=1  same with link-time optimisation, as shipped
#   scripts/pack-binaries.sh   the release archives in dist/ (what CI attaches to a release)
#   make bundle-mesa   + Mesa llvmpipe in build/lib/mesa (software renderer, large)
#   scripts/build-portable.sh   the released Linux archive, built in a container on an old glibc (podman/docker)
#   make win        Windows cross build, zig cc if zig is on PATH else mingw-w64 (ZIG= forces mingw; CI uses it) -> build/win/ccxview.exe (static runtime,
#                   no console window; WIN_CONSOLE=1 for one)
#   make wasm       browser build (Emscripten) -> build/web/ccxview.html
#   make test       headless unit tests
#   make uitest     the interface clicked through by a script (needs a display or Xvfb)
#   make bench      headless timing tool
#   make gen        synthetic .frd generator
#   make corpus     parse every .frd under $(CCX_EXAMPLES)
#   make fuzz       byte-flip the sample files through every reader (never crash)
#   make samples    test files into build/samples (showcase + elements + examples + synthetic 1M/5M)
#   scripts/solve_showcase.sh [showcase|elements]   regenerate + solve a sample deck with ccx
#
# Every source compiles to its own object under build/obj/<variant>/ (with a .d file
# listing the headers it includes), so a change rebuilds only what it touches, and
# make -j compiles in parallel.

# a git checkout uses the project's hooks (scripts/git-hooks), unless it has its own
ifneq ($(wildcard .git),)
  $(shell git config core.hooksPath >/dev/null 2>&1 || git config core.hooksPath scripts/git-hooks 2>/dev/null)
endif

CC      ?= cc
# OPT is the optimisation for every build; RELEASE=1 (the shipped binaries, implied by
# win and wasm) adds link-time optimisation. No -march: the binaries travel.
OPT     ?= -O3 -fno-math-errno
RELEASE ?= 0
LTO      = $(if $(filter 1,$(RELEASE)),$(if $(filter Darwin,$(UNAME)),-flto,-flto=auto -Wno-maybe-uninitialized),)   # LTO sees across files and guesses wrong about init
CFLAGS  ?= $(OPT) -g $(LTO)
CFLAGS  += -std=c99 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-format-truncation
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE -DSOKOL_GLCORE -Ivendor -Ivendor/libwebp/src

UNAME := $(shell uname -s)
ifeq ($(UNAME),Darwin)
  GUI_LIBS = -framework Cocoa -framework QuartzCore -framework OpenGL
  IMPL_FLAGS = -x objective-c
  CPPFLAGS += -D_DARWIN_C_SOURCE   # -D_POSIX_C_SOURCE hides madvise, _SC_NPROCESSORS_ONLN & co on macOS
  STATIC_LIBGCC =                  # clang rejects -static-libgcc
  CORE_EXTRA = vendor/tinyfiledialogs.c
else
  STATIC_LIBGCC = -static-libgcc
  GUI_CFLAGS := $(shell pkg-config --cflags x11 xi xcursor gl 2>/dev/null)
  GUI_LIBS   := $(shell pkg-config --libs x11 xi xcursor gl 2>/dev/null || echo -lX11 -lXi -lXcursor -lGL) -ldl -lpthread -lm
endif

CORE = src/webpenc.c src/frd.c src/frdblob.c src/serve.c src/units.c src/look.c src/nrm.c src/failure.c src/quality.c src/report.c src/report_pdf.c src/integ.c src/shell.c src/rebar.c src/mesh.c src/field.c src/glyph.c src/traj.c src/calc.c src/calclib.c src/os.c src/prof.c src/filedlg.c src/dat.c src/datip.c src/nodalrec.c src/elemnodal.c src/ndof.c src/eclass.c src/gauss.c src/inp.c src/inp_localsys.c src/inp_loads.c src/inp_steps.c src/cap.c src/label.c src/fbd.c src/cgx.c src/sta.c src/log.c src/cfg.c src/idlist.c src/selset.c src/seltopo.c src/selfilter.c src/export.c src/export_vtu.c src/path.c src/stl.c src/cel.c src/contact.c src/clayer.c src/measure.c src/clipplane.c src/pickinfo.c src/selstats.c src/steppos.c src/interp.c src/tbtext.c src/gif.c src/video.c src/video_h264.c src/video_mp4.c src/fsearch.c src/cpal.c src/viewcube.c src/cli_help.c src/symnodes.c src/cambl.c src/sample.c src/sample_gears.c src/sample_turbine.c src/sample_flange.c src/sample_crush.c src/sample_debond.c src/sample_wing.c src/sample_bridge.c src/sample_plate.c src/sample_lattice.c
APP  = src/app.c src/app_field.c src/app_remote.c src/app_steppos.c src/app_interp.c src/app_overlay.c src/app_tensor.c src/app_traj.c src/app_path.c src/app_linearize.c src/app_cam.c src/app_load.c src/app_settings.c src/app_gauss.c src/app_nrec.c src/app_enodal.c src/app_deck.c src/app_fail.c src/app_mesh.c src/app_shell.c src/app_loads.c src/app_fbd.c src/app_select.c src/app_seltools.c src/app_selfe.c src/app_selfilter.c src/app_seluse.c src/app_label.c src/app_labelpos.c src/app_sidecar.c src/app_integ.c src/app_stl.c src/app_contact.c src/app_cdisp.c src/app_clayer.c src/app_see.c src/app_measure.c src/app_clip.c src/app_inspect.c src/app_title.c src/app_report.c src/app_picture.c src/app_pvd.c src/app_eclass.c src/render.c src/render_ao.c src/render_bg.c src/render_shadow.c src/app_look.c src/ui.c src/ui_probetag.c src/ui_style.c src/ui_panels.c src/ui_view.c src/ui_bars.c src/ui_viewcube.c src/ui_vcube_font.c src/ui_gizmo.c src/ui_gizmo_btn.c src/ui_gizmo_menu.c src/render_vcube.c src/ui_tbar.c src/ui_tbar_items.c src/ui_windows.c src/ui_fail.c src/ui_cpal.c src/ui_report.c src/ui_picture.c src/ui_pvd.c src/ui_mesh.c src/ui_info.c src/ui_deck.c src/ui_menu.c src/ui_label.c src/ui_stl.c src/ui_contact.c src/ui_fopts.c src/ui_measure.c src/ui_clip.c src/ui_look.c src/ui_kit.c src/ui_search.c src/ui_palette.c src/ui_tabs.c src/ui_rail.c src/ui_fpick.c src/ui_fpick_src.c src/ui_glass.c src/ui_modern.c src/ui_settings.c src/app_cmds.c src/app_cmds_lib.c src/ui_title.c src/ui_plots.c src/ui_integ.c src/ui_rebar.c src/ui_select.c src/ui_inspector.c src/ui_test.c src/font_data.c src/gpu.c src/app_idle.c src/app_render.c src/app_sample.c src/app_describe.c src/ui_sample.c
# libwebp (vendor/libwebp, unmodified): the WebP writer. One object per file, no warnings of ours.
# Its pattern rules stand before the generic ones: make 3.81 (macOS) takes the first that fits.
WEBP_SRC = $(wildcard vendor/libwebp/src/*/*.c vendor/libwebp/sharpyuv/*.c)
CCX_EXAMPLES ?= $(HOME)/CalculiX-Examples

# the release version (VERSION; bumping it on master makes a release, see .github/workflows),
# given only to app.c so a bump recompiles that one file
.DEFAULT_GOAL := all
VERSION_STR := $(shell cat VERSION 2>/dev/null)
VERSION_DEF =
$(addsuffix /src/app.o,build/obj/dev build/obj/release build/win/obj build/web/obj): VERSION
$(addsuffix /src/app.o,build/obj/dev build/obj/release build/win/obj build/web/obj): VERSION_DEF = -DCV_VERSION_NUM=$(VERSION_STR)

ifeq ($(UNAME),Darwin)
all: build/ccxview
else
all: build/bin/ccxview
	scripts/bundle.sh build/bin/ccxview
bundle-mesa: build/bin/ccxview
	scripts/bundle.sh build/bin/ccxview --mesa
endif

# one object directory per set of flags, so switching RELEASE never mixes them
OBJ = build/obj/$(if $(filter 1,$(RELEASE)),release,dev)
NATIVE_OBJ = $(patsubst %.c,$(OBJ)/%.o,$(CORE) $(CORE_EXTRA) $(WEBP_SRC) $(APP))
DEPS = -MMD -MP -MF $(@:.o=.d) -MT $@

$(OBJ)/src/sokol_impl.o: src/sokol_impl.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(GUI_CFLAGS) $(OPT) $(LTO) $(DEPS) -std=c99 -w $(IMPL_FLAGS) -c $< -o $@
$(OBJ)/vendor/libwebp/%.o: vendor/libwebp/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Ivendor/libwebp $(CFLAGS) -w $(DEPS) -c $< -o $@

$(OBJ)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(VERSION_DEF) $(GUI_CFLAGS) $(CFLAGS) $(DEPS) -c $< -o $@

build/ccxview build/bin/ccxview: $(NATIVE_OBJ) $(OBJ)/src/sokol_impl.o
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $^ -o $@ $(STATIC_LIBGCC) $(GUI_LIBS) -lm

# the vendored MP4 muxer reads unaligned words on purpose: it is compiled
# without the sanitizers, everything of ours with them
build/video_mp4_nosan.o: src/video_mp4.c src/video_impl.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(OPT) -std=c99 -w -c $< -o $@
# an undefined-behaviour finding fails the test, as a bad address does
SAN = -fsanitize=address,undefined -fno-sanitize-recover=undefined
# clang's object-size check misreads the vendored H.264 encoder's backwards fill of an array
build/obj/test/src/video_h264.o: SAN += -fno-sanitize=object-size,pointer-overflow   # and clang 21 flags its offsets on a null pointer
ifneq (,$(findstring MINGW,$(UNAME)))   # no libdl; the system libraries, and sokol_app is not linked in
  TEST_EXTRA = vendor/tinyfiledialogs.c
  TEST_DL = -lopengl32 -lcomdlg32 -lole32 -lshell32 -luser32 -lgdi32 -Wl,-Xlink=-force:unresolved
else
  TEST_DL = -ldl
endif
TEST_OBJ = $(patsubst %.c,build/obj/test/%.o,tests/test_main.c $(filter-out src/video_mp4.c,$(CORE)) $(CORE_EXTRA) $(TEST_EXTRA) $(WEBP_SRC) src/gpu.c)
# libwebp is fuzzed upstream: only the address check here, its intended shifts and the like are not ours
build/obj/test/vendor/libwebp/%.o: vendor/libwebp/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Ivendor/libwebp $(CFLAGS) -w -DCV_DEBUG -fsanitize=address $(DEPS) -c $< -o $@
build/obj/test/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DCV_DEBUG $(SAN) $(DEPS) -c $< -o $@
build/test_main: $(TEST_OBJ) build/video_mp4_nosan.o
	$(CC) $(CFLAGS) $(SAN) $^ -o $@ -lm -lpthread $(TEST_DL)

NDOF_TEST_GC = -Wl,--gc-sections
ifeq ($(UNAME),Darwin)
  NDOF_TEST_GC = -Wl,-dead_strip
endif
ifneq (,$(findstring MINGW,$(UNAME)))
  # lld reports the unused part's undefined symbols before it strips that part
  NDOF_TEST_GC += -Wl,-Xlink=-force:unresolved
endif
build/test_ndof_camera: tests/test_ndof_camera.c src/app_cam.c src/ndof.c $(wildcard src/*.h)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN) -ffunction-sections -fdata-sections tests/test_ndof_camera.c src/app_cam.c src/ndof.c -o $@ $(NDOF_TEST_GC) -lpthread -lm

.PHONY: test-ndof-camera
test-ndof-camera: build/test_ndof_camera
	./build/test_ndof_camera

test: build/test_main test-ndof-camera
	./build/test_main
	scripts/check-sources.sh
	sh tests/launcher.sh

# the interface, clicked through by a script in the real program (src/ui_test.c);
# needs a display or Xvfb. Failure pictures: build/ui-test/
uitest: all
	scripts/ui-test.sh

build/bench: $(patsubst %.c,$(OBJ)/%.o,tests/bench.c $(CORE) $(WEBP_SRC))
	$(CC) $(CFLAGS) $^ -o $@ -lm -lpthread

build/gen_frd: tests/gen_frd.c tests/frd_write.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/gen_frd.c -o $@ -lm

bench: build/bench
gen: build/gen_frd

corpus: build/bench
	find "$(CCX_EXAMPLES)" -name '*.frd' -print0 | xargs -0 -n1 ./build/bench --quiet

# byte-flip every sample file 300 times each; the readers must never crash
fuzz: build/bench
	for f in samples/showcase/showcase.frd samples/showcase/showcase.inp samples/showcase/showcase.dat \
	         samples/showcase/showcase.sta samples/showcase/showcase.cvg samples/elements/elements.frd \
	         samples/elements/elements.inp samples/elements/elements.dat samples/showcase/pin.stl; do ./build/bench --fuzz 300 "$$f" || exit 1; done

SAMPLES = Kasten/Kasten.frd NonLinear/3PB/Biegung.frd Contact/Eyebar/eyebar.frd \
          Elements/Shell/shell.frd Linear/Plates/plates.frd Thermal/Thermografie/Naht.frd \
          Streifen/b.frd Test/BeamSections/b32.frd

samples: build/gen_frd
	@mkdir -p build/samples
	cp samples/showcase/showcase.inp samples/showcase/showcase.frd samples/showcase/showcase.dat \
	   samples/showcase/showcase.sta samples/showcase/showcase.cvg samples/elements/elements.inp \
	   samples/elements/elements.frd samples/elements/elements.dat samples/elements/elements.sta build/samples/
	-for f in $(SAMPLES); do cp "$(CCX_EXAMPLES)/$$f" "build/samples/$$(echo $$f | tr / _)" 2>/dev/null; done
	[ -e build/samples/synthetic_1M_ascii.frd ] || ./build/gen_frd 1000000 build/samples/synthetic_1M_ascii.frd
	[ -e build/samples/synthetic_5M_binary.frd ] || ./build/gen_frd 5000000 build/samples/synthetic_5M_binary.frd --binary

# ---- Windows cross build. Either mingw-w64 (MINGW names the compiler; MINGW_LDFLAGS
# adds e.g. -L<dir of libmcfgthread.a> on toolchains that need it) or, with ZIG=zig
# (or a path to it), zig cc + zig rc: one self-contained toolchain, nothing to install
# on NixOS beyond the zig package.
MINGW ?= x86_64-w64-mingw32-gcc
WINDRES ?= $(MINGW:gcc=windres)
MINGW_LDFLAGS ?=
ZIG ?= $(shell command -v zig 2>/dev/null)
# Debug info, stripped from the release (pack-binaries.sh) and read by scripts/symbolize.sh on a local build.
# mingw gcc 8 and older die on -g with LTO (internal compiler error in dwarf2out): they
# get -g1, functions and lines without variables, which is all a stack trace needs.
ifeq ($(origin WIN_G),undefined)
  WIN_GCC_MAJOR := $(if $(ZIG),,$(firstword $(subst ., ,$(shell $(MINGW) -dumpversion 2>/dev/null))))
  WIN_G := $(if $(filter 4 5 6 7 8,$(WIN_GCC_MAJOR)),-g1,-g)
endif
# GUI subsystem: no cmd window behind the viewer. WIN_CONSOLE=1 keeps one (debugging).
WIN_SUBSYS = $(if $(filter 1,$(WIN_CONSOLE)),-mconsole,-mwindows)
WIN_SRC = $(CORE) $(APP) vendor/tinyfiledialogs.c $(WEBP_SRC)
ifneq ($(ZIG),)
WIN_CC = $(ZIG) cc --target=x86_64-windows-gnu
WIN_LTO =                                   # zig's lld cannot LTO against the mingw C runtime
WIN_ICON = build/win/icon.res
WIN_DEFS =
WIN_LINK = $(if $(filter 1,$(WIN_CONSOLE)),-Wl$(,)--subsystem$(,)console,-Wl$(,)--subsystem$(,)windows)
else
WIN_CC = $(MINGW)
WIN_LTO = -flto=auto                        # plain -flto links on one core
WIN_ICON = build/win/icon.o
WIN_DEFS = -D__USE_MINGW_ANSI_STDIO=1                # printf with %zu on the old msvcrt too
WIN_LINK = $(WIN_SUBSYS) $(MINGW_LDFLAGS) -static -static-libgcc
endif
, := ,
# zig cc caches every compile by content (ZIG_GLOBAL_CACHE_DIR), but not when asked for
# dependency files: so with zig each object depends on every header and zig skips what
# did not change; mingw writes .d files like the native build
WIN_CFLAGS = $(OPT) $(WIN_G) $(WIN_LTO) -std=c99 $(WIN_DEFS) -DSOKOL_GLCORE -Ivendor -Ivendor/libwebp/src $(if $(ZIG),,$(DEPS))
WIN_HDRS = $(if $(ZIG),$(wildcard src/*.h vendor/*.h) vendor/miniz.c $(WEBP_SRC) $(wildcard vendor/libwebp/src/*/*.h vendor/libwebp/sharpyuv/*.h),)
WIN_OBJ = $(patsubst %.c,build/win/obj/%.o,$(WIN_SRC))
win: build/win/ccxview.exe
build/win/obj/src/sokol_impl.o: src/sokol_impl.c $(WIN_HDRS)
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_CFLAGS) -w -c $< -o $@
build/win/obj/vendor/libwebp/%.o: vendor/libwebp/%.c $(WIN_HDRS)
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_CFLAGS) -Ivendor/libwebp -w -c $< -o $@
build/win/obj/%.o: %.c $(WIN_HDRS)
	@mkdir -p $(dir $@)
	$(WIN_CC) $(WIN_CFLAGS) -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
	    -Wno-format-truncation -Wno-cast-function-type -Wno-typedef-redefinition $(VERSION_DEF) -c $< -o $@
build/win/icon.o: res/ccxview.rc res/ccxview.ico res/ccxview.manifest
	@mkdir -p build/win
	$(WINDRES) $< -O coff -o $@
build/win/icon.res: res/ccxview.rc res/ccxview.ico res/ccxview.manifest
	@mkdir -p build/win
	$(ZIG) rc /fo $@ $<
build/win/ccxview.exe: $(WIN_OBJ) build/win/obj/src/sokol_impl.o $(WIN_ICON)
	$(WIN_CC) $(OPT) $(WIN_G) $(WIN_LTO) $^ -o $@ $(WIN_LINK) \
	    -lkernel32 -luser32 -lgdi32 -lshell32 -lopengl32 -lcomdlg32 -lole32
	@echo "built $@ (test with: wine $@ model.frd)"

clean:
	rm -rf build

.PHONY: all test uitest bench gen corpus samples clean bundle-mesa win fuzz

# ---- browser build (Emscripten). One self-contained HTML file: no model inside, it opens
# on the empty view with the samples (generated in the code) and Open. CI publishes it as
# the GitHub Pages site. No threads (plain hosting has no SharedArrayBuffer).
EMCC ?= emcc
WASM_SRC = $(CORE) $(APP) $(WEBP_SRC) src/web.c src/sokol_impl.c
WASM_OBJ = $(patsubst %.c,build/web/obj/%.o,$(WASM_SRC))
wasm: build/web/ccxview.html
build/web/obj/vendor/libwebp/%.o: vendor/libwebp/%.c
	@mkdir -p $(dir $@)
	$(EMCC) -O3 -flto -std=gnu99 -w -Ivendor/libwebp -Ivendor/libwebp/src $(DEPS) -c $< -o $@
build/web/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(EMCC) -O3 -flto -std=gnu99 -Wall -Wno-unused-parameter -Wno-missing-field-initializers -Wno-macro-redefined \
	    -Wno-typedef-redefinition -DSOKOL_GLES3 -Ivendor -Ivendor/libwebp/src $(VERSION_DEF) $(DEPS) -c $< -o $@
build/web/ccxview.html: $(WASM_OBJ) web/shell.html
	$(EMCC) -O3 -flto $(WASM_OBJ) -o $@ --shell-file web/shell.html \
	    -sSINGLE_FILE=1 -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sFORCE_FILESYSTEM=1 \
	    -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB \
	    -sEXPORTED_FUNCTIONS=_main,_malloc,_free -sEXPORTED_RUNTIME_METHODS=FS,UTF8ToString,stringToUTF8,HEAPU8,callMain \
	    -lGL

# the headers each object was built from (written by -MMD)
-include $(NATIVE_OBJ:.o=.d) $(OBJ)/src/sokol_impl.d $(OBJ)/tests/bench.d $(WIN_OBJ:.o=.d) $(WASM_OBJ:.o=.d) $(TEST_OBJ:.o=.d)
