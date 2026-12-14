# Load the QNX SDP environment and the target settings into the current PowerShell session.
# Usage (dot-source it):  . .\tools\env.ps1
# Optional: set $env:QNX_SDP_ROOT first if the SDP is not in %USERPROFILE%\qnx800.

# Note: this file is dot-sourced, so it must not change $ErrorActionPreference for the caller.
$sdpRoot = if ($env:QNX_SDP_ROOT) { $env:QNX_SDP_ROOT } else { Join-Path $env:USERPROFILE 'qnx800' }
$bat = Join-Path $sdpRoot 'qnxsdp-env.bat'
if (-not (Test-Path $bat)) {
    throw "QNX SDP not found: $bat (set `$env:QNX_SDP_ROOT to the SDP folder)"
}

# Run the batch file in cmd and capture the environment it leaves behind.
$lines = & cmd.exe /d /c "`"$bat`" >nul 2>&1 && set"
if ($LASTEXITCODE -ne 0) { throw "qnxsdp-env.bat failed (exit $LASTEXITCODE)" }

$import = @('QNX_HOST', 'QNX_TARGET', 'QNX_CONFIGURATION', 'QNX_CONFIGURATION_EXCLUSIVE', 'PATH', 'MAKEFLAGS')
foreach ($line in $lines) {
    $i = $line.IndexOf('=')
    if ($i -le 0) { continue }
    $name = $line.Substring(0, $i)
    if ($import -contains $name.ToUpperInvariant()) {
        Set-Item -Path "Env:$name" -Value $line.Substring($i + 1)
    }
}
if (-not $env:QNX_HOST -or -not $env:QNX_TARGET) { throw 'qnxsdp-env.bat did not set QNX_HOST/QNX_TARGET' }

# Target settings: tools\target.env (KEY=VALUE lines, # comments).
$targetEnv = Join-Path $PSScriptRoot 'target.env'
if (Test-Path $targetEnv) {
    foreach ($line in Get-Content $targetEnv) {
        $t = $line.Trim()
        if ($t -eq '' -or $t.StartsWith('#')) { continue }
        $i = $t.IndexOf('=')
        if ($i -le 0) { continue }
        Set-Item -Path ("Env:" + $t.Substring(0, $i).Trim()) -Value $t.Substring($i + 1).Trim()
    }
} else {
    Write-Warning "tools\target.env not found; copy tools\target.env.example and set LF_TARGET"
}

Write-Host "QNX_HOST   = $env:QNX_HOST"
Write-Host "QNX_TARGET = $env:QNX_TARGET"
Write-Host "LF_TARGET  = $env:LF_TARGET ($env:LF_USER)"
