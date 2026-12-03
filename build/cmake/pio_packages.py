#!/usr/bin/env python3
#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#
"""Build the PlatformIO packages of STK (the kernel and its interoperability layers).

Usage:
  pio_packages.py --check
  pio_packages.py --pio <path to pio> --output-dir <dir>   [--root <repo-root>]

The packages are described by <root>/library.json (SuperTinyKernel) and by every <root>/interop/**/library.json
(SuperTinyKernel-C, SuperTinyKernel-FreeRTOS, ...). New manifests are picked up automatically.

  --check       Validate the manifests only (no PlatformIO needed): they must be readable, have unique names and
                be in sync with version.txt (see update_version.py). This is run at CMake configure time.
  (default)     Run "pio pkg pack" for every package and write <name>-<version>.tar.gz to the output directory.
                Tarballs of the same packages left by previous runs are replaced.

The tarballs can be published with "pio pkg publish <tarball>" (not done here: publishing is irreversible).

Exit status: 0 on success, 1 on any error.
"""

import argparse
import json
import subprocess
import sys
import tarfile
from pathlib import Path


def fail(message):
    print("error: %s" % message, file=sys.stderr)
    sys.exit(1)


def find_manifests(root):
    """Core package first, then the interoperability packages in a stable order."""
    manifests = [root / "library.json"] + sorted(root.glob("interop/**/library.json"))
    for path in manifests:
        if not path.is_file():
            fail("%s not found" % path.relative_to(root))
    return manifests


def load_packages(root):
    """Returns the list of (name, version, package directory)."""
    packages = []
    seen = {}
    for path in find_manifests(root):
        rel = path.relative_to(root).as_posix()
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except ValueError as e:
            fail("%s is not valid JSON: %s" % (rel, e))
        name = data.get("name")
        version = data.get("version")
        if not name or not version:
            fail('%s must have "name" and "version"' % rel)
        if name in seen:
            fail('package name "%s" is used by both %s and %s' % (name, seen[name], rel))
        seen[name] = rel
        packages.append((name, version, path.parent))
    return packages


def check_versions(root):
    """The manifests must carry the version of version.txt, that is checked by update_version.py."""
    script = root / "update_version.py"
    if not script.is_file():
        fail("%s not found" % script.name)
    result = subprocess.run([sys.executable, "-I", str(script), "--check"], cwd=str(root),
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if result.returncode != 0:
        print(result.stdout.rstrip(), file=sys.stderr)
        fail("manifests are out of sync with version.txt, run: python3 update_version.py")


def pack(pio, name, version, package_dir, output_dir):
    """Packs one package, returns the path of the tarball."""
    # Remove tarballs of this package left by earlier runs (any version). The part after "<name>-" must start with
    # a digit, so that packages whose names extend this one ("SuperTinyKernel" vs "SuperTinyKernel-C") are not hit.
    for stale in output_dir.glob("%s-*.tar.gz" % name):
        if stale.name[len(name) + 1:][:1].isdigit():
            stale.unlink()

    tarball = output_dir / ("%s-%s.tar.gz" % (name, version))
    result = subprocess.run([pio, "pkg", "pack", "-o", str(tarball), str(package_dir)],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if result.returncode != 0 or not tarball.is_file():
        print(result.stdout.rstrip(), file=sys.stderr)
        fail("pio pkg pack failed for %s" % name)
    return tarball


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2],
                        help="STK repository root (default: this script's repository)")
    parser.add_argument("--check", action="store_true", help="validate the manifests only")
    parser.add_argument("--pio", help="PlatformIO Core executable")
    parser.add_argument("--output-dir", type=Path, help="directory for the tarballs")
    args = parser.parse_args()

    root = args.root.resolve()
    packages = load_packages(root)
    check_versions(root)

    if args.check:
        print("OK: %d packages: %s" % (len(packages), ", ".join("%s %s" % (n, v) for n, v, _ in packages)))
        return 0

    if not args.pio or not args.output_dir:
        parser.error("--pio and --output-dir are required (or use --check)")
    output_dir = args.output_dir.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    print("PlatformIO packages -> %s" % output_dir)
    for name, version, package_dir in packages:
        tarball = pack(args.pio, name, version, package_dir, output_dir)
        with tarfile.open(str(tarball)) as tar:
            files = sum(1 for m in tar.getmembers() if m.isfile())
        print("  %-30s %-8s %3d files %7.1f KB  %s" % (name, version, files, tarball.stat().st_size / 1024.0, tarball.name))
    return 0


if __name__ == "__main__":
    sys.exit(main())
