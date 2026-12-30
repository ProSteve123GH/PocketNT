# PocketNT Fork Sync & Release Automation

This document is the single source of truth for keeping the `ProSteve123GH/PocketNT` fork in sync with upstream `everettjf/PocketNT`, building APKs via GitHub Actions, and publishing releases. A new orchestrator session should read this file top-to-bottom and then execute the **Automation Setup** section.

## Overview

What this automates:

- Detecting new commits on upstream `main` and syncing the fork's `main` to match (fast-forward when possible).
- Detecting new upstream releases and rebuilding the APK on the fork via GitHub Actions.
- Publishing a fork release whose name, tag, filename, and body are 1:1 with upstream's, but with a `(UPSTR)` suffix on the release name and a DEBUG-signed APK (fork builds are debug-signed; upstream's are release-signed).

The cheap detection runs every 30 minutes with no LLM (a code-only automation). When it detects change, it sends a prompt back to this session, which runs the scripts and handles conflicts.

## Context

- **Project**: PocketNT — a user-mode NT kernel that runs Windows programs on Android.
- **Fork**: `ProSteve123GH/PocketNT` (remote `origin`).
- **Upstream**: `everettjf/PocketNT` (remote `upstream`).
- **Repo path**: `/root/PocketNT`
- **`gh` CLI**: authenticated as `ProSteve123GH` with scopes `repo`, `workflow`.
- **Remotes**: already configured — `origin` = fork, `upstream` = everettjf. Verify with `git remote -v`.

## Environment Constraints (CRITICAL)

This runs in a **Pterodactyl-managed Docker container under uProot/proot (x86_64 Linux)**. Not a VM, not real root.

- The orchestrator's shell is **READ-ONLY** except for: `git push`, `cw-model`, and `rm`/`rmdir`. All other writes — `git add`/`commit`/`merge`/`checkout`, package installs, file creation, redirections — are **BLOCKED** for the orchestrator.
- To perform writes (git merge, file edits, etc.), the orchestrator **MUST delegate to a `code-worker` subagent**.
- This container has **NO Android NDK, Zig, JDK, CMake, Ninja, or clang**. Builds CANNOT run locally. The APK is built via GitHub Actions on the fork.
- Available: `python3`, `node`, `npm`, `gh`, `git`, `bash`.
- GitHub DNS may need fixing: run `~/fix-github-hosts.sh` if `gh` or `git` fail with network errors.

## Scripts

Three Python scripts are expected under `scripts/`. Usage:

### 1. `scripts/upstream_check.py` — read-only check

Queries the GitHub API (via `gh api`) comparing upstream vs fork. Prints JSON with: `upstream_head`, `fork_head`, `commits_behind`, `upstream_release` (tag/name/body/asset_name), `release_already_on_fork`, `new_release`. No writes.

```
python3 scripts/upstream_check.py
```

### 2. `scripts/sync_fork.py` — sync fork main to upstream main

Runs `git fetch upstream main`, tries `git merge --ff-only upstream/main`, pushes to origin on success. If non-fast-forward (fork has diverged), runs `git merge --abort` and exits 1 with conflict info.

```
python3 scripts/sync_fork.py
```

Exit 0 = success, exit 1 = conflict (needs code-worker resolution).

### 3. `scripts/build_release.py` — build APK and publish release

Takes a tag as argument: `python3 scripts/build_release.py v0.2.10`. Triggers `release.yml` workflow on the fork with `-f tag={tag}`, polls for completion (45 min max), downloads the `PocketNT-{version}` artifact, renames to `PocketNT-{version}-Steve.apk`, creates a release with upstream's body and the `(UPSTR)` name suffix.

```
python3 scripts/build_release.py v0.2.10
```

### 4. `scripts/ci_test.sh` — CI test harness

CI test harness with verbose logging, memory monitoring and structured summaries. Used by the fork's test workflows (`arm64-test.yml`, `x64-test.yml`, `x86-test.yml`, `x86-x64-arm64-test.yml`). Not run locally in this environment.

## Automation Setup

Create one automation that runs the cheap check every 30 minutes with no model. Call `tools.automation.create` with:

- `name`: `"PocketNT upstream check"`
- `trigger`: `{ "type": "every", "every": "30 minutes" }`
- `action`: `{ "type": "code", "code": "<the JavaScript below>" }`

The JavaScript code (copy verbatim):

