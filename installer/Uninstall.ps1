<#
  RuBi - uninstall. Run with SteamVR closed.
  First offers to remove the headset part from the Frame over SSH, then removes the SteamVR driver registration, the
  installed files, the Start menu shortcut and the Settings > Apps entry on this PC.
  Settings and logs in %LOCALAPPDATA%\RuBi are kept.

    -Pause      keep the window open at the end (Settings > Apps starts it this way)
    -KeepFrame  leave the headset part on the Frame without asking
#>
param([switch]$Pause, [switch]$KeepFrame)
$ErrorActionPreference = 'Stop'
$dest = Join-Path $env:LOCALAPPDATA 'Programs\RuBi'
$data = Join-Path $env:LOCALAPPDATA 'RuBi'

function Finish($code) {
    if ($Pause) { Write-Host ''; Read-Host 'Press Enter to close this window' | Out-Null }
    exit $code
}
function Assert-SteamVRClosed {
    foreach ($p in 'vrserver', 'vrmonitor', 'vrcompositor') {
        if (Get-Process $p -ErrorAction SilentlyContinue) { throw 'SteamVR is running. Close SteamVR, then run the uninstaller again.' }
    }
}
# What the last headset install or removal from this PC wrote
function Read-Headset {
    $s = @{}
    $f = Join-Path $data 'headset.txt'
    if (Test-Path $f) { foreach ($l in Get-Content $f) { if ($l -match '^([a-z_]+)=(.*)$') { $s[$Matches[1]] = $Matches[2] } } }
    return $s
}

# Sets $headset: 'removed', 'kept', 'cancel' or 'none' (never installed from this PC, or already removed). Not a return
# value: capturing the output would also hold back ssh's own prompts.
$script:headset = 'none'
function Remove-HeadsetPart {
    $s = Read-Headset
    if (-not $s['version'] -or $s['removed'] -eq '1') { return }
    $script:headset = 'kept'
    $ps1 = Join-Path $PSScriptRoot 'Install-Frame.ps1'
    if ($KeepFrame -or -not (Test-Path $ps1)) { return }
    Write-Host ''
    Write-Host 'RuBi also has a part on your Steam Frame. It can be removed now over SSH, along with this PC''s sign-in key.'
    if (Test-Path (Join-Path $env:LOCALAPPDATA 'Programs\SteamLinkPyrowave\driver\slp')) {
        Write-Host 'Steam Link Pyrowave is installed on this PC and uses the same headset part: removing it stops Pyrowave too.' -ForegroundColor Yellow
        $yes = "$(Read-Host 'Remove it from the Frame? [y/N]')".Trim() -match '^[yY]'
    } else {
        Write-Host 'Turn the Frame on first and keep it awake.'
        $yes = "$(Read-Host 'Remove it from the Frame? [Y/n]')".Trim() -notmatch '^[nN]'
    }
    if (-not $yes) { return }
    $ask = @{ Uninstall = $true; Yes = $true }
    $first = $ask.Clone()
    if ($s['frame']) { $first['Frame'] = $s['frame'] }     # the next tries ask for the address: it may have changed
    $try = $first
    while ($true) {
        Write-Host ''
        & $ps1 @try
        if ($LASTEXITCODE -eq 0) { $script:headset = 'removed'; return }
        $try = $ask
        Write-Host ''
        $a = "$(Read-Host 'Enter = try again, P = remove RuBi from this PC only, C = cancel')".Trim()
        if ($a -match '^[pP]') { return }
        if ($a -match '^[cC]') { $script:headset = 'cancel'; return }
    }
}

try {
    Write-Host 'RuBi - uninstall' -ForegroundColor Cyan
    Assert-SteamVRClosed
    # The headset part first: it needs the scripts and the sign-in key that are still here
    Remove-HeadsetPart
    if ($script:headset -eq 'cancel') { Write-Host 'Cancelled: RuBi is still installed on this PC.'; Finish 1 }
    Write-Host ''
    Assert-SteamVRClosed

    Get-Process RuBi -ErrorAction SilentlyContinue | Stop-Process -Force
    $driverDir = Join-Path $dest 'driver\rubi'
    $vrpathreg = $null
    $saved = Join-Path $dest 'vrpathreg.path'
    if (Test-Path $saved) { $vrpathreg = (Get-Content $saved | Select-Object -First 1).Trim() }
    if ($vrpathreg -and (Test-Path $vrpathreg)) {
        & $vrpathreg removedriver $driverDir
        Write-Host "Unregistered $driverDir"
    } else {
        Write-Warning "vrpathreg not found: remove $driverDir from %LOCALAPPDATA%\openvr\openvrpaths.vrpath (external_drivers) by hand."
    }
    Remove-Item -Force (Join-Path ([Environment]::GetFolderPath('Programs')) 'RuBi.lnk') -ErrorAction SilentlyContinue
    Remove-Item -Force -Recurse 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\RuBi' -ErrorAction SilentlyContinue
    if (Test-Path $dest) {
        # The script itself lives in $dest: remove everything else, then the folder once PowerShell has moved on
        Get-ChildItem $dest | Where-Object { $_.Name -ne 'Uninstall.ps1' } | Remove-Item -Recurse -Force
        Start-Process -WindowStyle Hidden -WorkingDirectory $env:TEMP cmd.exe -ArgumentList "/c timeout /t 2 >nul & rmdir /s /q `"$dest`""
    }
    Write-Host 'RuBi is uninstalled from this PC (settings and logs in %LOCALAPPDATA%\RuBi are kept).' -ForegroundColor Green
    if ($script:headset -eq 'removed') { Write-Host 'The headset part is removed from the Frame too.' -ForegroundColor Green }
    elseif ($script:headset -eq 'kept') {
        Write-Host 'The headset part is still on the Frame (it does nothing to normal streams). To remove it later, run this'
        Write-Host 'on the Frame in Desktop Mode: ~/.local/lib/slp/uninstall.sh'
    } elseif ((Read-Headset)['removed'] -ne '1') {
        Write-Host 'If you put the headset part on the Frame by hand, run this there in Desktop Mode to remove it:'
        Write-Host '~/.local/lib/slp/uninstall.sh'
    }
    Finish 0
} catch {
    Write-Host ''
    Write-Host $_.Exception.Message -ForegroundColor Red
    Finish 1
}
