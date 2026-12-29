#!/usr/bin/env python3
"""Read-only comparison of upstream vs fork PocketNT via the GitHub API.

Queries the GitHub API (through `gh api`, which handles authentication) to
compare the upstream repository (everettjf/PocketNT) with the fork
(ProSteve123GH/PocketNT): HEAD SHAs of main, the upstream latest release,
and whether the fork is behind / missing that release.

Prints a single JSON object to stdout. No files are written and no git
operations are performed. Always exits 0, even on API errors (which are
reported in an "errors" field).
"""
import json
import subprocess
import sys

UPSTREAM = "everettjf/PocketNT"
FORK = "ProSteve123GH/PocketNT"


def gh(path, jq=None):
    """Run `gh api` and return stdout; raise RuntimeError on non-zero exit."""
    cmd = ["gh", "api", path]
    if jq is not None:
        cmd += ["--jq", jq]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError((r.stderr or r.stdout).strip() or "gh api failed")
    return r.stdout


def main():
    result = {
        "upstream_head": None,
        "fork_head": None,
        "commits_behind": None,
        "upstream_release": None,
        "release_already_on_fork": None,
        "new_release": None,
    }
    errors = []

    try:
        result["upstream_head"] = gh(f"/repos/{UPSTREAM}/commits/main", ".sha").strip()
    except Exception as e:  # noqa: BLE001
        errors.append(f"upstream_head: {e}")

    try:
        result["fork_head"] = gh(f"/repos/{FORK}/commits/main", ".sha").strip()
    except Exception as e:  # noqa: BLE001
        errors.append(f"fork_head: {e}")

    upstream_release = None
    try:
        raw = gh(f"/repos/{UPSTREAM}/releases/latest")
        rel = json.loads(raw)
        assets = rel.get("assets") or []
        asset_name = assets[0].get("name") if assets and isinstance(assets[0], dict) else None
        upstream_release = {
            "tag": rel.get("tag_name"),
            "name": rel.get("name"),
            "body": rel.get("body"),
            "prerelease": rel.get("prerelease"),
            "asset_name": asset_name,
        }
        result["upstream_release"] = upstream_release
    except Exception as e:  # noqa: BLE001
        errors.append(f"upstream_release: {e}")

    fork_tags = []
    try:
        raw = gh(f"/repos/{FORK}/releases?per_page=50")
        data = json.loads(raw)
        if isinstance(data, list):
            fork_tags = [r.get("tag_name") for r in data if isinstance(r, dict)]
    except Exception as e:  # noqa: BLE001
        errors.append(f"fork_releases: {e}")

    try:
        if result["upstream_head"] is not None and result["fork_head"] is not None:
            result["commits_behind"] = result["upstream_head"] != result["fork_head"]
    except Exception as e:  # noqa: BLE001
        errors.append(f"commits_behind: {e}")

    try:
        if upstream_release is not None and upstream_release.get("tag") is not None:
            already = upstream_release["tag"] in fork_tags
            result["release_already_on_fork"] = already
            result["new_release"] = not already
    except Exception as e:  # noqa: BLE001
        errors.append(f"release_compare: {e}")

    if errors:
        result["errors"] = errors

    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:  # noqa: BLE001
        print(json.dumps({"error": str(e)}, ensure_ascii=False))
        sys.exit(0)
