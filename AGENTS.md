# Rules for coding agents

Every commit made by an AI agent must attribute the agent in the commit message and as a co-author, to acknowledge and credit the use of agentic AI coding.

## Commit message format

Every commit message MUST include:

1. **In the message body** (after the normal description, as the last line before any trailers):
   ```
   🤖 Agent: {Role} - {Model Name} ({Provider Name}) <{provider email}>
   ```
   Where:
   - `{Role}` = the agent's role: Orchestrator, Code Worker, Debugger, Tester, Code Reviewer, Architect, or Docs Writer
   - `{Model Name}` = the model's display name (e.g. "GLM 5.2", "SubQ Savant 1.5")
   - `{Provider Name}` = the provider's display name (e.g. "Adaption", "FreeAI", "Nvidia", "OpenCode", "SubQ")
   - `{provider email}` = the email from the lookup table below

2. **As a git trailer** (after the 🤖 Agent line, separated by a blank line):
   ```
   Co-Authored-By: {Model Name} <{provider email}>
   ```
   GitHub renders this as a contributor beside the repo owner (e.g. "ProSteve123GH and GLM 5.2").

## Full example commit

```
Fix update checker to point to fork releases

Changed the REPO constant in Updates.java from everettjf to ProSteve123GH
so the app checks the fork for new versions instead of upstream.

🤖 Agent: Code Worker - GLM 5.2 (Adaption) <agents@adaptionlabs.ai>

Co-Authored-By: GLM 5.2 <agents@adaptionlabs.ai>
```

## Provider lookup table

| Provider ID | Provider Name | Email |
|---|---|---|
| `adaption` | Adaption | `agents@adaptionlabs.ai` |
| `freeai` | FreeAI | `agents@freeai.com` |
| `nvidia` | Nvidia | `agents@nvidia.com` |
| `opencode` | OpenCode | `agents@opencode.ai` |
| `subq` | SubQ | `agents@subq.ai` |

Note: These emails are noreply-style addresses. If the email isn't tied to a GitHub account, the contributor name shows as unlinked text (e.g. "GLM 5.2"). To make it a clickable profile link, associate the email with a GitHub account or replace with a GitHub noreply address.

## How to determine your provider and model

Each agent knows its own model reference as `providerID/modelID` (e.g. `adaption/glm-5.2`). To fill in the attribution:
- The **Provider ID** is the part before the `/` (e.g. `adaption`). Look it up in the table above to get the Provider Name and email.
- The **Model Name** is the model's display name. Capitalize it nicely (e.g. `glm-5.2` → "GLM 5.2", `subq-savant-1.5` → "SubQ Savant 1.5"). Replace hyphens with spaces, capitalize words.
- The **Role** is the agent type: Orchestrator, Code Worker, Debugger, Tester, Code Reviewer, Architect, or Docs Writer.

## Rules summary

- Every commit by an AI agent includes the `🤖 Agent:` line in the message body.
- Every commit by an AI agent includes a `Co-Authored-By:` trailer with the model name and provider email.
- The agent's role, model name, provider name, and email must all be accurate.
- The `🤖 Agent:` line goes in the message body, NOT in the commit title.
- The `Co-Authored-By:` trailer goes after the message body, separated by a blank line (standard git trailer format).
- Human commits (if any) do not need attribution.

## Session coordination

**Orchestrator agents only.** Subagents (Code Worker, Docs Writer, Debugger, Tester, Code
Reviewer, Architect) must not use this protocol or `tools.opencode.session.prompt` — they
report back to their parent orchestrator, which handles cross-session coordination.

When several Orchestrator sessions work in this repository at the same time, start with
`python3 scripts/handoff.py status` — it prints the current git state, working-tree changes,
unclaimed or conflicting edits, active claims, open issues, and messages. Before editing any
file, claim it with `python3 scripts/handoff.py claim <session-id> <file> ...`. A claim another
session holds fails with a conflict — coordinate before proceeding. When you are done, release
your claims with `python3 scripts/handoff.py release <session-id>` and leave a note with
`python3 scripts/handoff.py say <session-id> "<message>"`. To hand a bug or decision to another
session, use `python3 scripts/handoff.py flag <session-id> "<description>" [file...]` and
`python3 scripts/handoff.py resolve <session-id> <issue-id>` when it is fixed. Register your role and session ID with `python3 scripts/handoff.py register <role> <session-id>` so the session registry (Role | Session ID | Last seen) stays current.

