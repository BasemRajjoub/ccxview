# ccxview for VS Code

Look at CalculiX results in VS Code, and let your AI agent look at them too.

One `ccxview.vsix` for Windows (x64, also Windows on Arm), Linux (x64) and macOS (Apple
Silicon): it carries the native ccxview for each. The viewer tab runs anywhere VS Code does.

## Install

1. `code --install-extension ccxview.vsix` (or in VS Code: Extensions, `...`, **Install from VSIX...**)
2. Click **CCX** in the activity bar on the left. Your workspace's models are listed; click one.
3. For AI agents: click the plug icon at the top of that panel (**Connect AI agents**) and tick
   the ones you use: Claude Code, Claude Desktop, Cursor, Windsurf, Gemini CLI, Codex.
   GitHub Copilot in VS Code has it without this step. Restart the agent once.

**Linux:** the agents' pictures and exports are drawn on a hidden X server, so install Xvfb
once: `sudo apt install xvfb` (Debian, Ubuntu), `sudo dnf install xorg-x11-server-Xvfb`
(Fedora), `sudo pacman -S xorg-server-xvfb` (Arch). Without it they use your desktop's
display: ccxview after 0.2.8 keeps its window off the screen there, 0.2.8 shows it briefly
for each picture. With neither (a bare server) they say so. The tab needs none of this.

**macOS:** ccxview after 0.2.8 makes the agents' pictures and exports without showing a
window or taking the focus. With 0.2.8 a ccxview window briefly appears and takes the focus
each time.

**Other systems** (Linux on Arm, Intel Macs): the tab works; for the rest build ccxview
and set `ccxview.executable` to it.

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
taken (except with ccxview 0.2.8 on macOS, or on Linux without Xvfb, see above), and they
work with VS Code closed. `ccxview_export`, `ccxview_report` and the `save`
of `ccxview_image` refuse to replace a file that already exists unless called with
`overwrite: true`.

## Build

`bash build.sh` makes `ccxview.vsix` from the latest ccxview release (Git Bash, Linux or macOS;
needs node, gh, unzip, tar); `bash build.sh --install` also installs it. Local builds instead of
the release: `WEB_HTML=`, `WIN_EXE=`, `LINUX_DIR=` (ccxview with its `lib/`), `MAC_EXE=`.
