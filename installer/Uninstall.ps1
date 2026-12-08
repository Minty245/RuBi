<#
  Steam Link Full Colour - PC uninstall. Run with SteamVR closed.
  Removes the SteamVR driver registration, the installed files, the Start menu shortcut and the Settings > Apps entry.
  Settings and logs in %LOCALAPPDATA%\SteamLinkFullColour are kept. The headset part stays on the Frame: remove it
  first from the app (Headset > Remove from the Frame) if you want it gone too.
#>
$ErrorActionPreference = 'Stop'
$dest = Join-Path $env:LOCALAPPDATA 'Programs\SteamLinkFullColour'
Get-Process SteamLinkFullColour -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($p in 'vrserver', 'vrmonitor', 'vrcompositor') {
    if (Get-Process $p -ErrorAction SilentlyContinue) { throw 'SteamVR is running. Close SteamVR, then run the uninstaller again.' }
}
$driverDir = Join-Path $dest 'driver\slfc'
$vrpathreg = $null
$saved = Join-Path $dest 'vrpathreg.path'
if (Test-Path $saved) { $vrpathreg = (Get-Content $saved | Select-Object -First 1).Trim() }
if ($vrpathreg -and (Test-Path $vrpathreg)) {
    & $vrpathreg removedriver $driverDir
    Write-Host "Unregistered $driverDir"
} else {
    Write-Warning "vrpathreg not found: remove $driverDir from %LOCALAPPDATA%\openvr\openvrpaths.vrpath (external_drivers) by hand."
}
Remove-Item -Force (Join-Path ([Environment]::GetFolderPath('Programs')) 'Steam Link Full Colour.lnk') -ErrorAction SilentlyContinue
Remove-Item -Force -Recurse 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SteamLinkFullColour' -ErrorAction SilentlyContinue
# The script itself lives in $dest: remove everything else, then the folder once PowerShell has exited
Get-ChildItem $dest | Where-Object { $_.Name -ne 'Uninstall.ps1' } | Remove-Item -Recurse -Force
Start-Process -WindowStyle Hidden cmd.exe -ArgumentList "/c timeout /t 2 >nul & rmdir /s /q `"$dest`""
Write-Host 'Uninstalled (settings and logs in %LOCALAPPDATA%\SteamLinkFullColour are kept).' -ForegroundColor Green
Write-Host 'The headset part is still on the Frame (it does nothing to normal streams). To remove it there:'
Write-Host '~/.local/lib/slp/uninstall.sh in Desktop Mode (only if you do not also use Steam Link Pyrowave).'
