# Load the QNX SDP 8.0 environment into the current PowerShell window.
#   . .\sdp-env.ps1                          (SDP in %USERPROFILE%\qnx800)
#   . .\sdp-env.ps1 -Sdp D:\qnx\qnx800       (somewhere else)
# PowerShell cannot keep the variables a .bat file sets, so this runs qnxsdp-env.bat in cmd.exe and copies them.
param([string]$Sdp = $(if ($env:QNX_SDP_ROOT) { $env:QNX_SDP_ROOT } else { Join-Path $env:USERPROFILE 'qnx800' }))

$bat = Join-Path $Sdp 'qnxsdp-env.bat'
if (-not (Test-Path $bat)) { throw "QNX SDP not found: $bat (pass -Sdp <your SDP folder>)" }
$lines = & cmd.exe /d /c "`"$bat`" >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { throw "qnxsdp-env.bat failed (exit $LASTEXITCODE)" }
foreach ($line in $lines) {
    $i = $line.IndexOf('=')
    if ($i -le 0) { continue }
    $name = $line.Substring(0, $i)
    if (@('QNX_HOST', 'QNX_TARGET', 'QNX_CONFIGURATION', 'QNX_CONFIGURATION_EXCLUSIVE', 'PATH', 'MAKEFLAGS') -contains $name.ToUpperInvariant()) {
        Set-Item -Path "Env:$name" -Value $line.Substring($i + 1)
    }
}
if (-not $env:QNX_HOST -or -not $env:QNX_TARGET) { throw 'qnxsdp-env.bat did not set QNX_HOST and QNX_TARGET' }
Write-Host "QNX_HOST   = $env:QNX_HOST"
Write-Host "QNX_TARGET = $env:QNX_TARGET"
