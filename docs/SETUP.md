# Setup (Windows 11 laptop, no extra hardware)

These are the manual steps to do before anything can be built. Steps marked **Verify** could not
be confirmed in advance; write down what you find in "Findings" at the bottom.

## 1. QNX account and license
1. Create a myQNX account and get the free non-commercial QNX SDP 8.0 license through QNX Everywhere:
   https://www.qnx.com/getqnx
2. Keep the license key; QNX Software Center asks for it.

## 2. QNX SDP 8.0 on Windows
1. Download **QNX Software Center for Windows** from your myQNX account and install it.
2. In Software Center: sign in, **Add Installation**, choose **QNX Software Development Platform 8.0**
   (latest 8.0.x), name it `qnx800`, install to `%USERPROFILE%\qnx800`, and make sure the **x86_64** target is
   selected. Also install the **QNX Momentics IDE** if it is offered separately (used only to create the VM if
   `mkqnximage` does not work on Windows).
3. Check in a normal Command Prompt:
   ```bat
   call %USERPROFILE%\qnx800\qnxsdp-env.bat
   qcc
   ```
   `qcc` should answer `cc: no files to process`.

QNX's supported Windows hosts list the Pro editions; this laptop runs Windows 11 Home. If the installer or the
license activation fails, use the WSL2 fallback in the appendix. **Verify.**