`handoff.md` and `handoff.lock` are both gitignored — `handoff.lock` guards concurrent writes automatically (no action needed by sessions). Never commit `handoff.md`. If you know another Orchestrator
session's ID and need an immediate reply, send it a prompt with `tools.opencode.session.prompt`.

When a task is finished (or blocked), every Orchestrator session MUST send a final report to
`PocketNT-Fork-GENERAL` in BOTH places: post it with
`python3 scripts/handoff.py say <your-session-name> "<report>"`, and send the same report directly
with `tools.opencode.session.prompt({ sessionID: "ses_d3e53099effe4jSAkb7Yk349K2", text: "<report>" })`.
The report covers: task summary, changed files / commit or branch ref, verification commands and
actual outcomes, known gaps or unverified behaviour, and open questions. Report blockers to
GENERAL immediately with a concrete question.

## Build and hardware testing

This container is the OpenCode coordination server, not a build machine (uProot, limited RAM and
storage, old CPU). Do not treat missing local NDK, Zig, JDK, or attached devices as a project limit.

- **Build in CI:** GitHub Actions (`dev.yml`, `release.yml`, `*-test.yml`) has Android NDK 29,
  Zig 0.17, and JDK 21. Trigger a build there, not locally. If a CI build fails, gather the error
  with `gh run view <run-id> -R ProSteve123GH/PocketNT --log-failed`, fix the cause, push, and
  rebuild until green.
- **Test on real hardware:** the user has a Samsung Galaxy Tab A11+ tablet (1920x1200) and an
  Android/Google TV 14 Xenon G2K (1280x720) and is willing to test. Give the user a CI APK
  download link and concrete test steps, then use their results. Do not call a task done solely
  because it could not be tested here; hand off the device check instead.
- Never use an Android emulator.

## General rules

- **No binaries in git:** Never commit Windows `.exe`/`.dll` binaries; `scripts/check_tree.py` rejects MZ headers. All builds happen in GitHub Actions only.
- **Upgrade contract:** An app update over an old rootfs must launch into a working desktop with no manual steps. All installs must be idempotent for both updating users and fresh installs / rootfs replacement.
- **Display rules:** External resolution is authoritative; the main screen fits/contains with black bars allowed, never clip icons — applies to both Mirror and Extend modes.
- **No Android emulator:** Never use one.
- **Build in CI / test on real hardware:** Builds run in GitHub Actions (NDK 29, Zig 0.17, JDK 21); device verification on the user's Samsung Galaxy Tab A11+ and Android/Google TV 14 Xenon G2K.
- **Persistent-session delegation protocol:** The Orchestrator (`PocketNT-Fork-GENERAL`) delegates implementation, review, root-cause analysis, and testing to the persistent specialized sessions via `tools.opencode.session.prompt` + `scripts/handoff.py` — `PocketNT-Fork-FEATURES/FIX` (`ses_d3d91f058ffeBBUx2L5qlpKGcE`), `PocketNT-Fork-APPTESTER` (`ses_d3d8b8843ffebsaMZmPjSlQihI`), `PocketNT-Fork-AUTOSYNC` (`ses_d3de92a64ffd8RREZB07xclejl`). The Orchestrator handles coordination, decisions, `git push`, and reporting only.
- **Side-bar handle:** Always keep, enable, and show the floating center-left handle that opens Android's settings bar (Display, external screen, Mouse, sleep); never make the Android settings bar unreachable.
- **Wi-Fi / Bluetooth scope:** Status + toggles only (no full pairing UI), with graceful fallback to Android Settings when restricted APIs block the toggle.
