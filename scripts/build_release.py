#!/usr/bin/env python3
"""Builds the APK via GitHub Actions on the fork and publishes a release.

Usage:
    python3 scripts/build_release.py v0.2.10

Takes the upstream release tag as the single command-line argument. Fetches
the release body from upstream, triggers the fork's release.yml workflow, waits
for it to finish, downloads the PocketNT-{version} artifact, and creates a
matching release on the fork with the conventional (UPSTR) name and a 1:1
copy of upstream's release body.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
UPSTREAM = "everettjf/PocketNT"
FORK = "ProSteve123GH/PocketNT"


def run(cmd):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)


def main():
    if len(sys.argv) < 2:
        print("Usage: python3 scripts/build_release.py <tag>  (e.g. v0.2.10)")
        return 1

    tag = sys.argv[1]
    version = tag.lstrip("v")

    body_file = None
    build_dir = None
    dst_apk = None

    try:
        # 3. fetch upstream release body -> temp file
        r = run(["gh", "api", f"/repos/{UPSTREAM}/releases/tags/{tag}", "--jq", ".body"])
        if r.returncode != 0:
            raise RuntimeError((r.stderr or r.stdout).strip() or "failed to fetch upstream release body")
        tf = tempfile.NamedTemporaryFile(mode="w", delete=False, suffix=".md", encoding="utf-8")
        body_file = tf.name
        tf.write(r.stdout)
        tf.close()

        # 4. check if release already exists on fork
        r = run(["gh", "release", "view", tag, "-R", FORK])
        if r.returncode == 0:
            print(f"Release {tag} already exists on fork.")
            return 0

        # 5. ensure fork's main is up to date (warn only)
        try:
            run(["git", "fetch", "origin", "main"])
            r1 = run(["git", "rev-parse", "HEAD"])
            r2 = run(["git", "rev-parse", "origin/main"])
            if r1.returncode == 0 and r2.returncode == 0 and r1.stdout.strip() != r2.stdout.strip():
                print("WARNING: local main differs from origin/main. The sync script should have been run first.")
        except Exception as e:  # noqa: BLE001
            print(f"WARNING: could not verify fork main currency: {e}")

        # 6. try to enable the workflow (ignore errors)
        run(["gh", "workflow", "enable", "release.yml", "-R", FORK])

        # capture pre-trigger latest run id
        pre_id = None
        try:
            raw = run(["gh", "api", f"/repos/{FORK}/actions/runs?per_page=1"]).stdout
            data = json.loads(raw)
            runs = data.get("workflow_runs", []) if isinstance(data, dict) else []
            if runs:
                pre_id = runs[0].get("id")
        except Exception:  # noqa: BLE001
            pass

        # 7. trigger the build
        r = run(["gh", "workflow", "run", "release.yml", "-R", FORK, "--ref", "main", "-f", f"tag={tag}"])
        if r.returncode != 0:
            print("ERROR: could not trigger workflow release.yml:")
            print((r.stderr or r.stdout).strip())
            print("Hint: check GitHub Actions settings on the fork (Settings -> Actions -> General) "
                  "and ensure workflows are enabled.")
            return 1

        # 8. poll for completion (up to 45 minutes, every 30 seconds)
        deadline = time.time() + 45 * 60
        run_id = None
        completed = False
        time.sleep(10)
        while time.time() < deadline:
            try:
                raw = run(["gh", "api", f"/repos/{FORK}/actions/runs?per_page=1"]).stdout
                data = json.loads(raw)
                runs = data.get("workflow_runs", []) if isinstance(data, dict) else []
                if runs:
                    run_info = runs[0]
                    rid = run_info.get("id")
                    status = run_info.get("status")
                    conclusion = run_info.get("conclusion")
                    if pre_id is not None and rid == pre_id:
                        print(".", end="", flush=True)
                        time.sleep(30)
                        continue
                    run_id = rid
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

        # 9. download the artifact
        build_dir = f"/tmp/pnt-build-{version}"
        if os.path.exists(build_dir):
            shutil.rmtree(build_dir)
        r = run(["gh", "run", "download", str(run_id), "-R", FORK, "-n", f"PocketNT-{version}", "-D", build_dir])
        if r.returncode != 0:
            print("ERROR: failed to download artifact:")
            print((r.stderr or r.stdout).strip())
            return 1

        # 10. rename/copy to /tmp/PocketNT-{version}.apk
        src_apk = os.path.join(build_dir, f"PocketNT-{version}.apk")
        if not os.path.exists(src_apk):
            found = None
            for root, _dirs, files in os.walk(build_dir):
                for f in files:
                    if f.endswith(".apk"):
                        found = os.path.join(root, f)
                        break
                if found:
                    break
            if not found:
                print(f"ERROR: PocketNT.apk not found in {build_dir}")
                return 1
            src_apk = found
        dst_apk = f"/tmp/PocketNT-{version}.apk"
        shutil.copyfile(src_apk, dst_apk)

        # 11. create the release on the fork
        r = run([
            "gh", "release", "create", tag, dst_apk,
            "--target", "main",
            "--title", f"PocketNT {version} (UPSTR)",
            "--notes-file", body_file,
            "-R", FORK,
        ])
        if r.returncode != 0:
            print("ERROR: failed to create release:")
            print((r.stderr or r.stdout).strip())
            return 1

        # 12. success
        print(f"Release published: PocketNT {version} (UPSTR)")

        # clean up downloaded artifacts on success
        try:
            shutil.rmtree(build_dir)
        except OSError:
            pass
        try:
            os.remove(dst_apk)
        except OSError:
            pass
        build_dir = None
        dst_apk = None
        return 0

    except Exception as e:  # noqa: BLE001
        print(f"ERROR: {e}")
        return 1
    finally:
        if body_file:
            try:
                os.remove(body_file)
            except OSError:
                pass


if __name__ == "__main__":
    sys.exit(main())
