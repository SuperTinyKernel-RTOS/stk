#!/usr/bin/env python3
#
#  ThreadX Fetcher: Utility script to fetch/clone Eclipse ThreadX.
#
#  Source: https://github.com/eclipse-threadx/threadx.git
#
#  ThreadX is Copyright (c) Microsoft Corporation and Eclipse ThreadX contributors.
#  License: MIT License, see LICENSE.txt of the fetched repository for a full text.
#
"""Fetch or update https://github.com/eclipse-threadx/threadx.git in the target directory.

Usage: fetch_threadx.py [--dest <path>] [--branch <branch>] [--revision <revision>]

Clones the repository if it does not exist, or updates it if it is already present.
Checks out the release tag the benchmark is pinned to; use --revision to select another
commit hash, tag or branch, or --revision "" to track --branch instead.
"""

import argparse
import subprocess
import sys
from pathlib import Path


DEFAULT_REVISION = "v6.5.2.202603b_rel"


def run_cmd(cmd: list[str], cwd: Path | None = None) -> bool:
    """Run a command, return True on success, False on failure."""
    try:
        subprocess.run(
            cmd,
            cwd=cwd,
            check=True,
            timeout=120,
        )
        return True
    except (OSError, subprocess.SubprocessError) as e:
        print(f"fetch_threadx: error executing {' '.join(cmd)}: {e}", file=sys.stderr)
        return False


def clone_repo(repo_url: str, dest_path: Path, branch: str, revision: str | None) -> bool:
    """Attempt to clone the repository, checking out the specified branch or revision."""
    branches_to_try = [branch]
    if branch == "main":
        branches_to_try.append("master")
    elif branch == "master":
        branches_to_try.append("main")

    target_ref = revision if revision else None

    if target_ref:
        print(f"Cloning repository (revision/branch: {target_ref})...")
        cmd = ["git", "clone", "--branch", target_ref, repo_url, str(dest_path)]
        if run_cmd(cmd):
            return True
        print(f"Direct clone with '{target_ref}' failed (may be a commit hash), attempting standard clone...", file=sys.stderr)
        if not run_cmd(["git", "clone", repo_url, str(dest_path)]):
            return False
        return run_cmd(["git", "checkout", target_ref], cwd=dest_path)

    for b in branches_to_try:
        print(f"Cloning repository (branch: {b})...")
        cmd = ["git", "clone", "--branch", b, repo_url, str(dest_path)]
        if run_cmd(cmd):
            return True
        print(f"Branch '{b}' not found or clone failed, trying alternatives...", file=sys.stderr)

    return False


def main() -> int:
    fetch_root = Path(__file__).resolve().parent  # be relative to the script's location, not caller's Path.cwd()

    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dest", type=Path, default=fetch_root / ".." / "ext" / "threadx",
                        help="destination directory (default: ../ext/threadx)")
    parser.add_argument("--branch", type=str, default="master",
                        help="branch to checkout if no revision is specified (default: master)")
    parser.add_argument("--revision", type=str, default=DEFAULT_REVISION,
                        help=f"specific commit hash, tag, or branch to checkout (default: {DEFAULT_REVISION})")
    args = parser.parse_args()

    repo_url = "https://github.com/eclipse-threadx/threadx.git"
    dest_path = args.dest.resolve()

    print(f"Fetching {repo_url} -> {dest_path}")

    if (dest_path / ".git").exists():
        print("Repository already exists. Updating latest changes...")
        if not run_cmd(["git", "fetch", "origin"], cwd=dest_path):
            return 1

        target = args.revision if args.revision else args.branch
        print(f"Checking out target: {target}")

        if not run_cmd(["git", "checkout", target], cwd=dest_path):
            if not args.revision and args.branch:
                fallback = "master" if args.branch == "main" else "main"
                print(f"Branch '{args.branch}' checkout failed, attempting fallback to '{fallback}'...")
                if not run_cmd(["git", "checkout", fallback], cwd=dest_path):
                    return 1
                args.branch = fallback
            else:
                return 1

        # Skip git pull if checking out a specific non-branch revision (like a commit hash)
        if not args.revision:
            if not run_cmd(["git", "pull", "origin", args.branch], cwd=dest_path):
                return 1
        else:
            print("Revision specified; skipping git pull to maintain exact target state.")
    else:
        dest_path.parent.mkdir(parents=True, exist_ok=True)
        if not clone_repo(repo_url, dest_path, args.branch, args.revision):
            print("fetch_threadx: error: all clone/revision attempts failed.", file=sys.stderr)
            return 1

    print("Successfully fetched/updated ThreadX.")
    return 0


if __name__ == "__main__":
    sys.exit(main())