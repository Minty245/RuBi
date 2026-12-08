<#
  Steam Link Full Colour - install the headset part on the Steam Frame over SSH.

  The headset part is Steam Link Pyrowave's Frame package (same author), shipped in frame\ next to this script and
  installed with full colour on. It rebuilds the packed full colour picture on the Frame. It needs SSH on the Frame
  once (Desktop Mode, Konsole: "passwd" to set a password, then "sudo systemctl enable --now sshd") and the Windows
  OpenSSH client (built into Windows 10/11). You type the Frame password yourself when ssh asks; it is never stored.

    Install-Frame.cmd                      asks for the Frame's address, then installs or updates
    .\Install-Frame.ps1 -Frame <address>   e.g. -Frame steamframe.local or the IP address from the Frame's Wi-Fi settings
    .\Install-Frame.ps1 -Uninstall         removes it from the Frame again
    -Reboot / -NoReboot   reboot the Frame afterwards / don't (default: the Frame asks)
    -Package <file>       install this Frame package instead of the one in frame\
#>
param(
    [string]$Frame = '',
    [string]$User = 'steamos',
    [switch]$Uninstall,
    [switch]$Reboot,
    [switch]$NoReboot,
    [string]$Package = '',
    [switch]$FromApp    # started from the app: keep the window open at the end
)
$ErrorActionPreference = 'Stop'
$data = Join-Path $env:LOCALAPPDATA 'SteamLinkFullColour'
$state = Join-Path $data 'headset.txt'

function Read-State {
    $s = @{}
    if (Test-Path $state) {
        foreach ($l in Get-Content $state) { if ($l -match '^([a-z_]+)=(.*)$') { $s[$Matches[1]] = $Matches[2] } }
    }
    return $s
}
function Save-State($s) {
    New-Item -ItemType Directory -Force -Path $data | Out-Null
    Set-Content -Encoding ASCII -Path $state -Value (($s.GetEnumerator() | Sort-Object Name | ForEach-Object { "$($_.Name)=$($_.Value)" }))
}
function Finish($code) {
    if ($FromApp) { Write-Host ''; Read-Host 'Press Enter to close this window' | Out-Null }
    exit $code
}

try {
    $title = if ($Uninstall) { 'remove the headset part' } else { 'install the headset part' }
    Write-Host "Steam Link Full Colour - $title" -ForegroundColor Cyan
    $ssh = Get-Command ssh.exe -ErrorAction SilentlyContinue
    $scp = Get-Command scp.exe -ErrorAction SilentlyContinue
    if (-not $ssh -or -not $scp) { throw 'The Windows OpenSSH client is missing: Settings > System > Optional features > add "OpenSSH Client".' }

    $s = Read-State
    if (-not $Frame) {
        $last = $s['frame']
        $prompt = if ($last) { "Steam Frame address [$last]" } else { 'Steam Frame address (its name, e.g. steamframe.local, or its IP address)' }
        $Frame = "$(Read-Host $prompt)".Trim()
        if (-not $Frame) { $Frame = $last }
        if (-not $Frame) { throw 'No address given.' }
    }
    $target = "$User@$Frame"
    $rb = if ($Reboot) { ' --reboot' } elseif ($NoReboot) { ' --no-reboot' } else { '' }

    if ($Uninstall) {
        Write-Host ''
        Write-Host 'This removes the headset part (~/.local/lib/slp and its Vulkan layer file) from the Frame.'
        Write-Host 'Steam Link Pyrowave uses the same headset part: if you also use Pyrowave, it stops working too.'
        if ("$(Read-Host 'Remove it? [y/N]')".Trim() -notmatch '^[yY]') { Write-Host 'Nothing changed.'; Finish 0 }
        Write-Host "Connecting to $target (ssh asks for the Frame password)..."
        & ssh.exe -t $target "bash ~/.local/lib/slp/uninstall.sh$rb"
        # a reboot ends the SSH session, so ssh may report the dropped connection (255)
        if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 255) { throw "Removing failed (ssh exit code $LASTEXITCODE; see the messages above)." }
        $s['frame'] = $Frame; $s['version'] = ''; $s['removed'] = '1'; $s['when'] = (Get-Date -Format 'yyyy-MM-dd HH:mm')
        Save-State $s
        Write-Host 'Headset part removed.' -ForegroundColor Green
        Finish 0
    }

    $from = if ($Package) { $Package } else { Join-Path $PSScriptRoot 'frame' }
    if (Test-Path -LiteralPath $from -PathType Leaf) { $pkg = Get-Item -LiteralPath $from }
    else {
        $pkg = Get-ChildItem -LiteralPath $from -Filter 'SteamLinkPyrowave-Frame-*.tar.gz' -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending | Select-Object -First 1
    }
    if (-not $pkg) { throw "The headset package is missing ($from\SteamLinkPyrowave-Frame-*.tar.gz). Reinstall Steam Link Full Colour." }
    $version = $pkg.Name -replace '^SteamLinkPyrowave-Frame-', '' -replace '\.tar\.gz$', ''
    $dir = $pkg.Name -replace '\.tar\.gz$', ''

    Write-Host ''
    Write-Host "Headset package $version. What it changes on the Frame:"
    Write-Host '  - adds ~/.local/lib/slp (the decoder layer and its tools) and one Vulkan layer file in'
    Write-Host '    ~/.local/share/vulkan/implicit_layer.d, both in your home folder'
    Write-Host '  - with full colour on, Steam Link and the SteamVR compositor load that layer: it rebuilds the packed'
    Write-Host '    full colour picture after decoding; normal streams pass straight through'
    Write-Host '  - nothing in SteamOS, SteamVR or the system is changed; Remove (or ~/.local/lib/slp/uninstall.sh) undoes it'
    Write-Host ''
    Write-Host "Copying to $target (ssh asks for the Frame password)..."
    & scp.exe $pkg.FullName "${target}:/tmp/$($pkg.Name)"
    if ($LASTEXITCODE -ne 0) { throw 'Copy failed. Is SSH turned on on the Frame, and is the address right? (see the steps on the Headset page)' }
    $cmd = "set -e; cd /tmp && rm -rf '$dir' && tar -xzf '$($pkg.Name)' && bash '$dir/install.sh' --full-colour$rb; rm -rf '/tmp/$dir' '/tmp/$($pkg.Name)'"
    Write-Host 'Installing on the Frame (ssh asks for the password again)...'
    & ssh.exe -t $target $cmd
    if ($LASTEXITCODE -ne 0 -and -not ($LASTEXITCODE -eq 255 -and -not $NoReboot)) {
        throw "Install on the Frame failed (ssh exit code $LASTEXITCODE; see the messages above)."
    }
    $s['frame'] = $Frame; $s['version'] = $version; $s['removed'] = '0'; $s['when'] = (Get-Date -Format 'yyyy-MM-dd HH:mm')
    Save-State $s
    Write-Host ''
    Write-Host 'Headset part installed with full colour on.' -ForegroundColor Green
    Write-Host 'After the Frame has rebooted, start SteamVR and connect with Steam Link as usual.'
    Finish 0
} catch {
    Write-Host ''
    Write-Host $_.Exception.Message -ForegroundColor Red
    Finish 1
}
