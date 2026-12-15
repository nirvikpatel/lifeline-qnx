<#
.SYNOPSIS
  Runs every step of the codelab on a Windows PC with the QNX SDP 8.0, against a running QNX 8.0 x86_64 VM,
  and records all output in work\run_all.log.

.DESCRIPTION
  The same commands as the codelab, in the same order:
    PC:   Python tools -> get the model -> make the face crop -> TFLite to ONNX -> ONNX to ncnn -> fix -> check
    SDP:  clone ncnn -> build it for QNX -> build face_landmarks
    VM:   copy the files -> run -> copy the result back -> compare with the PC -> speed experiments
  Run it from the codelab folder. The folder path must not contain spaces (qcc cannot build there).
  The VM must accept ssh logins as root with your key (no password prompt).

.EXAMPLE
  .\run_all.ps1 -Target 192.168.56.101
.EXAMPLE
  .\run_all.ps1 -Target 192.168.56.101 -Python 'py -3.12' -SshOpts ''
#>
param(
    [Parameter(Mandatory = $true)][string]$Target,
    [string]$User = 'root',
    # Windows' OpenSSH client and the QNX ssh server can disagree on the default cipher ("Corrupted MAC on input").
    [string]$SshOpts = '-o Ciphers=aes128-ctr -o MACs=hmac-sha2-256',
    [string]$Sdp = $(if ($env:QNX_SDP_ROOT) { $env:QNX_SDP_ROOT } else { Join-Path $env:USERPROFILE 'qnx800' }),
    [string]$Python = '',
    [string]$RemoteDir = '/tmp/face-landmarks',
    [int]$Jobs = [Environment]::ProcessorCount
)

$ErrorActionPreference = 'Continue'   # native tools write progress to stderr; we check exit codes instead
$here = $PSScriptRoot
Set-Location $here
$work = Join-Path $here 'work'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$log = Join-Path $work 'run_all.log'
Set-Content -Path $log -Value '' -Encoding utf8
$failed = @()

function Write-Log([string]$text) {
    Write-Host $text
    Add-Content -Path $log -Value $text -Encoding utf8
}

