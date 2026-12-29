#!/usr/bin/env python3
"""Syncs the fork's main branch to upstream's main (fast-forward only).

Fetches upstream/main, then fast-forwards the current branch to it and pushes
to origin/main. If a fast-forward is not possible (the fork has diverged),
cleans up any in-progress merge, prints the divergent commits, and exits 1
so the caller can dispatch a resolver.
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def run(cmd):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)


def main():
    r = run(["git", "fetch", "upstream", "main"])
    if r.returncode != 0:
        print("ERROR: git fetch upstream main failed:")
        print((r.stderr or r.stdout).strip())
        return 1

    r = run(["git", "rev-parse", "upstream/main"])
    if r.returncode != 0:
        print("ERROR:", (r.stderr or r.stdout).strip())
        return 1
    upstream_sha = r.stdout.strip()

    r = run(["git", "rev-parse", "HEAD"])
    if r.returncode != 0:
        print("ERROR:", (r.stderr or r.stdout).strip())
        return 1
    head_sha = r.stdout.strip()

    if upstream_sha == head_sha:
        print("Already in sync.")
        return 0

    r = run(["git", "merge", "--ff-only", "upstream/main"])
    if r.returncode == 0:
        pr = run(["git", "push", "origin", "main"])
        if pr.returncode != 0:
            print("ERROR: git push origin main failed:")
            print((pr.stderr or pr.stdout).strip())
            return 1
        r2 = run(["git", "rev-parse", "HEAD"])
        new_sha = r2.stdout.strip() if r2.returncode == 0 else upstream_sha
        print(f"Synced successfully (fast-forward). New HEAD: {new_sha}")
        return 0

    run(["git", "merge", "--abort"])
    print("CONFLICT: Fork has diverged from upstream. Non-fast-forward merge required.")
    print("--- commits upstream has that we don't (HEAD..upstream/main) ---")
    r = run(["git", "log", "--oneline", "HEAD..upstream/main"])
    print((r.stdout or "").strip() or "(none)")
    print("--- commits we have that upstream doesn't (upstream/main..HEAD) ---")
    r = run(["git", "log", "--oneline", "upstream/main..HEAD"])
    print((r.stdout or "").strip() or "(none)")
    return 1


if __name__ == "__main__":
    sys.exit(main())
