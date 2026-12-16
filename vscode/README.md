# ccxview for VS Code

Look at CalculiX results in VS Code, and let your AI agent look at them too.

Windows for now (the extension bundles `ccxview.exe`).

## Install

1. `code --install-extension ccxview.vsix`
2. Click **CCX** in the activity bar on the left. Your workspace's models are listed; click one.
3. For AI agents: click the plug icon at the top of that panel (**Connect AI agents**) and tick
   the ones you use: Claude Code, Claude Desktop, Cursor, Windsurf, Gemini CLI, Codex.
   GitHub Copilot in VS Code has it without this step. Restart the agent once.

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
| `ccxview_image` | a picture: field, step, rotation, section cut, deformation, colours, labels; several angles at once |
| `ccxview_export` | mp4, gif, png, csv, vtk, ParaView pvd, frame sequences |
| `ccxview_report` | model summary, Markdown or PDF |
| `ccxview_show` | opens or changes a tab in VS Code |
| `ccxview_view_screenshot` | what you are looking at in that tab, after you rotated or clicked |
| `ccxview_help` | the full command line, for anything else |

All of them except the last two tab tools run ccxview hidden in the background: no window
opens, your focus is not taken, and they work with VS Code closed.

## Build

`bash build.sh` makes `ccxview.vsix` from the latest ccxview release; `bash build.sh --install`
also installs it.