## 3. VMware Workstation Pro and the QNX VM
1. Install VMware Workstation Pro (free for personal use; download from Broadcom's support portal with a free account).
2. Create the QNX 8.0 x86_64 VM image. Try first, in the SDP Command Prompt from step 2:
   ```bat
   mkdir %USERPROFILE%\qnxvm
   cd %USERPROFILE%\qnxvm
   mkqnximage --help
   mkqnximage --type=vmware --arch=x86_64 --build
   ```
   If `mkqnximage` does not run on Windows, use the Momentics IDE: File > New > Other > QNX Target >
   "Create a QNX Virtual Machine Target", and pick VMware. **Verify** which one works.
3. VM settings in VMware: 2 processors, 4 GB memory, network adapter on **NAT**.
4. Boot it, run `ifconfig` in the QNX console and note the IP address.
5. From PowerShell, check you can log in: `ssh root@<VM IP>` (the user name depends on the image; **Verify**).

## 4. Windows tools
In PowerShell:
```powershell
winget install Python.Python.3.12 Kitware.CMake Ninja-build.Ninja Git.Git
```
Close and reopen PowerShell, then:
```powershell
pip install opencv-python numpy pygrabber
```
`opencv-python` is only for webcam capture on Windows. Nothing on QNX uses OpenCV. `pygrabber` reads the
camera names so `host/camsend.py --camera auto` (the default) can use a phone camera through the LiteCam
virtual camera when it has a picture, and the laptop webcam otherwise. `--list-cameras` prints the names.

## 5. Get the repo
```powershell
mkdir C:\dev
cd C:\dev
git clone https://github.com/nirvikpatel/lifeline-qnx.git
cd lifeline-qnx
copy tools\target.env.example tools\target.env   # put the VM IP in it
```

## 6. Windows Firewall
When `host/psap_mock.py` first starts, Windows asks whether to allow Python on networks. Allow it on
**Private** networks only. The QNX VM reaches it through the VMware NAT adapter (VMnet8).

## Timing note (only if Task 1.3 fails the jitter check)
If Memory integrity (Windows Security > Device security > Core isolation) or the Virtual Machine Platform
feature is on, VMware runs on top of the Windows hypervisor, which adds jitter. Turning them off lets VMware use
the CPU's virtualization directly, but lowers the laptop's protection. Decide only after measuring, and turn them
back on after the hackathon.

## Appendix: WSL2 fallback (only if the SDP fails on Windows 11 Home)
1. `wsl --install -d Ubuntu-24.04` in an administrator PowerShell, restart, create the Linux user.
2. In Ubuntu: `sudo apt update && sudo apt install -y build-essential cmake ninja-build python3 openssh-client`.
3. Download "QNX Software Center for Linux Hosts", copy it from `/mnt/c/Users/<you>/Downloads`, run it, and
   install SDP 8.0 to `~/qnx800` (guide: https://github.com/genryjiang/qnx-setup).
4. Keep using the same VMware VM on Windows; build in WSL with `source ~/qnx800/qnxsdp-env.sh` and the same
   CMake preset, and deploy with the same Python scripts.

## Findings (fill in during Task 1)
- SDP version installed: 8.0 (target banner: QNX 8.0.0 x86_64)
- SDP works on Windows 11 Home (G0): yes (Software Center install, mkqnximage ran from the SDP Command Prompt)
- How the VM was created (mkqnximage or Momentics), and the ssh user: in `%USERPROFILE%\qnxvm`,
  `mkqnximage --type=vmware --arch=x86_64 --data-size=1024 --data-inodes=20000 --ssh-ident=C:/Users/<you>/.ssh/id_ed25519.pub --build`
  (forward slashes: mkqnximage drops backslashes; the default 60 MB `/data` is too small). Then a new VMware VM
  (Other 64-bit, 1 CPU x 2 cores, 4 GB, NAT) using the existing `output\disk-vmware.vmdk`.
  The .vmx needs `ethernet0.virtualDev = "vmxnet3"`, otherwise QNX finds no `vmx0`; the CD drive is disabled
  (`ide1:0.present = "FALSE"`). ssh user: root.
  Windows OpenSSH fails with "Corrupted MAC on input" by default; `~/.ssh/config` host `qnx` uses
  `Ciphers aes128-ctr` and `MACs hmac-sha2-256`, then `ssh qnx` works.
  Stop the VM with `vmrun -T ws stop <vmx> hard` (soft stop hangs: no VMware Tools in the guest).
- VM IP address: 192.168.212.129 since the image rebuild (was .128; NAT DHCP, the client ID changes with each
  rebuild). Check with `ifconfig vmx0` and update `tools\target.env` and `~/.ssh/config`.
- SSH for tools: key-only login is required (tools run ssh with BatchMode). Key added with
  `type $env:USERPROFILE\.ssh\id_ed25519.pub | ssh qnx "mkdir -p ~/.ssh && cat >> ~/.ssh/authorized_keys"`
  (root home is `/data/home/root`).
- G0: pass. qcc 12.2.0 (`gcc_ntox86_64`) via CMake preset `qnx` built `hello`; `tools/deploy.py` ran it on the VM.
  qcc on Windows fails on source paths with spaces, so the repo must live in a path without spaces.
- VM image facts: 2 vCPU (AVX2 + FMA exposed, no AVX-512), 4 GB, `/data` 1.0 GB (993 MB free after rebuild),
  `/system` 19 MB free. Target has `libc++.so.2`, `libslog2`, `libsecpol`, `libtracelog`; no `apk`.
- Windows virtualization-based security running (msinfo32): no (Win32_DeviceGuard VBS status 0, no hypervisor
  present). Power plan Balanced, on AC.
- G1 timer jitter (idle / loaded): **pass** after two changes (details and CSVs in `evidence/g1/`).
  10 min each, 20 ms, FIFO 50, absolute re-arm: idle p99 0.85 ms, max 2.3 ms; host loaded p99 0.87 ms,
  max 4.1 ms; 0 misses in both.
  History: with the Balanced power plan and default VMware priority, idle runs had p99 17 ms and wake-up gaps
  up to 480 ms; under host load 3382 of 30000 releases had no wake-up (gaps up to 511 ms). Switching Windows to
  the High performance plan helped a little; setting VMware's process priority to high fixed it.
  Required settings: Windows power plan High performance (`powercfg /setactive SCHEME_MIN`; restore with
  `powercfg /setactive SCHEME_BALANCED`), and in the .vmx `priority.grabbed = "high"`,
  `priority.ungrabbed = "high"` (VMware: Edit > Preferences > Priority sets the same for all VMs).
- G2 frame path result (RGB24 / JPEG) and default chosen: default **JPEG** (details in `evidence/g2/README.md`).
  300 s each, 15.00 fps received in both. RGB24: no gap over 200 ms (max 185 ms), but io-sock on QNX uses 75%
  of one vCPU, echo RTT p50 46 ms. JPEG: io-sock 6%, camrx 7.4% including 5.5 ms decode, RTT p50 9 ms, but
  4 gaps over 200 ms (max 266 ms) while Windows was at 82 to 99% CPU (mostly the Kiro IDE); the gaps start on
  Windows (send-time gaps equal arrival gaps). **G2 pass** with the host idle (JPEG, 300 s): 15.00 fps,
  inter-arrival p99 85 ms, max 162 ms, 0 gaps over 200 ms, RTT p50 6.9 ms, camrx 5.1% + io-sock 4.3% of one
  vCPU. Demo and evidence runs need an otherwise idle host. The G2 runs used normal Windows priority (camsend's
  priority call was broken then); camsend now raises itself to High priority, because VMware runs at high
  priority (G1).
- G3 AI runtime and ms per inference: **pass with ncnn** (prebuilt onnxruntime is unusable, see below).
  Landmark model, 1 thread, fp32, 100 runs after 5 warm-ups (`bin/ai_probe`, 2026-12-02): min 9.4 ms,
  p50 17.0 ms, p99 20.9 ms, max 21.7 ms (limit 60 ms). fp16 storage: same p50, worse tail (max 26 ms);
  2 threads: no gain (p50 16.2 ms), so dsm_ai uses 1 thread, fp32. Output on QNX equals onnxruntime on
  Windows for the same input (presence logit -8.411, landmark 1 = 117.65, 125.10, -35.09).
  - ncnn 20261020 built from source with the SDP (`python tools/fetch_deps.py`, about 40 min): static library,
    no Vulkan, no OpenMP, AVX2/FMA kernels, no AVX-512. ncnn's `benchncnn` on the VM: blazeface 2.7 ms,
    mobilenet_v2 19.7 ms (1 thread, random weights).
  - Models: `python tools/fetch_models.py` then `python tools/convert_models.py` (pnnx 20261020, fp32). pnnx
    leaves MediaPipe's three channel-padding `Pad` nodes unconverted; the script rewrites them as ncnn
    `Padding` layers and checks ncnn against onnxruntime (max diff 4e-4 px).
  - CMake note: the failed compiler ABI probe on Windows left `CMAKE_SIZEOF_VOID_P` empty, so ncnn configured
    as 32-bit x86. `cmake/qnx-post-project.cmake` now sets it to 8 after every `project()`.
  - SSH note: sessions to the VM sometimes stall after connecting; `tools/lf_target.py` uses keepalives so ssh
    exits after about 15 s instead of hanging, and retries setup commands once.
  - Why not onnxruntime: `onnxruntime` 1.24.4 in the 8.0.5 extra repo needs `libabsl_*.so.2508.0.0`,
    `libre2.so.11`, `libflatbuffers.so.25.12.19`, `libicuuc.so.76`, `libiconv.so.2`; none of these packages
    exist in 8.0.5 core/extra or 8.0.6 extra/testing (repo returns 403 for missing files; checked 2026-12-02).
    The repo's libraries also use `libc++.so.1` (LLVM 22) while the image has `libc++.so.2`. The repo's
    `ncnn-libs` needs Vulkan/glslang, which are also missing.
- G4 SLM / secpol / tracelogger available: in the SDP: `slm`, `slmctl`, `secpol`, `secpolcompile`, `secpolpush`,
  `tracelogger`, `traceprinter` (target x86_64 and host). On the image: `secpol`, `tracelogger`, `pidin`, `on`,
  `slay`, `slog2info`; `slm`, `secpolpush`, `traceprinter` are missing and must be deployed from the SDP.
