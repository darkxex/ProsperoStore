#!/usr/bin/env python3
# ps5-native-app-boilerplate - Build the pinned upstream Lapy one-shot helper.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fetch, build, and verify upstream Lapy's exact-title elfldr helper."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile
import urllib.request
import zipfile


ROOT = Path(__file__).resolve().parents[1]
CACHE = ROOT / ".deps/lapy"
LAPY_COMMIT = "57fcc19b7f57e46c823d6f2a6c6233ebf3288079"
LAPY = CACHE / f"PS5-Lapy-JB-Daemon-{LAPY_COMMIT[:7]}"
SDK_VERSION = "v0.50"
SDK = CACHE / f"ps5-payload-sdk-{SDK_VERSION}"
SDK_URL = (
    f"https://github.com/ps5-payload-dev/sdk/releases/download/{SDK_VERSION}/"
    "ps5-payload-sdk.zip"
)
SDK_SHA256 = "2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2"
SDK_CRT_COMMIT = "dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0"
SDK_CRT_URL = f"https://github.com/ps5-payload-dev/sdk/archive/{SDK_CRT_COMMIT}.tar.gz"
SDK_CRT_SHA256 = "f7c0c8f221c4634355576b4e12d83bda072df0f0614e77147828bc43c6cb1955"
PS5LOG = CACHE / "ps5log-1ae1f918"
PS5LOG_URL = (
    "https://raw.githubusercontent.com/mpereiraesaa/ps5-agc-gears/"
    "1ae1f9182abd2770c131b97419034fb85173c2dc/native/ps5log/ps5log.h"
)
PS5LOG_SHA256 = "394af67d0f8b60b3335deb53396e52855ea2daa50ca914a456ea7663f48900c6"
PROTOCOL_SHA256 = "bb02c4aa814eaba7a7a423a31b29ff41f786212c2953678cf29434e85fa0f869"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def download(url, path, expected):
    if path.is_file() and digest(path) == expected:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + ".download")
    request = urllib.request.Request(url, headers={"User-Agent": "ps5-native-app-boilerplate"})
    with urllib.request.urlopen(request, timeout=120) as response, temporary.open("wb") as output:
        shutil.copyfileobj(response, output)
    actual = digest(temporary)
    if actual != expected:
        temporary.unlink(missing_ok=True)
        raise RuntimeError(f"{url}: SHA-256 {actual}, expected {expected}")
    temporary.replace(path)


def fetch_lapy():
    if LAPY.exists():
        head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=LAPY, text=True).strip()
        if head != LAPY_COMMIT:
            raise RuntimeError(f"{LAPY} is at {head}, expected {LAPY_COMMIT}")
        if subprocess.check_output(
            ["git", "status", "--porcelain", "--untracked-files=no"],
            cwd=LAPY,
            text=True,
        ):
            raise RuntimeError(f"{LAPY} has local changes; refusing to build privileged code")
        return
    CACHE.mkdir(parents=True, exist_ok=True)
    staging = Path(tempfile.mkdtemp(prefix="lapy-git-", dir=CACHE))
    try:
        subprocess.run(["git", "init", "-q"], cwd=staging, check=True)
        subprocess.run(["git", "remote", "add", "origin",
                        "https://github.com/mpereiraesaa/PS5-Lapy-JB-Daemon.git"],
                       cwd=staging, check=True)
        subprocess.run(["git", "fetch", "-q", "--depth", "1", "origin", LAPY_COMMIT],
                       cwd=staging, check=True)
        subprocess.run(["git", "-c", "advice.detachedHead=false", "checkout", "-q", "--detach",
                        "FETCH_HEAD"], cwd=staging, check=True)
        staging.rename(LAPY)
    finally:
        if staging.exists():
            shutil.rmtree(staging)


def fetch_sdk():
    stamp = SDK / ".archive-sha256"
    if (SDK / "bin/prospero-clang").is_file() and stamp.is_file() and \
            stamp.read_text().strip() == SDK_SHA256:
        return
    if SDK.exists():
        raise RuntimeError(f"{SDK} is incomplete or does not match the pinned archive")
    archive = CACHE / f"ps5-payload-sdk-{SDK_VERSION}.zip"
    download(SDK_URL, archive, SDK_SHA256)
    staging = Path(tempfile.mkdtemp(prefix="lapy-sdk-", dir=CACHE))
    try:
        with zipfile.ZipFile(archive) as source:
            for member in source.infolist():
                parts = Path(member.filename).parts
                if not parts or parts[0] != "ps5-payload-sdk" or ".." in parts:
                    raise RuntimeError(f"unexpected SDK archive path: {member.filename}")
                relative = parts[1:]
                if not relative:
                    continue
                target = staging.joinpath(*relative)
                if member.is_dir():
                    target.mkdir(parents=True, exist_ok=True)
                    continue
                target.parent.mkdir(parents=True, exist_ok=True)
                with source.open(member) as input_file, target.open("wb") as output:
                    shutil.copyfileobj(input_file, output)
                mode = member.external_attr >> 16
                if mode:
                    target.chmod(mode)
        (staging / ".archive-sha256").write_text(SDK_SHA256 + "\n")
        staging.rename(SDK)
    finally:
        if staging.exists():
            shutil.rmtree(staging)