```javascript
const UPSTREAM = "everettjf/PocketNT";
const FORK = "ProSteve123GH/PocketNT";
const COOLDOWN_MS = 30 * 60 * 1000;

async function api(path) {
  const r = await fetch(`https://api.github.com${path}`, {
    headers: { "Accept": "application/vnd.github+json", "User-Agent": "pocketnt-upstream-check" }
  });
  if (!r.ok) return null;
  return r.json();
}

try {
  const [up, fork, upRel, forkRels] = await Promise.all([
    api(`/repos/${UPSTREAM}/commits/main`),
    api(`/repos/${FORK}/commits/main`),
    api(`/repos/${UPSTREAM}/releases/latest`),
    api(`/repos/${FORK}/releases?per_page=50`)
  ]);
  if (!up || !fork || !upRel || !forkRels) return;

  const newCommit = up.sha !== fork.sha;
  const forkRelTags = new Set(forkRels.map(r => r.tag_name));
  const newRelease = !forkRelTags.has(upRel.tag_name);

  const lastFiredSha = state?.last_fired_sha;
  const lastFireTime = state?.last_fire_time || 0;
  const now = Date.now();
  const inCooldown = (now - lastFireTime) < COOLDOWN_MS;

  if (!newCommit && !newRelease) {
    return { state: { last_fired_sha: up.sha, last_fire_time: lastFireTime } };
  }
  if (up.sha === lastFiredSha && inCooldown) return;

  const parts = [];
  if (newCommit) parts.push(`new commit ${up.sha.slice(0, 12)} (fork at ${fork.sha.slice(0, 12)})`);
  if (newRelease) parts.push(`new release ${upRel.tag_name}`);

  const version = upRel.tag_name.replace(/^v/, "");
  const tasks = [];
  if (newCommit) tasks.push(`python3 scripts/sync_fork.py`);
  if (newRelease) tasks.push(`python3 scripts/build_release.py ${upRel.tag_name}`);

  return {
    state: { last_fired_sha: up.sha, last_fire_time: now },
    send: {
      prompt: `[AUTOMATION] PocketNT upstream check: ${parts.join(", ")}.

Working dir: /root/PocketNT. See UPSTREAM_SYNC.md for full instructions.

Tasks (run in order — sync MUST complete before build):
${tasks.map((t, i) => `${i + 1}. ${t}`).join("\n")}

Release naming: "PocketNT ${version} (UPSTR)", filename "PocketNT-${version}-Steve.apk", body 1:1 from upstream.
If sync_fork.py exits 1 (conflict): dispatch a code-worker to resolve the merge.
  Fork-specific files to protect: Updates.java, strings.xml, scripts/*.py, .github/workflows/*.yml.
  After resolving, you run: git push origin main.
If you receive a duplicate prompt: check git log -1 and gh release view {tag} -R ${FORK} before proceeding.
If blocked or unsure, stop and report instead of spinning.`
    }
  };
} catch (e) {
  return;
}
```

The automation runs the check model-free (no LLM cost). When it detects a new commit or release, it sends a prompt back to the creating session, which then runs the scripts and handles conflicts.

## Conflict Resolution

When `sync_fork.py` exits 1 (non-fast-forward / conflict):

1. The orchestrator dispatches a `code-worker` subagent with the task: "Resolve the merge conflict in /root/PocketNT. Run `git merge upstream/main`, resolve conflicts in the affected files, commit the merge. Do not push — the orchestrator will push."
2. Fork-specific files to protect during merge conflicts:
   - `app/src/com/pocketnt/app/Updates.java` (REPO → fork)
   - `app/res/values/strings.xml` (app_name → "PocketNT (Steve)")
   - `scripts/upstream_check.py`, `scripts/sync_fork.py`, `scripts/build_release.py`, `scripts/ci_test.sh`
   - `.github/workflows/release.yml`, `dev.yml`, `gh-pages.yml`, `arm64-test.yml`, `x64-test.yml`, `x86-test.yml`, `x86-x64-arm64-test.yml`
3. After the code-worker reports success, the orchestrator runs `git push origin main` (push IS allowed for the orchestrator).
4. Then proceed with the build/release if needed.

## Release Naming Convention

- Release **NAME**: `PocketNT {version} (UPSTR)` — e.g., `PocketNT 0.2.10 (UPSTR)`. The `(UPSTR)` suffix marks it as a build from upstream code.
- Release **TAG**: same as upstream (e.g., `v0.2.10`).
- Release **FILENAME**: `PocketNT-{version}-Steve.apk` — e.g., `PocketNT-0.2.10-Steve.apk`.
- Release **BODY**: 1:1 copy from upstream's release (fetched via `gh api`).
- Version from tag: strip leading `v` → `v0.2.10` becomes `0.2.10`.

The `-Steve` suffix distinguishes the fork's release APKs from upstream's identically versioned `PocketNT-{version}.apk`, so the two can be told apart and installed side by side. `Updates.java` downloads `PocketNT-{version}-Steve.apk` from the fork's releases.

## Version Number Rule (from AGENTS.md)

No version number has a 4 in any of its parts. Where the next would be 4, skip to 5: `0.2.3` → `0.2.5`, `0.2.13` → `0.2.15`, `0.3.x` → `0.5.0`. Scripts use upstream's versions (which already follow this rule), so no special handling is needed.

## Fork CI setup

The fork does NOT use upstream's `build.yml` / `pages.yml`. It has its own workflows under `.github/workflows/`:

| Workflow | Purpose | Trigger | Runner |
|---|---|---|---|
| `release.yml` | Release APK build | `workflow_dispatch` with `tag` input | `ubuntu-24.04` |
| `dev.yml` | Dev APK build | push (any branch), PR, `workflow_dispatch` | `ubuntu-24.04` |
| `gh-pages.yml` | Build & deploy Docusaurus site to GitHub Pages | push to main (site/docs/workflow changes), `workflow_dispatch` | `ubuntu-24.04` |
| `arm64-test.yml` | ARM64 program tests | `workflow_dispatch` (triggered by dev.yml) | `ubuntu-24.04-arm` |
| `x64-test.yml` | x64 program tests (via Prism) | `workflow_dispatch` (triggered by dev.yml) | `ubuntu-24.04-arm` |
| `x86-test.yml` | x86 program tests (via WOW64) | `workflow_dispatch` (triggered by dev.yml) | `ubuntu-24.04-arm` |
| `x86-x64-arm64-test.yml` | Cross-arch test (all 3 sequentially) | `workflow_dispatch` (triggered by dev.yml) | `ubuntu-24.04-arm` |
| `images.yml` | (unchanged from upstream) Weekly Windows image check | schedule | `ubuntu-24.04` |
| `issues.yml` | (unchanged from upstream) Issue title validation | schedule/issues | `ubuntu-24.04` |

### Signing

A shared PKCS12 keystore (RSA 4096, valid 100 years) stored as GitHub secrets:
- `POCKETNT_KEYSTORE_B64` (base64-encoded keystore)
- `POCKETNT_KS_PASS` (password)
- `POCKETNT_KEYSTORE_ALIAS` (`pocketnt`)

Used for BOTH release and dev builds (same key, not separate). The APK is debug-signed (not release-signed like upstream — the release-signing key is the upstream maintainer's).

### Package name

`com.pocketnt.app.steve` — set via `POCKETNT_APP_ID` env var in CI. The Java package stays `com.pocketnt.app` (so R class and imports work); only the manifest package is renamed at build time via `--rename-manifest-package`. This makes the fork's app installable alongside the upstream app.

### App name

`app/res/values/strings.xml`: `app_name` is `PocketNT (Steve)`.

### CI naming conventions

**Dev build:**
- Run title: `PocketNT Dev APK • {branch} • {short_sha} • {build_number}`
- Artifact filename: `PocketNT-Dev-{run_number}.apk`
- Artifact name: `PocketNT-Dev-{run_number}` (APK) + `pnt-dev-build` (build artifacts for tests, 7-day retention)
- Build summary: includes branch, commit SHA + subject + body, build number, app ID, app name, signature type

**Release build:**
- Run title: `PocketNT Release APK • {branch} • {short_sha} • {version}`
- Artifact filename: `PocketNT-{version}-Steve.apk`
- Artifact name: `PocketNT-{version}`
- Build summary: clean — version, tag, commit, build number, app ID, app name (no commit body)

**Test builds:**
- Run title: `Program Test ({arch}) • {branch} • {short_dev_sha}/{dev_run_number} • {program}`
  - arch = arm64 / x64 / x86 / x86/x64/arm64
- Artifact: `test-logs-{arch}-{android}-{program}` containing logs, screenshots, memory data (7-day retention)
- Matrix: Android 16 (newer kernel), Android 13 (older kernel, `OLD_LINUX=1`), Android 10 (old kernel, `OLD_LINUX=1 OLD_CPU=1`)
- Test harness: `scripts/ci_test.sh` — verbose logging, memory monitoring, structured summaries

### Build Approach

- The repo has `.github/workflows/release.yml` which builds the APK (as artifact `PocketNT-{version}`) via `workflow_dispatch` with a `tag` input.
- On the fork, workflows may need to be enabled first (GitHub disables workflows on forks by default). Check with `gh workflow list -R ProSteve123GH/PocketNT`. If empty, the first `gh workflow run` should register them.
- The build takes ~30 minutes. `build_release.py` polls for completion (up to 45 min).
- The built APK is DEBUG-signed (not release-signed like upstream's). The release name and release body are 1:1 with upstream, but the APK filename now carries a `-Steve` suffix and the binary will differ.

## Duplicate Prompt Handling

If the automation sends a prompt while a previous sync/build is still in progress:

- Check `git log --oneline -1` to see if the fork is already at the upstream HEAD.
- Check `gh release view {tag} -R ProSteve123GH/PocketNT` to see if the release already exists.
- If work is already done, skip and stay quiet.

## Workflow Summary (step-by-step)

When a new commit or release is detected:

0. Run `python3 scripts/handoff.py status` and claim any files you are about to edit (Orchestrator only).
1. Automation fires (model-free), sends a prompt to this session.
2. Orchestrator runs `python3 scripts/sync_fork.py` if a new commit was detected.
   - On exit 0: done, continue.
   - On exit 1: dispatch code-worker to resolve merge, then `git push origin main`.
3. Orchestrator runs `python3 scripts/build_release.py {tag}` if a new release was detected.
4. Handle duplicate prompts by checking current state before acting.
5. If blocked or unsure, stop and report instead of spinning.

## Session Coordination

**Orchestrator-only.** Subagents (Code Worker, Docs Writer, Debugger, Tester, Code Reviewer,
Architect) must not call `handoff.py` or `tools.opencode.session.prompt`; they report to their
parent orchestrator, which handles cross-session coordination.

Other Orchestrator sessions may be working in `/root/PocketNT` at the same time. At the start
of a run, check `python3 scripts/handoff.py status` and claim any files you are about to edit
with `python3 scripts/handoff.py claim <session-id> <file> ...`. Release claims with
`python3 scripts/handoff.py release <session-id>` and leave notes with
`python3 scripts/handoff.py say <session-id> "<message>"`. `handoff.md` is gitignored — never
commit it. Note that `status` is a full snapshot (git state plus unclaimed/conflicting edits and
open issues), and `flag`/`resolve` track bugs/decisions between Orchestrator sessions. Register your role and session ID with `python3 scripts/handoff.py register <role> <session-id>` so the session registry (Role | Session ID | Last seen) stays current. `handoff.py` now uses `flock` (`handoff.lock`) to guard concurrent writes, so updates are safe. On task completion or blocker, send the final report to `PocketNT-Fork-GENERAL` in both `handoff.md` (`say`) and directly via `tools.opencode.session.prompt` to `ses_d3e53099effe4jSAkb7Yk349K2`, including changed files, verification outcomes, known gaps, and open questions.

## Build and hardware testing

Builds run in GitHub Actions (`dev.yml`, `release.yml`, `*-test.yml`) with Android NDK 29, Zig 0.17,
and JDK 21 on `ubuntu-24.04` / `ubuntu-24.04-arm`. There is no local toolchain in this container,
so never try to build here. On a CI failure, gather the failing step with
`gh run view <run-id> -R ProSteve123GH/PocketNT --log-failed`, fix the cause, push, and rebuild
until green.

Real-device verification is done by the user on a Samsung Galaxy Tab A11+ (1920x1200) and an
Android/Google TV 14 Xenon G2K (1280x720). When a change needs on-device testing, provide a CI APK
download link plus concrete step-by-step test instructions, then incorporate the user's results.
Do not stop at "unverified here" — hand off the device check instead. Never use an Android emulator.

## Troubleshooting

- **DNS/hosts**: Run `~/fix-github-hosts.sh` if `gh` or `git` fail with network errors.
- **Workflow not registered**: Check with `gh workflow list -R ProSteve123GH/PocketNT`. If empty, the first `gh workflow run` should register them.
- **Build timeout**: `build_release.py` polls up to 45 min; the workflow itself has a 30-min timeout. If it times out, inspect the run with `gh run list -R ProSteve123GH/PocketNT`.
- **Read-only shell**: Remember only `git push`, `cw-model`, and `rm`/`rmdir` are writable for the orchestrator. All other writes require a code-worker.