function Step([string]$title) {
    Write-Log ''
    Write-Log ('=' * 100)
    Write-Log ("[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss'), $title)
    Write-Log ('=' * 100)
}

# Run a native command, log every line of stdout and stderr, and remember a non-zero exit code.
function Run([string]$exe, [string[]]$arguments) {
    Write-Log ("> $exe " + ($arguments -join ' '))
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # Windows PowerShell 5.1 turns an empty stderr line into the text of an empty RemoteException; log it as empty.
    & $exe @arguments 2>&1 | ForEach-Object {
        $line = "$_"
        if ($line -eq 'System.Management.Automation.RemoteException') { $line = '' }
        Write-Log $line
    }
    $code = $LASTEXITCODE
    Write-Log ("  (exit {0}, {1:N1} s)" -f $code, $sw.Elapsed.TotalSeconds)
    if ($code -ne 0) { $script:failed += "$exe $($arguments -join ' ')" }
    return $code
}

$sshArgs = @('-o', 'BatchMode=yes', '-o', 'ConnectTimeout=10', '-o', 'ServerAliveInterval=5', '-o', 'ServerAliveCountMax=3')
if ($SshOpts) { $sshArgs += ($SshOpts -split '\s+' | Where-Object { $_ }) }
$dest = "$User@$Target"

Step 'Environment'
Write-Log "date:        $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz')"
Write-Log "folder:      $here"
Write-Log "windows:     $([Environment]::OSVersion.VersionString)"
Write-Log "powershell:  $($PSVersionTable.PSVersion)"
Write-Log "cpu:         $((Get-CimInstance Win32_Processor | Select-Object -First 1).Name) ($([Environment]::ProcessorCount) logical)"
Write-Log "target:      $dest  remote folder $RemoteDir"
if ($here -match '\s') { Write-Log "STOP: the folder path contains a space. qcc cannot build there; move the folder."; exit 1 }

Step 'Step 2: load the QNX SDP environment (sdp-env.ps1)'
try { . (Join-Path $here 'sdp-env.ps1') -Sdp $Sdp } catch { Write-Log "STOP: $_"; exit 1 }
Write-Log "QNX_HOST   = $env:QNX_HOST"
Write-Log "QNX_TARGET = $env:QNX_TARGET"
if (-not $env:QNX_HOST) { Write-Log 'STOP: qnxsdp-env.bat did not set QNX_HOST'; exit 1 }
Run 'qcc' @('-V') | Out-Null   # lists the compiler targets; exit code 1 is normal for -V without a file
$script:failed = @()

Step 'Step 2: Python tools (venv + pip install -r requirements.txt)'
$venvPy = Join-Path $here '.venv\Scripts\python.exe'
if (-not (Test-Path $venvPy)) {
    # Ask each candidate for its path and version. stdin is closed and each try has 30 s, so a launcher that
    # asks a question (for example "install Python 3.12 now?") cannot make the script wait forever.
    function Find-Python([string]$cmd) {
        $parts = @($cmd -split '\s+' | Where-Object { $_ })
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $parts[0]
        $code = 'import sys; v = sys.version_info; print(sys.executable, str(v[0]) + chr(46) + str(v[1]))'
        $psi.Arguments = ((@($parts | Select-Object -Skip 1) + @('-c', ('"' + $code + '"'))) -join ' ')
        $psi.UseShellExecute = $false
        $psi.RedirectStandardInput = $true
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        try { $p = [System.Diagnostics.Process]::Start($psi) } catch { return @($null, 'not found') }
        $p.StandardInput.Close()
        $outTask = $p.StandardOutput.ReadToEndAsync()
        $errTask = $p.StandardError.ReadToEndAsync()
        if (-not $p.WaitForExit(30000)) { try { $p.Kill() } catch {}; return @($null, 'no answer within 30 s (it may be asking a question)') }
        $out = "$($outTask.Result)".Trim()
        if ($p.ExitCode -ne 0 -or -not $out) {
            $err = ("$($errTask.Result)".Trim() -split "`n" | Select-Object -First 1)
            return @($null, "exit $($p.ExitCode) $err")
        }
        $i = $out.LastIndexOf(' ')
        $exe = $out.Substring(0, $i); $ver = $out.Substring($i + 1)
        if (@('3.11', '3.12', '3.13') -notcontains $ver) { return @($null, "Python $ver at $exe (need 3.11, 3.12 or 3.13)") }
        return @($exe, "Python $ver at $exe")
    }
    $candidates = if ($Python) { @($Python) } else { @('py -3.12', 'py -3.11', 'py -3.13', 'python', 'python3') }
    $basePy = $null
    foreach ($c in $candidates) {
        $found, $why = Find-Python $c
        Write-Log "  $c -> $why"
        if ($found) { $basePy = $found; break }
    }
    if (-not $basePy) {
        Write-Log 'STOP: no Python 3.11, 3.12 or 3.13 found. Install Python 3.12 from https://www.python.org/downloads/windows/'
        Write-Log '      or pass the full path:  -Python C:\path\to\python.exe'
        exit 1
    }
    Run $basePy @('-m', 'venv', (Join-Path $here '.venv')) | Out-Null
}
$env:PATH = (Join-Path $here '.venv\Scripts') + ';' + $env:PATH   # the venv's python, cmake and ninja first
Run $venvPy @('-m', 'pip', 'install', '--quiet', '--upgrade', 'pip') | Out-Null
Run $venvPy @('-m', 'pip', 'install', '--quiet', '--disable-pip-version-check', '-r', 'requirements.txt') | Out-Null
Run $venvPy @('-m', 'pip', 'list', '--disable-pip-version-check') | Out-Null
Run $venvPy @('--version') | Out-Null
Run 'cmake' @('--version') | Out-Null
Run 'ninja' @('--version') | Out-Null
Run 'git' @('--version') | Out-Null
Run 'ssh' @('-V') | Out-Null

Step 'Step 3: get the model, the test photo and pnnx'
Run $venvPy @('get_files.py') | Out-Null
Run $venvPy @('make_input.py') | Out-Null

Step 'Step 4: TFLite -> ONNX'
Run $venvPy @('convert.py', 'onnx') | Out-Null

Step 'Step 5: ONNX -> ncnn, fix the Pad layers, check'
Run $venvPy @('convert.py', 'ncnn') | Out-Null
Run $venvPy @('convert.py', 'fix') | Out-Null
Run $venvPy @('convert.py', 'check') | Out-Null

Step 'Step 6: build ncnn for QNX'
if (-not (Test-Path (Join-Path $work 'ncnn\CMakeLists.txt'))) {
    Run 'git' @('clone', '--depth', '1', '--branch', '20261020', 'https://github.com/Tencent/ncnn.git', 'work/ncnn') | Out-Null
}
Run 'git' @('-C', 'work/ncnn', 'log', '-1', '--format=%H %cd') | Out-Null
$cfg = @('-C', 'ncnn-options.cmake', '-S', 'work/ncnn', '-B', 'work/build/ncnn', '-G', 'Ninja')
Run 'cmake' $cfg | Out-Null
Run 'cmake' @('--build', 'work/build/ncnn', '-j', "$Jobs") | Out-Null
Run 'cmake' @('--install', 'work/build/ncnn') | Out-Null
$lib = Join-Path $work 'ncnn-qnx\lib\libncnn.a'
if (Test-Path $lib) { Write-Log ("libncnn.a: {0:N0} bytes" -f (Get-Item $lib).Length) }

Step 'Step 8: build face_landmarks for QNX'
Run 'cmake' @('-S', '.', '-B', 'work/build/app', '-G', 'Ninja', '-DCMAKE_TOOLCHAIN_FILE=qnx-x86_64.cmake') | Out-Null
Run 'cmake' @('--build', 'work/build/app') | Out-Null
$app = Join-Path $work 'build\app\face_landmarks'
if (Test-Path $app) { Write-Log ("face_landmarks: {0:N0} bytes" -f (Get-Item $app).Length) }
$bin = Join-Path $env:QNX_HOST 'usr\bin'
$readelf = @(Get-ChildItem -Path $bin -Filter '*x86_64*readelf*.exe' -ErrorAction SilentlyContinue) +
           @(Get-ChildItem -Path $bin -Filter '*readelf*.exe' -ErrorAction SilentlyContinue) | Select-Object -First 1
if ($readelf -and (Test-Path $app)) { Run $readelf.FullName @('-h', $app) | Out-Null }

Step 'Step 8: copy to the QNX VM and run'
Run 'ssh' ($sshArgs + @($dest, 'uname -a; pidin info | head -8; ls -ld /tmp')) | Out-Null
Run 'ssh' ($sshArgs + @($dest, "mkdir -p $RemoteDir")) | Out-Null
Run 'scp' ($sshArgs + @($app, 'work/face_landmark.ncnn.param', 'work/face_landmark.ncnn.bin', 'work/input.bin', "${dest}:$RemoteDir/")) | Out-Null
Run 'ssh' ($sshArgs + @($dest, "chmod +x $RemoteDir/face_landmarks")) | Out-Null   # scp from Windows drops the execute bit
Run 'ssh' ($sshArgs + @($dest, "cd $RemoteDir && ls -l && ./face_landmarks")) | Out-Null

Step 'Step 9: compare QNX with the PC'
Run 'scp' ($sshArgs + @("${dest}:$RemoteDir/output.bin", 'work/output.bin')) | Out-Null
Run $venvPy @('compare.py') | Out-Null

Step 'Step 10: speed experiments'
# 1 thread, 2 threads, fp16, 1 thread again (to see the run-to-run noise), then both. Then every result is
# compared byte for byte with output.bin from step 8 (1 thread, fp32).
$speedRuns = [ordered]@{ 't1' = '-t 1'; 't2' = '-t 2'; 't1f' = '-t 1 -f'; 't1b' = '-t 1'; 't2f' = '-t 2 -f' }
foreach ($name in $speedRuns.Keys) {
    Run 'ssh' ($sshArgs + @($dest, "cd $RemoteDir && ./face_landmarks -n 300 $($speedRuns[$name]) -o $name.bin | grep inferences")) | Out-Null
}
# Single quotes: $f is for the QNX shell, not for PowerShell.
Run 'ssh' ($sshArgs + @($dest, ("cd $RemoteDir && " + 'for f in t1 t2 t1f t1b t2f; do cmp output.bin $f.bin && echo $f.bin is the same as output.bin; done'))) | Out-Null

Step 'Summary'
if ($failed.Count -eq 0) { Write-Log 'All steps finished with exit code 0.' }
else { Write-Log 'These commands failed:'; $failed | ForEach-Object { Write-Log "  $_" } }
Write-Log "Full log: $log"
