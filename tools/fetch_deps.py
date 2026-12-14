#!/usr/bin/env python3
"""Fetch the pinned third-party sources, verify them, and build what the QNX target needs.

third_party/DEPS.lock (committed) pins each source archive: name, version, SHA-256, URL.
Steps:
  1. download each archive into third_party/cache/ (if missing) and check its SHA-256
  2. unpack into third_party/src/<name>-<version>/
  3. Eigen (header-only): copy Eigen/ to third_party/qnx-x86_64/eigen3/
  4. ncnn: configure with cmake/qnx-x86_64.cmake, build in build/ncnn-qnx, install into
     third_party/qnx-x86_64/ncnn/ (static library). Skipped when the install stamp matches the pinned
     version and options; --rebuild forces it. The build takes about 40 minutes on the i5-7200U.

Why ncnn is built from source: QNX's prebuilt onnxruntime needs libraries that are not in the 8.0.5/8.0.6
repos, and QNX's ncnn-libs package needs Vulkan (see docs/SETUP.md, G3).

Run after loading the SDP environment (. .\\tools\\env.ps1). The repo path must not contain spaces (qcc).
Usage: python tools/fetch_deps.py [--rebuild] [--no-build]
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
LOCK = REPO / "third_party" / "DEPS.lock"
CACHE = REPO / "third_party" / "cache"
SRC = REPO / "third_party" / "src"
STAGE = REPO / "third_party" / "qnx-x86_64"
NCNN_BUILD = REPO / "build" / "ncnn-qnx"
TOOLCHAIN = REPO / "cmake" / "qnx-x86_64.cmake"

# CPU features: the VM exposes AVX2 and FMA but not AVX-512 (tools/probes/cpu_features). The AVX-VNNI
# variants are not supported by the SDP's gcc 12 or the CPU. NCNN_RUNTIME_CPU (default ON) still picks
# the best kernel at run time. No OpenMP: dsm_ai runs one inference thread inside its sporadic budget.
NCNN_OPTIONS = [
    "-DCMAKE_BUILD_TYPE=Release",
    "-DNCNN_SHARED_LIB=OFF",
    "-DNCNN_VULKAN=OFF",
    "-DNCNN_OPENMP=OFF",
    "-DNCNN_BUILD_TOOLS=OFF",
    "-DNCNN_BUILD_EXAMPLES=OFF",
    "-DNCNN_BUILD_TESTS=OFF",
    "-DNCNN_BUILD_BENCHMARK=ON",
    "-DNCNN_AVX512=OFF",
    "-DNCNN_AVXVNNI=OFF",
    "-DNCNN_AVXVNNIINT8=OFF",
    "-DNCNN_AVXVNNIINT16=OFF",
    "-DNCNN_AVXNECONVERT=OFF",
    "-DNCNN_FMA4=OFF",
]


def read_lock():
    deps = {}
    for line in LOCK.read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        name, version, digest, url = line.split()
        deps[name] = {"name": name, "version": version, "sha256": digest.lower(), "url": url}
    for required in ("ncnn", "eigen"):
        if required not in deps:
            sys.exit(f"{LOCK.relative_to(REPO)} has no entry for {required}")
    return deps


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(dep):
    path = CACHE / f"{dep['name']}-{dep['version']}.tar.gz"
    if not path.exists():
        print("download", dep["url"])
        CACHE.mkdir(parents=True, exist_ok=True)
        tmp = path.with_suffix(".part")
        with urllib.request.urlopen(dep["url"], timeout=120) as r, open(tmp, "wb") as f:
            shutil.copyfileobj(r, f)
        tmp.replace(path)
    got = sha256(path)
    if got != dep["sha256"]:
        path.unlink()
        sys.exit(f"SHA-256 mismatch for {path.name}: expected {dep['sha256']}, got {got} (file deleted)")
    print(f"verified {path.name}")
    return path


def unpack(dep, archive):
    """Unpack to third_party/src/<name>-<version>/ (the archive's single top-level folder is renamed)."""
    dest = SRC / f"{dep['name']}-{dep['version']}"
    if dest.exists():
        return dest
    tmp = SRC / f".{dep['name']}.unpack"
    if tmp.exists():
        shutil.rmtree(tmp)
    tmp.mkdir(parents=True)
    with tarfile.open(archive, "r:gz") as t:
        t.extractall(tmp, filter="data")
    tops = list(tmp.iterdir())
    if len(tops) != 1 or not tops[0].is_dir():
        sys.exit(f"{archive.name}: expected one top-level folder")
    tops[0].rename(dest)
    tmp.rmdir()
    print(f"unpacked {dest.relative_to(REPO)}")
    return dest


def stage_eigen(src):
    dest = STAGE / "eigen3"
    if dest.exists():
        shutil.rmtree(dest)
    shutil.copytree(src / "Eigen", dest / "Eigen")
    for f in ("COPYING.MPL2", "COPYING.README"):
        if (src / f).exists():
            shutil.copy2(src / f, dest / f)
    print(f"staged Eigen headers in {dest.relative_to(REPO)}")


def run(cmd):
    print("+", " ".join(cmd))
    if subprocess.run(cmd).returncode != 0:
        sys.exit(f"failed: {cmd[0]}")


def build_ncnn(dep, src, rebuild):
    prefix = STAGE / "ncnn"
    stamp = prefix / "lifeline-build.txt"
    want = "\n".join([dep["version"], dep["sha256"]] + NCNN_OPTIONS) + "\n"
    if not rebuild and stamp.exists() and stamp.read_text(encoding="utf-8") == want:
        print(f"ncnn {dep['version']} already built ({prefix.relative_to(REPO)})")
        return
    if not os.environ.get("QNX_HOST"):
        sys.exit("QNX_HOST is not set: run . .\\tools\\env.ps1 first")
    if " " in str(REPO):
        sys.exit(f"repo path contains spaces, qcc cannot build there: {REPO}")
    if shutil.which("cmake") is None or shutil.which("ninja") is None:
        sys.exit("cmake and ninja must be on PATH")
    if prefix.exists():
        shutil.rmtree(prefix)
    posix = lambda p: str(p).replace("\\", "/")  # noqa: E731
    run(["cmake", "--fresh", "-S", posix(src), "-B", posix(NCNN_BUILD), "-G", "Ninja",
         f"-DCMAKE_TOOLCHAIN_FILE={posix(TOOLCHAIN)}", f"-DCMAKE_INSTALL_PREFIX={posix(prefix)}"]
        + NCNN_OPTIONS)
    run(["cmake", "--build", posix(NCNN_BUILD), "-j", str(os.cpu_count() or 2)])
    run(["cmake", "--install", posix(NCNN_BUILD)])
    bench = NCNN_BUILD / "benchmark" / "benchncnn"
    if bench.exists():
        (prefix / "bin").mkdir(exist_ok=True)
        shutil.copy2(bench, prefix / "bin" / "benchncnn")
    stamp.write_text(want, encoding="utf-8")
    print(f"installed ncnn into {prefix.relative_to(REPO)}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--rebuild", action="store_true", help="rebuild ncnn even if the stamp matches")
    ap.add_argument("--no-build", action="store_true", help="only download, verify and unpack")
    args = ap.parse_args()

    deps = read_lock()
    srcs = {name: unpack(dep, fetch(dep)) for name, dep in deps.items()}
    if args.no_build:
        return
    STAGE.mkdir(parents=True, exist_ok=True)
    stage_eigen(srcs["eigen"])
    build_ncnn(deps["ncnn"], srcs["ncnn"], args.rebuild)


if __name__ == "__main__":
    main()
