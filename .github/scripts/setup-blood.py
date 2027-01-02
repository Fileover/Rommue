#!/usr/bin/env python3
"""Install the pinned Blood toolchain (and wgpu-native on Linux) on GitHub-hosted CI runners.

Supports Windows x64, Linux x64 and macOS arm64 runners."""

import os
import platform
import re
import shutil
import subprocess as sp
import tarfile
import time
import zipfile
from hashlib import sha256
from pathlib import Path
from urllib.request import urlopen

WGPU_VERSION = "29.0.1.1"
WGPU_LINUX_X64_ARCHIVE = "wgpu-linux-x86_64-release.zip"
WGPU_LINUX_X64_SHA256 = "95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a"
WGPU_FILES = (
    ("webgpu.h", "include/webgpu/webgpu.h", 0o644),
    ("wgpu.h", "include/webgpu/wgpu.h", 0o644),
    ("libwgpu_native.so", "lib/libwgpu_native.so", 0o755),
)


def read_toolchain_version(repo_root: Path) -> str:
    text = (repo_root / "workspace.blood").read_text(encoding="utf-8")
    m = re.search(r'toolchain\s*:\s*"([^"]+)"', text)
    if not m:
        raise RuntimeError("Could not find toolchain version in workspace.blood")
    return m.group(1)


def download_bytes(url: str) -> bytes:
    for attempt in range(3):
        try:
            with urlopen(url, timeout=90) as resp:
                return resp.read()
        except OSError:
            if attempt == 2:
                raise
            time.sleep(2 ** attempt)
    raise AssertionError("unreachable")


def download_and_extract(url: str, dest: Path, expected_sha256: str, archive_path: Path) -> None:
    for attempt in range(3):
        try:
            with urlopen(url, timeout=120) as resp, archive_path.open("wb") as out:
                shutil.copyfileobj(resp, out)
            break
        except OSError:
            if attempt == 2:
                raise
            time.sleep(2 ** attempt)
    actual = sha256(archive_path.read_bytes()).hexdigest()
    if actual != expected_sha256:
        raise RuntimeError(
            f"SHA-256 mismatch for {archive_path.name}: expected {expected_sha256}, got {actual}"
        )
    dest.mkdir(parents=True, exist_ok=True)
    if archive_path.name.endswith(".zip"):
        with zipfile.ZipFile(archive_path) as zf:
            zf.extractall(dest)
    else:
        with tarfile.open(archive_path) as tf:
            tf.extractall(dest, filter="data")
    print(f"Verified and extracted {archive_path.name}")


def parse_sha256sums(text: str) -> dict[str, str]:
    digests: dict[str, str] = {}
    for line in text.splitlines():
        parts = line.strip().split()
        if len(parts) >= 2:
            name = parts[1].lstrip("*")
            digests[name] = parts[0].lower()
    return digests


def setup_linux_wgpu(root: Path) -> dict[str, str]:
    gpu_dir = root / "wgpu"
    url = f"https://github.com/gfx-rs/wgpu-native/releases/download/v{WGPU_VERSION}/{WGPU_LINUX_X64_ARCHIVE}"
    download_and_extract(url, gpu_dir, WGPU_LINUX_X64_SHA256, root / WGPU_LINUX_X64_ARCHIVE)
    for name, rel_dest, mode in WGPU_FILES:
        (source,) = gpu_dir.rglob(name)
        sp.run(["sudo", "install", f"-Dm{mode:o}", str(source), f"/usr/local/{rel_dest}"], check=True)
    sp.run(["sudo", "ldconfig"], check=True)
    runtime_dir = root / "runtime"
    runtime_dir.mkdir(exist_ok=True, mode=0o700)
    driver = next(Path("/usr/share/vulkan/icd.d").glob("*lvp*.json"))
    return {
        "BLOOD_CC": "clang-19",
        "VK_DRIVER_FILES": str(driver),
        "VK_ICD_FILENAMES": str(driver),
        "XDG_RUNTIME_DIR": str(runtime_dir),
        "LP_NUM_THREADS": "3",
    }


def main() -> None:
    if os.environ.get("GITHUB_ACTIONS") != "true":
        raise SystemExit("setup-blood.py is intended for GitHub Actions runners.")

    repo_root = Path(__file__).resolve().parents[2]
    version = read_toolchain_version(repo_root)
    system = platform.system()
    if system == "Windows":
        archive_name = f"blood-{version}-windows-x86_64.zip"
    elif system == "Linux":
        archive_name = f"blood-{version}-linux-x86_64.tar.gz"
    elif system == "Darwin":
        if platform.machine() != "arm64":
            raise SystemExit("Blood ships macOS toolchains for Apple Silicon only; use an arm64 runner.")
        archive_name = f"blood-{version}-macos-arm64.tar.gz"
    else:
        raise SystemExit(f"Unsupported runner OS: {system}")

    base_url = f"https://github.com/anomalyco/blood/releases/download/v{version}"
    sums = parse_sha256sums(download_bytes(f"{base_url}/SHA256SUMS.txt").decode("utf-8"))
    if archive_name not in sums:
        raise RuntimeError(f"{archive_name} missing from SHA256SUMS.txt for Blood v{version}")

    root = Path(os.environ["RUNNER_TEMP"]) / "blood-ci"
    root.mkdir(parents=True, exist_ok=True)
    tool_dir = root / "compiler"
    download_and_extract(
        f"{base_url}/{archive_name}",
        tool_dir,
        sums[archive_name],
        root / archive_name,
    )

    # Locate the directory containing the blood binary (archive root or bin/).
    bin_dir = tool_dir / "bin" if (tool_dir / "bin").is_dir() else tool_dir

    env_updates = {
        "BLOOD_DB": str(root / "db"),
        "BLOOD_PKG_CACHE": str(root / "pkgs"),
        "BLOOD_JOBS": "3",
        "BLOOD_THREADS": "3",
        "BLOOD_NO_VERDICT_CACHE": "1",
        "PYTHONUTF8": "1",
        "PYTHONDONTWRITEBYTECODE": "1",
        "GIT_TERMINAL_PROMPT": "0",
    }
    path_entries: list[str] = [str(bin_dir)]

    if system == "Linux":
        env_updates.update(setup_linux_wgpu(root))
        path_entries.insert(0, "/usr/lib/llvm-19/bin")
    elif system == "Windows":
        llvm_bin = Path("C:/Program Files/LLVM/bin")
        path_entries.append(str(llvm_bin))
        env_updates["BLOOD_CC"] = str(llvm_bin / "clang.exe")

    with Path(os.environ["GITHUB_ENV"]).open("a", encoding="utf-8") as fh:
        for k, v in env_updates.items():
            fh.write(f"{k}={v}\n")
    with Path(os.environ["GITHUB_PATH"]).open("a", encoding="utf-8") as fh:
        for entry in path_entries:
            fh.write(f"{entry}\n")


if __name__ == "__main__":
    main()
