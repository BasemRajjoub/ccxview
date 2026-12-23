# Microsoft Store package

ccxview as an MSIX package, kept on the `msstore` branch. Store ID `9PD00XQ4K4R5`.

| File | What |
|---|---|
| `AppxManifest.xml` | identity from Partner Center, full-trust x64 app, `ccxview.exe` alias, `.frd` association |
| `Assets/` | logos, drawn by `make_assets.py` from the icon of `scripts/make_icon.py` |
| `pack.sh` | `ccxview.exe` + Mesa -> `ccxview-<version>-x64.msix` (`makepri`, `makeappx`) |
| `test.ps1`, `mcp-test.js` | installs the package on Windows and uses it |
| `licenses/` | Mesa and LLVM, packed beside ccxview's own |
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
- Mesa's software renderer (llvmpipe) is in the package's `mesa\`, used when there is
  no OpenGL 4.1 driver. Version and hash are pinned in `pack.sh`.
- Self-update: ccxview has none; the Store updates the package.

## Automatic test

Every run of the workflow installs the package on the Windows runner (test-signed) and
checks: the alias (`--version`, `--check`, `--shot`), settings location, the `.frd`
entry, the MCP server, and a start from the Start menu. The runner has no GPU, so this
is the Mesa path. Output and pictures are in the `msix-test` artifact. The Windows App
Certification Kit runs after it and does not fail the run.

## A look by eye, in a Windows VM

Icons, double-click and the window itself. On this NixOS machine the VM exists
(`/etc/nixos/modules/system/windows-vm.nix`): `windows-start`, then
http://localhost:8006 or RDP on `localhost:3389`. Put the `.msix` into
`~/windows-share` and copy it to a folder inside Windows. Then:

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
4. Uninstall: `Get-AppxPackage BasemRajjoub.ccxview | Remove-AppxPackage`.

## Submit

1. [Partner Center](https://partner.microsoft.com/dashboard) -> Apps and games ->
   ccxview -> start a submission.
2. **Packages:** upload the `.msix` from the workflow (not the test-signed copy).
3. **Submission options:** justify `runFullTrust`, for example:
   "Desktop OpenGL viewer written in C (Win32). It opens the user's simulation files
   and is also run from the command line through its execution alias."
4. **Notes for certification:** "Without an OpenGL 4.1 driver it draws with the
   included Mesa renderer. Without a model, open a built-in sample from the start screen."
5. Fill in pricing, age rating, listing text and screenshots, and a privacy policy
   link if asked. Submit.

## References

- [Package requirements (version numbers)](https://learn.microsoft.com/en-us/windows/apps/publish/publish-your-app/msix/app-package-requirements)
- [How packaged desktop apps run](https://learn.microsoft.com/en-us/windows/msix/desktop/desktop-to-uwp-behind-the-scenes)
- [Execution alias](https://learn.microsoft.com/en-us/uwp/schemas/appxpackage/uapmanifestschema/element-uap5-appexecutionalias)
- [App icon sizes](https://learn.microsoft.com/en-us/windows/apps/design/style/iconography/app-icon-construction)
