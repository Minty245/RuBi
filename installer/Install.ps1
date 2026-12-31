<#
  RuBi - PC install (no administrator rights needed).

  Installs to %LOCALAPPDATA%\Programs\RuBi:
    driver\rubi   the SteamVR driver (registered with vrpathreg)
    app\          the RuBi app (Start menu shortcut): settings, status, headset install
    frame\        the headset part (Steam Link Pyrowave's Frame package), installed on the Frame from the app
  and adds an entry to Settings > Apps. Run with SteamVR closed. Undo: Uninstall.cmd or Settings > Apps.
  Off switch without uninstalling: colour Off in the app, or create %TEMP%\rubi_off (checked when SteamVR starts).
  Don't run it together with Steam Link Pyrowave: it stays inactive while Pyrowave's backend is loaded.

    -NoLaunch   don't open the app at the end
#>
param([switch]$NoLaunch)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$version = (Get-Content (Join-Path $here 'VERSION') -ErrorAction SilentlyContinue | Select-Object -First 1)
$dest = Join-Path $env:LOCALAPPDATA 'Programs\RuBi'

# From Steam Link Pyrowave's installer
function Find-VrPathReg {
    $steam = $null
    try { $steam = (Get-ItemProperty 'HKCU:\SOFTWARE\Valve\Steam' -Name SteamPath).SteamPath } catch {}
    if (-not $steam) { $steam = Join-Path ${Env:ProgramFiles(x86)} 'Steam' }
    $candidates = @((Join-Path $steam 'steamapps\common\SteamVR\bin\win64\vrpathreg.exe'))
    $lib = Join-Path $steam 'steamapps\libraryfolders.vdf'
    if (Test-Path $lib) {
        try {
            foreach ($m in (Select-String -Path $lib -Pattern '"path"\s+"([^"]+)"' -AllMatches).Matches) {
                $p = $m.Groups[1].Value -replace '\\\\', '\'
                try { $candidates += [System.IO.Path]::Combine($p, 'steamapps\common\SteamVR\bin\win64\vrpathreg.exe') } catch {}
            }
        } catch { Write-Warning "Could not read $lib ($($_.Exception.Message)); looking in the main Steam folder only." }
    }
    foreach ($c in $candidates) {
        try { if ([System.IO.File]::Exists($c)) { return $c } } catch {}
    }
    throw 'SteamVR not found (vrpathreg.exe). Install SteamVR from Steam first.'
}

Write-Host "RuBi $version - PC install" -ForegroundColor Cyan
foreach ($d in 'driver\rubi\bin\win64\driver_rubi.dll', 'app\RuBi\RuBi.exe') {
    if (-not (Test-Path (Join-Path $here $d))) {
        throw "$d is missing next to this script. Run Install.cmd from the extracted package (RuBi-PC-<version>.zip), not from the source folder."
    }
}
if (-not (Get-ChildItem (Join-Path $here 'frame') -Filter 'SteamLinkPyrowave-Frame-*.tar.gz' -ErrorAction SilentlyContinue)) {
    Write-Warning 'This package has no headset part (frame\): the app cannot install it on the Frame.'
}
foreach ($p in 'vrserver', 'vrmonitor', 'vrcompositor') {
    if (Get-Process $p -ErrorAction SilentlyContinue) { throw 'SteamVR is running. Close SteamVR, then run the installer again.' }
}
$vrpathreg = Find-VrPathReg

# The app may be open (its files would be locked)
Get-Process RuBi -ErrorAction SilentlyContinue | ForEach-Object {
    Write-Host 'Closing the RuBi app...'
    $_.CloseMainWindow() | Out-Null
    if (-not $_.WaitForExit(3000)) { $_ | Stop-Process -Force }
}

# Upgrading from Steam Link Full Colour (RuBi's old name, up to 0.4.0): take the old install out and keep its
# settings, headset record and SSH sign-in key
$old = Join-Path $env:LOCALAPPDATA 'Programs\SteamLinkFullColour'
if (Test-Path $old) {
    Write-Host 'Replacing Steam Link Full Colour (the old name of RuBi)...'
    Get-Process SteamLinkFullColour -ErrorAction SilentlyContinue | Stop-Process -Force
    & $vrpathreg removedriver (Join-Path $old 'driver\slfc') | Out-Null
    Remove-Item -Recurse -Force $old -ErrorAction SilentlyContinue
    Remove-Item -Force (Join-Path ([Environment]::GetFolderPath('Programs')) 'Steam Link Full Colour.lnk') -ErrorAction SilentlyContinue
    Remove-Item -Force -Recurse 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SteamLinkFullColour' -ErrorAction SilentlyContinue
}
$oldData = Join-Path $env:LOCALAPPDATA 'SteamLinkFullColour'
$newData = Join-Path $env:LOCALAPPDATA 'RuBi'
if ((Test-Path $oldData) -and -not (Test-Path $newData)) {
    Move-Item $oldData $newData
    Write-Host "Moved your settings to $newData"
}
if (Test-Path (Join-Path $env:TEMP 'slfc_off')) {
    Write-Warning "%TEMP%\slfc_off (the old name's off switch) exists: RuBi still honours it and stays inactive until you delete it."
}

New-Item -ItemType Directory -Force -Path $dest | Out-Null
foreach ($d in 'driver', 'app', 'frame') {
    $target = Join-Path $dest $d
    if (Test-Path $target) { Remove-Item -Recurse -Force $target }
    if (Test-Path (Join-Path $here $d)) { Copy-Item -Recurse -Force (Join-Path $here $d) $target }
}
foreach ($f in 'Uninstall.ps1', 'Uninstall.cmd', 'Install-Frame.ps1', 'Install-Frame.cmd', 'VERSION', 'README.txt',
               'settings.example.txt', 'LICENSE.txt', 'THIRD_PARTY_NOTICES.txt', 'OPENVR_LICENSE.txt') {
    $src = Join-Path $here $f
    if (Test-Path $src) { Copy-Item -Force $src $dest }
}
Set-Content -Encoding UTF8 -Path (Join-Path $dest 'vrpathreg.path') -Value $vrpathreg

$driverDir = Join-Path $dest 'driver\rubi'
& $vrpathreg adddriver $driverDir
if ($LASTEXITCODE -ne 0) { Write-Warning "vrpathreg adddriver returned $LASTEXITCODE" }
$vrpaths = Join-Path $env:LOCALAPPDATA 'openvr\openvrpaths.vrpath'
$listed = $false
try { $listed = [bool](@((Get-Content -Raw $vrpaths | ConvertFrom-Json).external_drivers) | Where-Object { $_ -and $_.TrimEnd('\') -ieq $driverDir }) } catch {}
if (-not $listed) { throw "SteamVR's driver list ($vrpaths) does not contain $driverDir after vrpathreg." }
Write-Host "Registered the SteamVR driver: $driverDir"

if (Test-Path (Join-Path $env:TEMP 'rubi_off')) { Write-Warning "%TEMP%\rubi_off exists: the driver stays inactive until you delete it." }
if (-not (Test-Path (Join-Path $env:TEMP 'slp_driver_disabled')) -and
    (Test-Path (Join-Path $env:LOCALAPPDATA 'Programs\SteamLinkPyrowave\driver\slp'))) {
    Write-Warning 'Steam Link Pyrowave is installed and enabled: this driver stays inactive while Pyrowave runs. To test, create %TEMP%\slp_driver_disabled (turns Pyrowave off; delete it to turn Pyrowave back on).'
}
# Start menu shortcut
$exe = Join-Path $dest 'app\RuBi\RuBi.exe'
$menu = Join-Path ([Environment]::GetFolderPath('Programs')) 'RuBi.lnk'
$sh = New-Object -ComObject WScript.Shell
$lnk = $sh.CreateShortcut($menu)
$lnk.TargetPath = $exe
$lnk.WorkingDirectory = Split-Path $exe
$lnk.Description = 'RuBi settings and headset install'
$lnk.Save()

# Settings > Apps entry
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\RuBi'
New-Item -Force -Path $key | Out-Null
$un = Join-Path $dest 'Uninstall.ps1'
Set-ItemProperty -Path $key -Name DisplayName -Value 'RuBi'
Set-ItemProperty -Path $key -Name DisplayVersion -Value $version
Set-ItemProperty -Path $key -Name Publisher -Value 'RuBi'
Set-ItemProperty -Path $key -Name InstallLocation -Value $dest
Set-ItemProperty -Path $key -Name DisplayIcon -Value $exe
Set-ItemProperty -Path $key -Name UninstallString -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$un`" -Pause"
Set-ItemProperty -Path $key -Name NoModify -Value 1 -Type DWord
Set-ItemProperty -Path $key -Name NoRepair -Value 1 -Type DWord

Write-Host ''
Write-Host 'PC part installed.' -ForegroundColor Green
Write-Host 'Next: in the RuBi app (Start menu), open Headset and install the headset part on the Frame.'
Write-Host "Log: $env:LOCALAPPDATA\RuBi\logs\rubi.log"
Write-Host ''
Write-Host 'Note: RuBi hooks into Steam Link on this PC and the SteamVR compositor on the Frame, so a Steam, SteamVR or' -ForegroundColor Yellow
Write-Host 'SteamOS update can break full colour until RuBi is updated. If it does, set Colour to Off in the app.' -ForegroundColor Yellow
if (-not $NoLaunch) { Start-Process $exe -ArgumentList '--show', 'headset' }
