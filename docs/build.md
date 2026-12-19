# Building ccxview

`make test-ndof-camera` checks raw 3D mouse axes through the actual camera code
without opening a window or device. It covers direction, screen-space rotation,
both up-axis conventions, poles, rolled views, pivots, flips and rotation locks,
and is also included in `make test`.

```sh
make                 # Linux/macOS -> build/ccxview
make RELEASE=1       # with link-time optimisation, as shipped
scripts/build-portable.sh  # the released Linux archive: built in a container, runs on glibc >= 2.28 (podman or docker)
make win             # Windows exe with zig cc or mingw-w64 -> build/win/ccxview.exe
make wasm            # browser build with Emscripten -> build/web/ccxview.html
build.bat            # Windows with MSVC (no console window; "build.bat console" for one)
make test            # unit tests
make uitest          # the interface clicked through by a script (src/ui_test.c); needs a display or Xvfb
make bench           # the timing tool, build/bench
scripts/pack-binaries.sh   # release archives in dist/
```

Add `-j8` to compile in parallel; every source is its own object, so a rebuild
compiles only what changed. `ccxview --version` prints the version from
[VERSION](../VERSION).

## Profiling

The program carries a small frame profiler (`src/prof.c/.h`), off by default. With
`--prof` (or `CCXVIEW_PROF=1`) every drawn frame writes one line to stderr (`@PF ...`):
milliseconds for the frame and its phases (anim, play, ui, setup, shadow, depth,
floor, draw, snk, commit) and, when steps blend, the step work (pset, setpos, disp,
field, decode, normals, shape_blend, shape_follow, interp_field, blend_fill,
tchanged, deckhl, dbcontact, cdisp, cd_build, cd_draw, cd_search, cd_proj).

```sh
ccxview model.frd --prof --max-fps 60
ccxview model.frd --prof --prof-scenario play,nav --prof-frames 300
CCXVIEW_PROF=1 CCXVIEW_PROF_SCENARIO=anim,play,nav ./build/ccxview model.frd
```

`--prof-scenario` drives the program with synthetic input — `anim` (Animate),
`play` (smooth Play), `playd` (discrete Play), `nav` (mouse drag and wheel in the
view, as real sapp events) — so a run is repeatable; `--prof-frames N` stops after
N drawn frames. The same settings exist as `CCXVIEW_PROF`, `CCXVIEW_PROF_SCENARIO`
and `CCXVIEW_PROF_FRAMES`. `@PGPU` (the renderer and whether it is software) and
`@PSCENARIO` (what was started) head the output. On a machine without a display
run it under `Xvfb`, e.g. `Xvfb :99 & DISPLAY=:99 ccxview ...`; the web build takes
the same flags in `Module.arguments`/`Module.ENV`.

When the profiler is off, every timed region is an inline branch on one global
(`cv_prof_on`); `cv_pnow()` does not read the clock and `cv_padd()` does not
accumulate, so a normal run is unaffected.

macOS (Apple Silicon): install the Xcode Command Line Tools (`xcode-select --install`),
then `make` builds `build/ccxview` against the Cocoa, QuartzCore and OpenGL frameworks
(sokol is compiled as Objective-C). `make test` runs the unit tests. CI builds the
`ccxview-macos-arm64.tar.gz` release archive on a macOS runner; it is unsigned, so
clear the quarantine flag with `xattr -d com.apple.quarantine ccxview`. This build is
less tested than Linux and Windows; please report problems.

Dependencies: a C compiler and, on Linux, X11 and OpenGL development headers.
The sources build with GCC, clang, mingw-w64, MSVC and Emscripten, and the platform
lives in two places only: `src/base.h` names it (`CV_OS_WINDOWS`, `CV_OS_MACOS`,
`CV_OS_LINUX`, `CV_OS_WEB`; `strcasecmp` and `CV_NOINLINE` for MSVC), and `src/os.h`
does what the system does (files, folders, the environment, processes, sleep), with
UTF-8 paths on every platform. Elsewhere, test `CV_OS_*` (a plain `if` where both
branches compile) and call `cv_fopen`, `cv_remove`, `cv_rename`, `cv_mkdirs`,
`cv_getenv`, `cv_run` ... instead of the C library; the few files that talk to a
system directly (graphics driver, crash handler, native dialogs, 3D mouse, the web
glue) are listed in `scripts/check-sources.sh`, which `make test` runs and which
refuses anything else. The `ci` workflow builds every platform and runs the tests on
Linux, macOS and Windows at each push.
Everything else is vendored (sokol, Nuklear, stb_image_write, stb_sprintf,
TinyExpr, miniz, minih264e, minimp4, tinyfiledialogs), and the UI fonts are
compiled in (Inter, Noto Sans Math, Lucide icons; regenerate with
`scripts/embed-fonts.py`). Licences: [vendor/README.md](../vendor/README.md).