def rebuild_sdk_crt(sdk):
    """Replace the v0.50 CRT objects with the 14.23-capable ones.

    The latest SDK release (v0.50) predates 14.23 support. The commits after it
    change only crt/kernel.c, crt/kernel_procio.c and crt/rtld.c (14.23, 14.40
    and 14.42 offsets, plus buffer and list fixes), all linked into crt1.o.
    Build those CRT objects with the SDK's own toolchain, using the flags of
    crt/Makefile, until a release archive includes them.
    """
    stamp = sdk / ".crt-commit"
    if stamp.is_file() and stamp.read_text().strip() == SDK_CRT_COMMIT:
        return
    archive = CACHE / f"ps5-payload-sdk-{SDK_CRT_COMMIT[:8]}-crt.tar.gz"
    download(SDK_CRT_URL, archive, SDK_CRT_SHA256)
    staging = Path(tempfile.mkdtemp(prefix="lapy-sdk-crt-", dir=CACHE))
    try:
        with tarfile.open(archive, "r:gz") as source:
            for member in source.getmembers():
                parts = Path(member.name).parts
                # Archive root is ps5-payload-dev-sdk-<commit>/; keep crt/ files only.
                if len(parts) != 3 or parts[1] != "crt" or not member.isfile():
                    continue
                if parts[2] in ("", ".", "..") or "/" in parts[2]:
                    raise RuntimeError(f"unexpected SDK CRT archive path: {member.name}")
                (staging / parts[2]).write_bytes(source.extractfile(member).read())

        compiler = sdk / "bin/clang"
        archiver = sdk / "bin/llvm-ar"
        linker = sdk / "bin/ld.lld"
        common = [
            "-c", "-ffreestanding", "-fno-builtin", "-nostdlib", "-fPIC",
            "-target", "x86_64-sie-ps5", "-fno-plt", "-fno-stack-protector",
            "-fvisibility-nodllstorageclass=default", "-Wall", "-Werror",
            "-fms-extensions", "-Wno-microsoft-anon-tag", "-O1",
            "-isysroot", str(sdk), "-isystem", str(sdk / "target/include"),
        ]
        objects = []
        for path in sorted(staging.iterdir()):
            if path.suffix not in (".c", ".S"):
                continue
            obj = path.with_suffix(".o")
            flags = [str(compiler), *common]
            if path.suffix == ".S":
                flags.append("-masm=intel")
            subprocess.run([*flags, "-o", str(obj), str(path)], check=True)
            objects.append(str(obj))
        if not objects:
            raise RuntimeError("SDK CRT source archive contained no sources")

        crt1 = staging / "crt1.o"
        subprocess.run([str(linker), "-m", "elf_x86_64", "-r", "-o", str(crt1), *objects],
                       check=True)
        library = sdk / "target/lib"
        shutil.copy2(crt1, library / "crt1.o")
        for name in ("crti", "crtn", "crtbegin", "crtend", "crtbeginS", "crtendS"):
            empty = staging / f"{name}.o"
            subprocess.run([str(archiver), "-rsc", str(empty)], check=True)
            shutil.copy2(empty, library / f"{name}.o")
        stamp.write_text(SDK_CRT_COMMIT + "\n")
    finally:
        if staging.exists():
            shutil.rmtree(staging)


def fetch_ps5log():
    header = PS5LOG / "ps5log.h"
    download(PS5LOG_URL, header, PS5LOG_SHA256)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", action="store_true",
                        help="only prepare the helper's payload SDK and print its folder")
    parser.add_argument("title", nargs="?")
    parser.add_argument("output", type=Path, nargs="?")
    args = parser.parse_args()
    if args.sdk:
        fetch_sdk()
        rebuild_sdk_crt(SDK)
        print(SDK)
        return
    if args.title is None or args.output is None:
        parser.error("a title and an output folder are required")
    if not re.fullmatch(r"PPSA[0-9]{5}", args.title):
        parser.error("title must use PPSA followed by five digits")

    fetch_lapy()
    fetch_sdk()
    rebuild_sdk_crt(SDK)
    fetch_ps5log()
    environment = os.environ.copy()
    environment.update(PS5_PAYLOAD_SDK=str(SDK), LOGGING_CLIENT=str(PS5LOG))
    subprocess.run(["make", "owned-helper", f"TARGET_TITLE={args.title}"], cwd=LAPY,
                   env=environment, check=True)

    source = LAPY / f"build/owned_root_helper-{args.title}"
    elf = source / "lapy.elf"
    manifest_path = source / "lapy-manifest.json"
    manifest = json.loads(manifest_path.read_text())
    expected = {
        "schema": "lapy-owned-build/1",
        "target_title": args.title,
        "mode": "elf-helper",
        "max_requests": 1,
        "service": False,
        "require_client_result": False,
        "console_validated": False,
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise RuntimeError(f"Lapy manifest {key}: {manifest.get(key)!r}, expected {value!r}")
    if manifest.get("features") != ["root_layout_probe_retry"]:
        raise RuntimeError("Lapy helper lacks the required root-layout retry feature")
    if manifest.get("elf_sha256") != digest(elf):
        raise RuntimeError("Lapy helper differs from its generated manifest")
    if manifest.get("protocol_sha256") != PROTOCOL_SHA256:
        raise RuntimeError("Lapy helper protocol differs from the pinned upstream protocol")
    if elf.read_bytes()[:6] != b"\x7fELF\x02\x01":
        raise RuntimeError("Lapy helper is not a little-endian ELF64")

    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    shutil.copy2(elf, output / "lapy.elf")
    shutil.copy2(manifest_path, output / "lapy-manifest.json")
    shutil.copy2(LAPY / "LICENSE", output / "Lapy-MIT.txt")
    print(f"Lapy helper verified: {manifest['build_id']} {manifest['elf_sha256']}")


if __name__ == "__main__":
    main()
