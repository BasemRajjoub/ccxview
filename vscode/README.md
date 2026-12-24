# ccxview for VS Code

Look at CalculiX results in VS Code, and let your AI agent look at them too.

One `ccxview.vsix` for Windows (x64, also Windows on Arm), Linux (x64) and macOS (Apple
Silicon): it carries the native ccxview for each. The viewer tab runs anywhere VS Code does.

## Install

1. Download [ccxview.vsix](https://github.com/BasemRajjoub/ccxview/releases/latest/download/ccxview.vsix), then
   `code --install-extension ccxview.vsix` (or in VS Code: Extensions, `...`, **Install from VSIX...**)
2. Click **CCX** in the activity bar on the left. Your workspace's models are listed; click one.
3. For AI agents: click the plug icon at the top of that panel (**Connect AI agents**) and tick
   the ones you use: Claude Code, Claude Desktop, Cursor, Windsurf, Gemini CLI, Codex.
   GitHub Copilot in VS Code has it without this step. Restart the agent once.

**Linux:** the agents' pictures and exports are drawn off the screen on your desktop's display,
or on a private X server if Xvfb is installed. On a machine without a desktop, install Xvfb:
`sudo apt install xvfb` (Debian, Ubuntu), `sudo dnf install xorg-x11-server-Xvfb` (Fedora),
`sudo pacman -S xorg-server-xvfb` (Arch). The tab needs none of this.

**macOS:** the agents' pictures and exports are made without showing a window or taking the focus.

**Other systems** (Linux on Arm, Intel Macs): the tab works; for the rest build ccxview
and set `ccxview.executable` to it.

## Panels

The tab opens with the side panels closed, so the model has the room. `[` opens the Scene
panel, `]` the Inspector (the icon rail does too); `ccxview.sidePanels` opens both every time.

## Large results

Above `ccxview.maxTabFileMB` (1500 MB) the tab does not read the `.frd` itself: the bundled
native ccxview reads it on disk, and the tab gets the mesh once and then each field as it is
needed. Everything works as for a small model; a 14 GB result with many increments opens in
seconds. Changing increment moves the field into the tab each time (0.6 s at 1 million
nodes), so Play is slower than in the native program.

The mesh still has to fit in the tab: 10 million hex elements did in a test.
`ccxview.largeFiles: off` offers the native window instead, as does VS Code in a browser.

## Ask your agent

- "What's the max von Mises stress in each step of beam.frd, and where?"
- "Show me the stress at step 3 with a section cut at 40% along x."
- "Which nodes in set ROOT are above 250 MPa?"
- "Make a GIF of the deformation and put it in docs/."
- "Open it in a tab, viewed from the back, viridis with 6 bands."
- "Write me a PDF report of this model."

## Tools the agent gets

| Tool | Does |
|---|---|
| `ccxview_info` | size, increments, fields, sets, materials |
| `ccxview_values` | max / min / mean with node id and position; values at nodes; per set, box, limit; per increment |
| `ccxview_image` | a picture: field, step, rotation, section cut, deformation, colours, labels; several angles at once; `ui` includes the program's panels |
| `ccxview_export` | mp4, gif, png, csv, vtk, ParaView pvd, frame sequences |
| `ccxview_report` | model summary, Markdown or PDF |
| `ccxview_show` | opens or changes a tab in VS Code |
| `ccxview_view_screenshot` | what you are looking at in that tab, after you rotated or clicked |
| `ccxview_logs` | console output of that tab (load log, warnings, errors), for debugging |
| `ccxview_help` | the full command line, for anything else |

The three tab tools (`ccxview_show`, `ccxview_view_screenshot`, `ccxview_logs`) need VS Code
open. All the others run ccxview hidden in the background: no window opens, your focus is not
taken, and they
work with VS Code closed. `ccxview_export`, `ccxview_report` and the `save`
of `ccxview_image` refuse to replace a file that already exists unless called with
`overwrite: true`.

## Build

`bash build.sh` makes `ccxview.vsix` from the latest ccxview release (Git Bash, Linux or macOS;
needs node, gh, unzip, tar); `bash build.sh --install` also installs it. Local builds instead of
the release: `WEB_HTML=`, `WIN_EXE=`, `LINUX_DIR=` (ccxview with its `lib/`), `MAC_EXE=`.