## Releasing

Run `scripts/ui-test.sh`, change the number in `VERSION` (e.g. `0.2.0`), commit and
push to master. The pre-push hook runs `make test` first when `VERSION` changed.
Other pushes build nothing.

GitHub Actions ([release.yml](../.github/workflows/release.yml)) then builds Linux,
Windows, the web and macOS in four independent jobs. Each checks its program and
adds its own archive to the release `v0.2.0`, which becomes public once the first
three are through, with whatever they delivered; macOS adds its archive when it is
ready. The browser version on GitHub Pages follows the web job alone. If one fails,
"Re-run failed jobs" on the run's page repeats only that one and adds its archive.

The unit tests with the sanitizers run beside the builds, on Linux and macOS, and
hold up nothing: a red one means the release needs a look.

To build without releasing, run the workflow by hand from the Actions tab (it keeps
the archives for a week).

The released binaries carry no debug information. A crash report
(`ccxview-crash.txt`) is read with `scripts/symbolize.sh` and a local build of
the same version.

## Tests

- `make test`: the headless modules (readers, mesh, fields, units, loads per
  step, the clip cut, exports), with the address and undefined-behaviour
  sanitizers.
- `make uitest` (`scripts/ui-test.sh`): the real program driven by mouse events
  through its own event handler; checks that lists open, panels answer after
  every window is opened and closed, the wheel and drags do what they should.
  The cases run side by side in several programs (`UI_TEST_JOBS`), each on its own
  Xvfb, about a minute in all; only failures are printed, with the picture saved of
  each. `UI_TEST_ONLY="part of a name"` runs some of them. The render view's shadows
  are off unless a case or `UI_TEST_RENDER=1` turns them on. Not run by the release
  workflow: run it locally before raising `VERSION`.
- `ccxview model.frd --describe` prints what the window shows as text (field, how the
  colours spread, deformation, where the model lies in the view, messages), with a
  `note:` for what looks wrong: a change can be checked without opening a picture.
- `make fuzz`: byte-flips every sample file through every reader.

## Timing

`build/bench file.frd` prints what each stage takes. On one desktop PC:

| Model | Read | Surface | Clip cut, per position |
|---|---|---|---|
| 5.0 M elements, 800 MB binary `.frd` | 0.45 s | 0.89 s | 12 ms |
| 1.0 M elements, 426 MB ASCII `.frd` | 0.62 s | 0.21 s | 3 ms |

`make samples` writes these two models (`build/gen_frd`). Without a file:
`ccxview --check sample:lattice:elems=5000` generates 5 million elements (src/sample.h).

## Samples

- `samples/showcase/`: the plate with a hole (not in the browser build: its empty view opens the generated samples).
- `samples/elements/`: one small solved deck with every element type and feature.
- `samples/symbols/`: one tile per support, load, thermal load and constraint symbol.
- `samples/vessel/`: a pressure vessel for the stress linearization.
- `samples/cantilever/`: a cantilever under bending, torsion, both, and pressure,
  four steps for the tensor glyphs (`scripts/solve_showcase.sh cantilever`).
- `samples/contact_showcase/`: five small contact models in one deck (gap
  closing, sliding with friction, lift-off, interface opening, a tie with
  untied nodes), 8 increments (`scripts/solve_showcase.sh contact_showcase`;
  docs/features.md, Contact showcase).
- `samples/gears/`: a spur gear pair in mesh (17/29 teeth, m=5): C3D10, node to
  surface contact, NLGEOM: preloaded, then both gears turned one tooth pitch
  (a seamless loop); view at deformation scale 1; generated with gmsh by `scripts/gen_gears.py` (`scripts/solve_showcase.sh gears`).

Regenerate and solve one with `scripts/solve_showcase.sh NAME` (needs `ccx`).

Design notes: [spec.md](spec.md). Keywords read from a deck: [keywords.md](keywords.md).
