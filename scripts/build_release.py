#!/usr/bin/env python3
"""Builds the APK via GitHub Actions on the fork and publishes a release.

Usage:
    python3 scripts/build_release.py v0.2.10

Takes the upstream release tag as the single command-line argument. Triggers
the fork's release.yml workflow (which builds the APK, fetches upstream's
release body, and creates the GitHub release with the APK attached), waits
for it to finish, then renames the release title to add (UPSTR) and verifies
the release exists with at least one asset.
"""
import json
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
UPSTREAM = "everettjf/PocketNT"
FORK = "ProSteve123GH/PocketNT"


def run(cmd):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)


def release_workflow_runs():
    """Latest release.yml runs on the fork (newest first), or [] on error."""
    r = run(["gh", "api", f"/repos/{FORK}/actions/workflows/release.yml/runs?per_page=5"])
    if r.returncode != 0:
        return []
    try:
        data = json.loads(r.stdout)
    except json.JSONDecodeError:
        return []
    return data.get("workflow_runs", []) if isinstance(data, dict) else []


def main():
    if len(sys.argv) < 2:
        print("Usage: python3 scripts/build_release.py <tag>  (e.g. v0.2.10)")
        return 1

    tag = sys.argv[1]
    version = tag.lstrip("v")

    try:
        # ensure fork's main is up to date (warn only)
        try:
            run(["git", "fetch", "origin", "main"])
            r1 = run(["git", "rev-parse", "HEAD"])
            r2 = run(["git", "rev-parse", "origin/main"])
            if r1.returncode == 0 and r2.returncode == 0 and r1.stdout.strip() != r2.stdout.strip():
                print("WARNING: local main differs from origin/main. The sync script should have been run first.")
        except Exception as e:  # noqa: BLE001
            print(f"WARNING: could not verify fork main currency: {e}")

        # delete any existing release for the tag so the workflow creates a fresh one
        run(["gh", "release", "delete", tag, "--yes", "-R", FORK])

        # try to enable the workflow (ignore errors)
        run(["gh", "workflow", "enable", "release.yml", "-R", FORK])

        # capture release.yml run ids that already exist before triggering
        pre_ids = {run_info.get("id") for run_info in release_workflow_runs()}

        # short sha for the run title (falls back to the fork's main HEAD)
        short_sha = ""
        r = run(["git", "rev-parse", "--short=7", "HEAD"])
        if r.returncode == 0 and r.stdout.strip():
            short_sha = r.stdout.strip()
        else:
            r = run(["gh", "api", f"/repos/{FORK}/commits/main", "--jq", ".sha[:7]"])
            if r.returncode == 0:
                short_sha = r.stdout.strip()

        # trigger the build
        trigger_cmd = ["gh", "workflow", "run", "release.yml", "-R", FORK, "--ref", "main", "-f", f"tag={tag}"]
        if short_sha:
            trigger_cmd += ["-f", f"short_sha={short_sha}"]
        r = run(trigger_cmd)
        if r.returncode != 0:
            print("ERROR: could not trigger workflow release.yml:")
            print((r.stderr or r.stdout).strip())
            print("Hint: check GitHub Actions settings on the fork (Settings -> Actions -> General) "
                  "and ensure workflows are enabled.")
            return 1

        # poll release.yml runs for completion (up to 45 minutes, every 30 seconds)
        deadline = time.time() + 45 * 60
        run_id = None
        completed = False
        time.sleep(10)
        while time.time() < deadline:
            try:
                new_runs = [run_info for run_info in release_workflow_runs()
                            if run_info.get("id") not in pre_ids
                            and run_info.get("event") == "workflow_dispatch"]
                new_runs.sort(key=lambda run_info: run_info.get("id") or 0)
                tagged = [run_info for run_info in new_runs
                          if tag in (run_info.get("display_title") or run_info.get("name") or "")]
                picked = (tagged or new_runs)[0] if new_runs else None
                if picked:
                    run_id = picked.get("id")
                    raw = run(["gh", "api", f"/repos/{FORK}/actions/runs/{run_id}"]).stdout
                    info = json.loads(raw)
                    status = info.get("status")
                    conclusion = info.get("conclusion")
                    if status == "completed":
                        if conclusion != "success":
                            print()
                            print(f"ERROR: workflow run {run_id} completed with conclusion: {conclusion}")
                            return 1
                        completed = True
                        break
                    print(".", end="", flush=True)
            except Exception as e:  # noqa: BLE001
                print(f"\nWARN: poll error: {e}")
            time.sleep(30)

        if not completed:
            print("\nERROR: timed out waiting for workflow run to complete.")
            return 1
        print()

        if run_id is None:
            print("ERROR: could not determine workflow run id.")
            return 1

        # rename release title to add (UPSTR)
        r = run(["gh", "release", "edit", tag, "-R", FORK, "--title", f"PocketNT {version} (UPSTR)"])
        if r.returncode != 0:
            print("ERROR: failed to rename release title:")
            print((r.stderr or r.stdout).strip())
            return 1

        # verify release exists and has at least one asset
        r = run(["gh", "api", f"/repos/{FORK}/releases/tags/{tag}", "--jq", ".assets | length"])
        asset_count = 0
        if r.returncode == 0 and r.stdout.strip().isdigit():
            asset_count = int(r.stdout.strip())
        if asset_count < 1:
            print(f"ERROR: release {tag} has no assets.")
            return 1

        r = run(["gh", "api", f"/repos/{FORK}/releases/tags/{tag}", "--jq", ".html_url"])
        url = r.stdout.strip() if r.returncode == 0 else ""
        print(f"Release published: PocketNT {version} (UPSTR) with {asset_count} asset(s)")
        if url:
            print(f"URL: {url}")
        return 0

    except Exception as e:  # noqa: BLE001
        print(f"ERROR: {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main())
