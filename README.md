# ccxview

Fast, portable viewer for CalculiX results and models. One small executable written in C, no installation.

![ccxview](docs/img/hero.png)

**Try it in the browser:** https://basemrajjoub.github.io/ccxview/

**Download:**
[Linux](https://github.com/BasemRajjoub/ccxview/releases/latest/download/ccxview-linux-x86_64.tar.gz) ·
[Windows](https://github.com/BasemRajjoub/ccxview/releases/latest/download/ccxview-windows-x86_64.zip) ·
[macOS](https://github.com/BasemRajjoub/ccxview/releases/latest/download/ccxview-macos-arm64.tar.gz) ·
[Web, one HTML file](https://github.com/BasemRajjoub/ccxview/releases/latest/download/ccxview-web.zip) ·
[VS Code extension](https://github.com/BasemRajjoub/ccxview/releases/latest/download/ccxview.vsix)

**Website, pricing and support:** https://ccxview.com

## Features

- **Fast:** 5 million elements (800 MB `.frd`) read in 0.45 s; fields decoded only when shown; GPU drawing, software fallback.
- **Portable:** Linux, Windows, macOS, browser; about 2 MB; C99, no dependencies to install.
- **Files:** `.frd` (ASCII, binary), `.inp`, `.dat`, `.sta` / `.cvg`, cgx `.fbd`, `.stl`.
- **Results:** contours, deformed shape, animation, vectors, tensor glyphs, stress trajectories, Gauss points, probe, min / max labels.
- **Render view:** studio light, shadows, floor, ambient occlusion, material looks (steel, aluminium, concrete, ...), one-click rendered image.
- **Cutting:** clip plane with filled cut, crop box, mirror, cyclic symmetry, fly-through.
- **Deck on the model:** supports, loads, bolts, springs, couplings, contact and ties as 3D symbols.
- **Engineering tools:** ASME VIII-2 stress linearization, shell forces and concrete reinforcement, failure criteria, mesh quality, integrals, calculated fields, unit conversion, comparison of two runs.
- **Plots and selection:** history and path plots, box selection, measurements, labels, named sets.
- **Samples built in:** gears, turbine, flange, crash tube, bridge and more, generated with your parameters.
- **Export:** PNG, WebP (still and animated), MP4, GIF, CSV, VTK, model report (Markdown or PDF); everything scriptable from the command line.
- **VS Code and AI agents:** results open in a VS Code tab, and an MCP server lets AI agents read values, make pictures and export.

```sh
ccxview model.frd
ccxview model.frd --render 64 out.png
ccxview model.frd --calc "S1 - S3" --export mp4
```

## VS Code and AI agents

The VS Code extension opens `.frd` files in a tab (`.inp`, `.dat`, `.fbd` and `.stl` on request) and lists the models of your workspace in a CCX panel. It carries ccxview for Windows, Linux (x64) and macOS (Apple Silicon).

It also includes an MCP server, so an AI agent can look at your results: max and min values with node and position, values per set, pictures from any angle or section, mp4 / gif / csv / vtk exports, reports, and the open tab. Claude Code, Claude Desktop, Cursor, Windsurf, Gemini CLI and Codex are set up with the plug button in the CCX panel; GitHub Copilot in VS Code needs no setup.

```sh
code --install-extension ccxview.vsix
```

Details and the tool list: [vscode/README.md](vscode/README.md).

## More

- [Features in full](docs/features.md)
- [Command line, mouse and keys](docs/usage.md)
- [Deck keywords and symbols](docs/keywords.md)
- [Result fields](docs/results.md)
- [VS Code extension and MCP server](vscode/README.md)
- [Building and testing](docs/build.md)
- [Design notes](docs/spec.md)

## Licence

ccxview is source-available under the [PolyForm Small Business License 1.0.0](LICENSE) with an additional permission. It is free for small businesses (fewer than 100 people and under about USD 1 million revenue), for personal non-commercial use, and for the non-commercial work of educational, research, non-profit and government institutions. Other companies need a commercial licence: [pricing](https://ccxview.com/commercial/). The name "ccxview" and the logo are not licensed: a changed version must use a different name, and every copy must keep the `Required Notice:` lines of the LICENSE. Vendored libraries keep their own licences: [vendor/README.md](vendor/README.md). Contributions: [CONTRIBUTING.md](CONTRIBUTING.md).

## Support the project

If ccxview is useful to you and you use it for free, you can support its development with a [donation](https://buymeacoffee.com/basem.rajjoub). Companies that need a licence: see [pricing](https://ccxview.com/commercial/).
