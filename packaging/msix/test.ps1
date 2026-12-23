# test.ps1 -Msix FILE -- install the package and use it as a Store user would. For CI or
# a VM, in an administrator PowerShell, from a checkout of the repository. A copy of the
# package is signed with a throwaway certificate; certificate and package are removed
# at the end. Pictures and output stay in -Out.
param(
    [Parameter(Mandatory)][string]$Msix,
    [string]$Out = "$env:USERPROFILE\ccxview-msix-test"    # not under AppData, which Windows redirects
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$Msix = (Resolve-Path $Msix).Path
New-Item -ItemType Directory -Force $Out | Out-Null
Copy-Item "$root\samples\showcase\showcase.frd" $Out
$script:failed = @()

# what a hung run is waiting on: the processes, their windows and loaded GL
function Report {
    Get-CimInstance Win32_Process -Filter "Name='ccxview.exe'" | ForEach-Object {
        $p = Get-Process -Id $_.ProcessId -ErrorAction Ignore
        Write-Host "pid $($_.ProcessId) parent $($_.ParentProcessId) window '$($p.MainWindowTitle)'"
        Write-Host "  $($_.CommandLine)"
        $p.Modules | Where-Object ModuleName -match 'opengl32|gallium' | ForEach-Object { Write-Host "  $($_.FileName)" }
    }
    Screenshot "$Out\hang-$((Get-Date).Ticks).png"
}

function Screenshot($to) {                                 # not every machine has a screen
    try {
        Add-Type -AssemblyName System.Windows.Forms, System.Drawing
        $r = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
        $bmp = New-Object System.Drawing.Bitmap $r.Width, $r.Height
        [System.Drawing.Graphics]::FromImage($bmp).CopyFromScreen($r.Location, [System.Drawing.Point]::Empty, $r.Size)
        $bmp.Save($to)
    } catch { Write-Host "no screen capture: $_" }
}

function Check($name, [scriptblock]$body) {
    Write-Host "=== $name"
    try { & $body; Write-Host "PASS $name" }
    catch { Write-Host "FAIL ${name}: $_"; $script:failed += $name }
}

# ccxview by its alias, as a script would: output into files, the exit code returned
function Ccxview([string[]]$argv) {
    $p = Start-Process "$env:LOCALAPPDATA\Microsoft\WindowsApps\ccxview.exe" -ArgumentList $argv -PassThru -NoNewWindow `
        -WorkingDirectory $Out -RedirectStandardOutput "$Out\stdout.txt" -RedirectStandardError "$Out\stderr.txt"
    $null = $p.Handle                                      # or ExitCode stays empty
    $done = $p.WaitForExit(90000)
    if (-not $done) { Report; Get-Process ccxview -ErrorAction Ignore | Stop-Process -Force; Start-Sleep 2 }
    Get-Content "$Out\stdout.txt", "$Out\stderr.txt" | Write-Host
    if (-not $done) { throw 'no exit within 90 s' }
    return $p.ExitCode
}

$signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\signtool.exe" | Sort-Object FullName | Select-Object -Last 1
$cert = New-SelfSignedCertificate -Type CodeSigningCert -CertStoreLocation Cert:\CurrentUser\My `
    -Subject 'CN=D33480C3-69F8-4FC1-A16B-39CF86772B06'
try {
    Export-Certificate -Cert $cert -FilePath "$Out\test.cer" | Out-Null
    Import-Certificate -FilePath "$Out\test.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPeople | Out-Null
    Copy-Item $Msix "$Out\signed.msix" -Force
    & $signtool.FullName sign /fd SHA256 /sha1 $cert.Thumbprint "$Out\signed.msix"
    if ($LASTEXITCODE) { throw 'signtool failed' }
    Add-AppxPackage "$Out\signed.msix"
    $pkg = Get-AppxPackage BasemRajjoub.ccxview
    Write-Host "installed $($pkg.PackageFullName)"

    Check 'alias: --version' {
        $code = Ccxview '--version'
        $want = "ccxview $((Get-Content "$root\VERSION").Trim())"
        if ($code -ne 0 -or -not (Select-String -Path "$Out\stdout.txt" -SimpleMatch $want -Quiet)) { throw "exit $code, wanted '$want'" }
    }
    Check 'alias: --check' {
        $code = Ccxview '--check', 'showcase.frd'
        if ($code -ne 0 -and $code -ne 2) { throw "exit $code" }
    }
    Check 'alias: --shot, relative to the current folder' {
        Remove-Item "$Out\shot.png" -ErrorAction Ignore
        $code = Ccxview 'showcase.frd', '--shot', 'shot.png', '--frames', '30'
        if ($code -ne 0) { throw "exit $code" }
        if ((Get-Item "$Out\shot.png").Length -lt 5000) { throw 'picture too small' }
    }
    Check '.frd offered to ccxview' {
        $ids = (Get-Item 'Registry::HKEY_CURRENT_USER\Software\Classes\.frd\OpenWithProgids').Property
        if (-not ($ids -like 'AppX*')) { throw 'no AppX entry for .frd' }
    }
    Check 'MCP server through the alias' {
        $env:CCXVIEW_EXE = 'ccxview'
        Remove-Item "$Out\mcp.png" -ErrorAction Ignore
        node "$PSScriptRoot\mcp-test.js" "$Out\showcase.frd" "$Out\mcp.png"
        if ($LASTEXITCODE) { Report; Get-Process ccxview -ErrorAction Ignore | Stop-Process -Force; throw 'mcp-test.js failed' }
    }
    Check 'Start menu: a window that stays up' {
        Start-Process "shell:AppsFolder\$($pkg.PackageFamilyName)!ccxview"
        Start-Sleep 40
        $p = @(Get-Process ccxview -ErrorAction Ignore)
        if (-not $p) { throw 'not running' }
        Write-Host "software renderer loaded: $([bool]($p.Modules.ModuleName -eq 'libgallium_wgl.dll'))"
        Screenshot "$Out\screen.png"
    }
    # scripted runs write no settings: close the window above as a user does
    Check 'settings saved outside the install folder' {
        $p = @(Get-Process ccxview -ErrorAction Ignore | Where-Object MainWindowHandle -ne 0)
        if (-not $p) { throw 'no window to close' }
        $null = $p[0].CloseMainWindow()
        if (-not $p[0].WaitForExit(30000)) { Report; throw 'the window did not close' }
        $ini = @("$env:LOCALAPPDATA\Packages\$($pkg.PackageFamilyName)\LocalCache\Local\ccxview\ccxview.ini",
                 "$env:LOCALAPPDATA\ccxview\ccxview.ini") | Where-Object { Test-Path $_ }
        if (-not $ini) { throw 'no ccxview.ini' }
        Write-Host $ini
    }
}
finally {
    Get-Process ccxview -ErrorAction Ignore | Stop-Process -Force
    Get-AppxPackage BasemRajjoub.ccxview | Remove-AppxPackage
    Remove-Item "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)", "Cert:\CurrentUser\My\$($cert.Thumbprint)" -ErrorAction Ignore
}
if ($script:failed) { Write-Host "failed: $($script:failed -join '; ')"; exit 1 }
Write-Host 'all passed'
