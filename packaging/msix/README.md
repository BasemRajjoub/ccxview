# Microsoft Store package

ccxview as an MSIX package, kept on the `msstore` branch. Store ID `9PD00XQ4K4R5`.

| File | What |
|---|---|
| `AppxManifest.xml` | identity from Partner Center, full-trust x64 app, `ccxview.exe` alias, `.frd` association |
| `Assets/` | logos, drawn by `make_assets.py` from the icon of `scripts/make_icon.py` |
| `pack.sh` | `ccxview.exe` -> `ccxview-<version>-x64.msix` (`makepri`, `makeappx`) |
| `.github/workflows/msix.yml` | builds the exe as releases do, packs it on Windows |

The Store refuses a version that starts with 0, so the package version is
(major+1).minor.patch.0 of `VERSION`: ccxview 0.2.11 is package 1.2.11.0. Every
submission needs a higher version than the last.

## Build

After a release, bring the branch up to date and push it:

```sh
git switch msstore
git merge master
git push
gh run watch
gh run download -n msix          # the .msix
```

The `.msix` is a run artifact (kept 30 days), never a release file. It is unsigned:
the Store signs it. "Run workflow" in the Actions tab appears only once `msix.yml` is
on the default branch; until then a push to `msstore` is the manual trigger.

## Differences from the download

One exe; it asks Windows at run time whether it is the Store install.

- Settings: `%LOCALAPPDATA%\ccxview\ccxview.ini` (Windows keeps it in the package's
  private storage and removes it on uninstall). The install folder is read-only.
- Started in `System32` (Start menu, double-click), it moves to the user's folder, so
  exports of the built-in samples can be written.
- No software-renderer fallback: a `mesa\` folder cannot be added.
- Self-update: ccxview has none; the Store updates the package.

## Test in a Windows VM

The VM needs OpenGL 4.1: VMware or VirtualBox with 3D acceleration on. A VM without
a GPU only shows "No OpenGL 4.1 capable graphics driver".

1. Settings -> System -> For developers -> **Developer Mode** on.
2. Unzip the `.msix` (it is a zip) into an empty folder, then in PowerShell there:

   ```powershell
   Add-AppxPackage -Register .\AppxManifest.xml
   ```

   This installs without a signature. The folder must stay while installed, and it
   is not read-only as a Store install is. For that, sign a copy with a test
   certificate (in an administrator PowerShell, `signtool.exe` from the Windows SDK):

   ```powershell
   $c = New-SelfSignedCertificate -Type CodeSigningCert -CertStoreLocation Cert:\CurrentUser\My `
        -Subject "CN=D33480C3-69F8-4FC1-A16B-39CF86772B06"
   signtool sign /fd SHA256 /sha1 $c.Thumbprint ccxview-1.2.11.0-x64.msix
   Export-Certificate -Cert $c -FilePath test.cer
   Import-Certificate -FilePath test.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople
   Add-AppxPackage .\ccxview-1.2.11.0-x64.msix
   ```

3. Check:
   - [ ] Start menu and taskbar icons sharp, no plate around them.
   - [ ] Change a setting, restart: kept.
   - [ ] Double-click a `.frd` (choose ccxview): it opens.
   - [ ] Open a built-in sample, export a picture: written under your user folder.
   - [ ] In a terminal, in the folder of a model: `ccxview --version`,
         `ccxview --check model.frd`, `ccxview model.frd --shot out.png --frames 60`
         (`out.png` appears in that folder).
   - [ ] `ccxview --help > help.txt` fills the file.
   - [ ] MCP: set `CCXVIEW_EXE=ccxview` for the MCP server and ask the agent for a
         picture and an export. `vscode/mcp.js` has ccxview write into `%TEMP%`, inside
         AppData, which Windows may redirect for packaged apps. If the agent finds no
         picture, that is the reason.
4. Run the **Windows App Certification Kit** (in the Windows SDK) on the installed app.
5. Uninstall: `Get-AppxPackage BasemRajjoub.ccxview | Remove-AppxPackage`.

## Submit

1. [Partner Center](https://partner.microsoft.com/dashboard) -> Apps and games ->
   ccxview -> start a submission.
2. **Packages:** upload the `.msix` from the workflow (not the test-signed copy).
3. **Submission options:** justify `runFullTrust`, for example:
   "Desktop OpenGL viewer written in C (Win32). It opens the user's simulation files
   and is also run from the command line through its execution alias."
4. **Notes for certification:** "Needs a graphics driver with OpenGL 4.1. Without a
   model, open a built-in sample from the start screen."
5. Fill in pricing, age rating, listing text and screenshots, and a privacy policy
   link if asked. Submit.

## References

- [Package requirements (version numbers)](https://learn.microsoft.com/en-us/windows/apps/publish/publish-your-app/msix/app-package-requirements)
- [How packaged desktop apps run](https://learn.microsoft.com/en-us/windows/msix/desktop/desktop-to-uwp-behind-the-scenes)
- [Execution alias](https://learn.microsoft.com/en-us/uwp/schemas/appxpackage/uapmanifestschema/element-uap5-appexecutionalias)
- [App icon sizes](https://learn.microsoft.com/en-us/windows/apps/design/style/iconography/app-icon-construction)
