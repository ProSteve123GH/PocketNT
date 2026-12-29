#!/usr/bin/env python3
"""Shared, append-only coordination log (handoff.md) for OpenCode sessions.

ORCHESTRATOR AGENTS ONLY. This tool is for Orchestrator-role sessions. Subagents
(Code Worker, Docs Writer, Debugger, Tester, etc.) must NOT call it; they report
to their parent orchestrator instead.

Manages file claims, open issues, and messages in /root/PocketNT/handoff.md
(gitignored). `status` prints a full auto-generated snapshot of repository
state, working tree, claim conflicts/unclaimed edits, claims, open issues, and
messages.

Commands:
    python3 scripts/handoff.py status
    python3 scripts/handoff.py claim <session-id> <file> [file...]
    python3 scripts/handoff.py release <session-id> [file...]
    python3 scripts/handoff.py say <session-id> <message>
    python3 scripts/handoff.py flag <session-id> "<description>" [file...]
    python3 scripts/handoff.py resolve <session-id> <issue-id>
    python3 scripts/handoff.py register <role> <session-id>

Run `python3 scripts/handoff.py --help` for details.
"""
import argparse
import contextlib
import fcntl
import os
import re
import subprocess
import sys
import tempfile
from datetime import datetime, timezone

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HANDOFF = os.path.join(ROOT, "handoff.md")
LOCK = os.path.join(ROOT, "handoff.lock")

DEFAULT_HEADER = (
    "# Session handoff\n"
    "\n"
    "Append-only coordination log for OpenCode sessions in /root/PocketNT.\n"
    "Orchestrator sessions only — subagents report to their orchestrator instead.\n"
    "Never commit this file (it is gitignored). Use `python3 scripts/handoff.py <cmd>`.\n"
    "Commands: status (full snapshot), claim, release, say, flag, resolve, register.\n"
)


def now_ts():
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def normalize(path):
    p = path.strip()
    while p.startswith("./"):
        p = p[2:]
    while p.startswith("/"):
        p = p[1:]
    return p


def default_content():
    return (
        DEFAULT_HEADER
        + "\n"
        + "## Active claims\n"
        + "\n"
        + "| Session | Files | Claimed at |\n"
        + "|---|---|---|\n"
        + "\n"
        + "## Open issues\n"
        + "\n"
        + "| ID | Status | Owner session | File(s) | Description |\n"
        + "|---|---|---|---|---|\n"
        + "\n"
        + "## Session registry\n"
        + "\n"
        + "| Role | Session ID | Last seen |\n"
        + "|---|---|---|\n"
        + "\n"
        + "## Messages\n"
        + "\n"
    )


def _section_indices(lines):
    claims_idx = issues_idx = registry_idx = msgs_idx = None
    for i, l in enumerate(lines):
        s = l.strip()
        if s == "## Active claims":
            claims_idx = i
        elif s == "## Open issues":
            issues_idx = i
        elif s == "## Session registry":
            registry_idx = i
        elif s == "## Messages":
            msgs_idx = i
    return claims_idx, issues_idx, registry_idx, msgs_idx


def _next_section_end(lines, start_idx, candidates):
    ends = [c for c in candidates if c is not None and c > start_idx]
    return min(ends) if ends else len(lines)


def _split_table_row(line):
    # split on unescaped pipes
    s = line.strip()
    if not s.startswith("|") or not s.endswith("|"):
        return None
    # remove outer pipes
    inner = s[1:-1]
    cells = []
    cur = ""
    i = 0
    n = len(inner)
    while i < n:
        ch = inner[i]
        if ch == "\\" and i + 1 < n and inner[i + 1] == "|":
            cur += "\\|"
            i += 2
            continue
        if ch == "|":
            cells.append(cur)
            cur = ""
            i += 1
            continue
        cur += ch
        i += 1
    cells.append(cur)
    return [c.strip() for c in cells]


def _unescape_pipe(s):
    return s.replace("\\|", "|")


def _escape_pipe(s):
    return s.replace("|", "\\|")


def parse(content):
    if content is None or content.strip() == "":
        content = default_content()
    lines = content.split("\n")
    claims_idx, issues_idx, registry_idx, msgs_idx = _section_indices(lines)

    # claims
    claims = []
    if claims_idx is not None:
        end = _next_section_end(lines, claims_idx, [issues_idx, registry_idx, msgs_idx])
        for l in lines[claims_idx + 1:end]:
            s = l.strip()
            if not s.startswith("|"):
                continue
            if re.match(r"\|\s*Session\s*\|", s):
                continue
            if re.match(r"\|\s*-+\s*\|", s):
                continue
            cells = _split_table_row(s)
            if not cells or len(cells) < 2:
                continue
            session = cells[0]
            files_field = cells[1]
            claimed_at = cells[2] if len(cells) > 2 else ""
            for token in files_field.split(","):
                t = token.strip().strip("`").strip()
                if t:
                    claims.append((session, t, claimed_at))

    # issues
    issues = []
    if issues_idx is not None:
        end = _next_section_end(lines, issues_idx, [registry_idx, msgs_idx])
        for l in lines[issues_idx + 1:end]:
            s = l.strip()
            if not s.startswith("|"):
                continue
            if re.match(r"\|\s*ID\s*\|", s):
                continue
            if re.match(r"\|\s*-+\s*\|", s):
                continue
            cells = _split_table_row(s)
            if not cells or len(cells) < 5:
                continue
            try:
                iid = int(cells[0])
            except ValueError:
                continue
            status = _unescape_pipe(cells[1])
            owner = _unescape_pipe(cells[2])
            files_field = cells[3]
            desc = _unescape_pipe(cells[4])
            # parse files list
            files = []
            for token in files_field.split(","):
                t = token.strip().strip("`").strip()
                if t and t != "-":
                    files.append(t)
            issues.append((iid, status, owner, files, desc))

    # registry
    registry = []
    if registry_idx is not None:
        end = _next_section_end(lines, registry_idx, [msgs_idx])
        for l in lines[registry_idx + 1:end]:
            s = l.strip()
            if not s.startswith("|"):
                continue
            if re.match(r"\|\s*Role\s*\|", s):
                continue
            if re.match(r"\|\s*-+\s*\|", s):
                continue
            cells = _split_table_row(s)
            if not cells or len(cells) < 3:
                continue
            role = _unescape_pipe(cells[0])
            session_id = _unescape_pipe(cells[1]).strip().strip("`").strip()
            last_seen = _unescape_pipe(cells[2])
            registry.append((role, session_id, last_seen))

    # messages
    messages = []
    if msgs_idx is not None:
        msgs_lines = lines[msgs_idx + 1:]
        current = None
        body = []
        for l in msgs_lines:
            if l.startswith("### "):
                if current is not None:
                    text = "\n".join(body).strip("\n")
                    messages.append((current[0], current[1], text))
                heading = l[4:].strip()
                if " — " in heading:
                    ts, sid = heading.split(" — ", 1)
                elif " - " in heading:
                    ts, sid = heading.split(" - ", 1)
                else:
                    parts = heading.split(None, 1)
                    ts = parts[0] if parts else ""
                    sid = parts[1] if len(parts) > 1 else ""
                current = (ts.strip(), sid.strip())
                body = []
            else:
                if current is not None:
                    body.append(l)
        if current is not None:
            text = "\n".join(body).strip("\n")
            messages.append((current[0], current[1], text))
    return claims, issues, registry, messages


def render(claims, issues, registry, messages):
    lines = []
    lines.append("# Session handoff")
    lines.append("")
    lines.append("Append-only coordination log for OpenCode sessions in /root/PocketNT.")
    lines.append("Orchestrator sessions only — subagents report to their orchestrator instead.")
    lines.append("Never commit this file (it is gitignored). Use `python3 scripts/handoff.py <cmd>`.")
    lines.append("Commands: status (full snapshot), claim, release, say, flag, resolve, register.")
    lines.append("")
    lines.append("## Active claims")
    lines.append("")
    lines.append("| Session | Files | Claimed at |")
    lines.append("|---|---|---|")
    for session, f, ts in claims:
        lines.append(f"| {session} | `{f}` | {ts} |")
    lines.append("")
    lines.append("## Open issues")
    lines.append("")
    lines.append("| ID | Status | Owner session | File(s) | Description |")
    lines.append("|---|---|---|---|---|")
    for iid, status, owner, files, desc in issues:
        if files:
            files_field = ", ".join(f"`{f}`" for f in files)
        else:
            files_field = "-"
        lines.append(
            f"| {iid} | {_escape_pipe(status)} | {_escape_pipe(owner)} | {files_field} | {_escape_pipe(desc)} |"
        )
    lines.append("")
    lines.append("## Session registry")
    lines.append("")
    lines.append("| Role | Session ID | Last seen |")
    lines.append("|---|---|---|")
    for role, session_id, last_seen in registry:
        lines.append(f"| {_escape_pipe(role)} | `{session_id}` | {last_seen} |")
    lines.append("")
    lines.append("## Messages")
    lines.append("")
    for ts, sid, text in messages:
        lines.append(f"### {ts} — {sid}")
        if text:
            lines.append(text)
        lines.append("")
    return "\n".join(lines) + "\n"


def read_state():
    if not os.path.exists(HANDOFF):
        return [], [], [], []
    with open(HANDOFF, "r", encoding="utf-8") as fh:
        content = fh.read()
    return parse(content)


def write_state(claims, issues, registry, messages):
    content = render(claims, issues, registry, messages)
    d = os.path.dirname(HANDOFF)
    os.makedirs(d, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=d)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as fh:
            fh.write(content)
        os.replace(tmp, HANDOFF)
    except Exception:
        try:
            os.remove(tmp)
        except OSError:
            pass
        raise


def _ensure_open_issues_section(content):
    # If content lacks ## Open issues, insert before ## Messages
    if "## Open issues" in content:
        return content
    lines = content.split("\n")
    msgs_idx = None
    for i, l in enumerate(lines):
        if l.strip() == "## Messages":
            msgs_idx = i
            break
    section = [
        "## Open issues",
        "",
        "| ID | Status | Owner session | File(s) | Description |",
        "|---|---|---|---|---|",
        "",
    ]
    if msgs_idx is None:
        lines = lines + [""] + section
    else:
        lines = lines[:msgs_idx] + section + lines[msgs_idx:]
    return "\n".join(lines)


def _ensure_session_registry_section(content):
    if "## Session registry" in content:
        return content
    lines = content.split("\n")
    msgs_idx = None
    for i, l in enumerate(lines):
        if l.strip() == "## Messages":
            msgs_idx = i
            break
    section = [
        "## Session registry",
        "",
        "| Role | Session ID | Last seen |",
        "|---|---|---|",
        "",
    ]
    if msgs_idx is None:
        lines = lines + [""] + section
    else:
        lines = lines[:msgs_idx] + section + lines[msgs_idx:]
    return "\n".join(lines)


@contextlib.contextmanager
def locked_state():
    fd = None
    try:
        fd = os.open(LOCK, os.O_CREAT | os.O_RDWR, 0o600)
    except OSError as e:
        print(f"Error: could not open lock file {LOCK}: {e}")
        sys.exit(1)
    try:
        try:
            fcntl.flock(fd, fcntl.LOCK_EX)
        except (OSError, IOError) as e:
            print(f"Error: could not acquire lock on {LOCK}: {e}")
            sys.exit(1)
        yield
    finally:
        if fd is not None:
            try:
                fcntl.flock(fd, fcntl.LOCK_UN)
            except Exception:
                pass
            try:
                os.close(fd)
            except Exception:
                pass


def cmd_claim(args):
    session = args.session
    files = [normalize(f) for f in args.files]
    seen = set()
    uniq = []
    for f in files:
        if f not in seen:
            seen.add(f)
            uniq.append(f)
    files = uniq

    with locked_state():
        claims, issues, registry, messages = read_state()

        conflicts = []
        for f in files:
            for (s, cf, ts) in claims:
                if cf == f and s != session:
                    conflicts.append((f, s))
        if conflicts:
            for f, other in conflicts:
                print(f"CONFLICT: {f} is claimed by {other}")
            sys.exit(1)

        existing = {(s, cf) for (s, cf, ts) in claims}
        now = now_ts()
        for f in files:
            if (session, f) in existing:
                continue
            claims.append((session, f, now))
            existing.add((session, f))
        write_state(claims, issues, registry, messages)
    print(f"Claimed {len(files)} file(s) for {session}")
    sys.exit(0)


def cmd_release(args):
    session = args.session
    files = [normalize(f) for f in args.files] if args.files else None
    fileset = set(files) if files else None

    with locked_state():
        claims, issues, registry, messages = read_state()
        new_claims = []
        removed = 0
        for (s, f, ts) in claims:
            if s == session:
                if fileset is None or f in fileset:
                    removed += 1
                    continue
            new_claims.append((s, f, ts))
        write_state(new_claims, issues, registry, messages)
    print(f"Released {removed} file(s) for {session}")
    sys.exit(0)


def cmd_say(args):
    session = args.session
    message = " ".join(args.message)
    with locked_state():
        claims, issues, registry, messages = read_state()
        messages.append((now_ts(), session, message))
        write_state(claims, issues, registry, messages)
    print("Message recorded")
    sys.exit(0)


def _git(args):
    try:
        out = subprocess.run(
            ["git"] + args, cwd=ROOT, capture_output=True, text=True, check=False
        )
        return out.stdout
    except Exception:
        return ""


def _dirty_files():
    out = _git(["status", "--short"])
    files = []
    for line in out.splitlines():
        if not line.strip():
            continue
        # format: XY filename  or XY orig -> new
        # remove status codes (first 2 chars + space)
        rest = line[2:].strip() if len(line) >= 3 else line.strip()
        if " -> " in rest:
            rest = rest.split(" -> ", 1)[1].strip()
        # unquote if needed
        if rest.startswith('"') and rest.endswith('"'):
            rest = rest[1:-1]
        if rest:
            files.append(rest)
    # dedup preserving order
    seen = set()
    uniq = []
    for f in files:
        if f not in seen:
            seen.add(f)
            uniq.append(f)
    return uniq


def _claimed_map(claims):
    # file -> list of sessions
    m = {}
    for session, f, ts in claims:
        m.setdefault(f, [])
        if session not in m[f]:
            m[f].append(session)
    return m


def cmd_status(args):
    claims, issues, registry, messages = read_state()

    # Repository state
    short_sha = _git(["rev-parse", "--short", "HEAD"]).strip()
    subject = _git(["log", "-1", "--format=%s"]).strip()
    branch = _git(["rev-parse", "--abbrev-ref", "HEAD"]).strip()
    full_hash = _git(["log", "-1", "--format=%H"]).strip()
    title = _git(["log", "-1", "--format=%s"]).strip()
    print("## Repository state")
    print(f"HEAD: {short_sha} {subject}")
    print(f"Branch: {branch}")
    # behind/ahead
    note = ""
    try:
        counts = _git(["rev-list", "--left-right", "--count", "origin/main...HEAD"]).strip()
        if counts:
            parts = counts.split()
            if len(parts) == 2:
                behind = int(parts[0])
                ahead = int(parts[1])
                if behind or ahead:
                    note = f" (working tree is {behind} behind, {ahead} ahead of origin/main)"
    except Exception:
        note = ""
    print(f"Recent commit: {full_hash} {title}{note}")
    print("")

    # Working tree
    print("## Working tree")
    status_out = _git(["status", "--short"])
    diff_stat = _git(["diff", "--stat"])
    print(status_out.rstrip("\n"))
    if diff_stat.strip():
        print(diff_stat.rstrip("\n"))
    print("")

    # Collision detector
    print("## Claim conflicts / unclaimed edits")
    dirty = _dirty_files()
    dirty_set = set(dirty)
    claimed_map = _claimed_map(claims)
    claimed_files = set(claimed_map.keys())

    unclaimed = [f for f in dirty if f not in claimed_files]
    no_changes = [f for f in claimed_files if f not in dirty_set]
    conflict_risk = [f for f in dirty if f in claimed_files]

    print("UNCLAIMED DIRTY FILES:")
    if unclaimed:
        for f in unclaimed:
            print(f"- {f}")
    else:
        print("(none)")
    print("CLAIMS WITH NO LOCAL CHANGES:")
    if no_changes:
        for f in sorted(no_changes):
            print(f"- {f}")
    else:
        print("(none)")
    print("CONFLICT RISK:")
    if conflict_risk:
        for f in conflict_risk:
            owners = ", ".join(claimed_map.get(f, []))
            print(f"- {f} (owner: {owners})")
    else:
        print("(none)")
    print("")

    # Active claims
    print("## Active claims")
    print("")
    print("| Session | Files | Claimed at |")
    print("|---|---|---|")
    for session, f, ts in claims:
        print(f"| {session} | `{f}` | {ts} |")
    print("")

    # Open issues
    print("## Open issues")
    open_issues = [i for i in issues]  # show all
    if not open_issues:
        print("(none)")
    else:
        print("| ID | Status | Owner session | File(s) | Description |")
        print("|---|---|---|---|---|")
        for iid, status, owner, files, desc in open_issues:
            if files:
                files_field = ", ".join(f"`{f}`" for f in files)
            else:
                files_field = "-"
            print(f"| {iid} | {status} | {owner} | {files_field} | {desc} |")
    print("")

    # Session registry
    print("## Session registry")
    if not registry:
        print("(none)")
    else:
        print("| Role | Session ID | Last seen |")
        print("|---|---|---|")
        for role, session_id, last_seen in registry:
            print(f"| {role} | `{session_id}` | {last_seen} |")
    print("")

    # Messages
    print("## Messages")
    print("")
    last = messages[-20:] if len(messages) > 20 else messages
    for ts, sid, text in last:
        print(f"### {ts} — {sid}")
        if text:
            print(text)
        print("")


def cmd_flag(args):
    session = args.session
    description = args.description
    files = [normalize(f) for f in args.files] if args.files else []

    with locked_state():
        # ensure open issues section exists in file
        if os.path.exists(HANDOFF):
            with open(HANDOFF, "r", encoding="utf-8") as fh:
                content = fh.read()
        else:
            content = default_content()
        content = _ensure_open_issues_section(content)
        content = _ensure_session_registry_section(content)
        d = os.path.dirname(HANDOFF)
        os.makedirs(d, exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=d)
        try:
            with os.fdopen(fd, "w", encoding="utf-8") as fh:
                fh.write(content)
            os.replace(tmp, HANDOFF)
        except Exception:
            try:
                os.remove(tmp)
            except OSError:
                pass
            raise

        claims, issues, registry, messages = read_state()
        next_id = (max((i[0] for i in issues), default=0) + 1)
        issues.append((next_id, "open", session, files, description))
        write_state(claims, issues, registry, messages)
    print(f"Flagged issue #{next_id} for {session}")
    sys.exit(0)


def cmd_resolve(args):
    session = args.session
    try:
        issue_id = int(args.issue_id)
    except ValueError:
        print(f"Error: invalid issue id {args.issue_id}")
        sys.exit(1)

    with locked_state():
        claims, issues, registry, messages = read_state()
        found = False
        new_issues = []
        for (iid, status, owner, files, desc) in issues:
            if iid == issue_id:
                found = True
                new_issues.append((iid, "resolved", owner, files, desc))
            else:
                new_issues.append((iid, status, owner, files, desc))
        if not found:
            print(f"Error: issue #{issue_id} not found")
            sys.exit(1)
        write_state(claims, new_issues, registry, messages)
    print(f"Resolved issue #{issue_id}")
    sys.exit(0)


def cmd_register(args):
    role = args.role
    session_id = args.session_id
    with locked_state():
        claims, issues, registry, messages = read_state()
        now = now_ts()
        matches = [
            i for i, (r, sid, ls) in enumerate(registry)
            if sid == session_id or r == role
        ]
        if matches:
            first = matches[0]
            registry[first] = (role, session_id, now)
            for i in sorted(matches[1:], reverse=True):
                del registry[i]
        else:
            registry.append((role, session_id, now))
        write_state(claims, issues, registry, messages)
    print(f"Registered {role} ({session_id})")
    sys.exit(0)


def main():
    parser = argparse.ArgumentParser(
        prog="python3 scripts/handoff.py",
        description=(
            "Shared coordination log for OpenCode sessions. "
            "ORCHESTRATOR AGENTS ONLY: subagents must not use this tool."
        ),
        epilog=(
            "Orchestrator agents only. Subagents (Code Worker, Docs Writer, Debugger, "
            "Tester, Code Reviewer, Architect) must not call this tool; they report to "
            "their parent orchestrator instead."
        ),
    )
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_claim = sub.add_parser("claim", help="Claim files for a session")
    p_claim.add_argument("session", help="Session id")
    p_claim.add_argument("files", nargs="+", help="Files to claim")
    p_claim.set_defaults(func=cmd_claim)

    p_release = sub.add_parser("release", help="Release claims for a session")
    p_release.add_argument("session", help="Session id")
    p_release.add_argument("files", nargs="*", help="Files to release (omit for all)")
    p_release.set_defaults(func=cmd_release)

    p_say = sub.add_parser("say", help="Record a message")
    p_say.add_argument("session", help="Session id")
    p_say.add_argument("message", nargs="+", help="Message text")
    p_say.set_defaults(func=cmd_say)

    p_status = sub.add_parser("status", help="Show full snapshot")
    p_status.set_defaults(func=cmd_status)

    p_flag = sub.add_parser("flag", help="Flag an open issue")
    p_flag.add_argument("session", help="Session id")
    p_flag.add_argument("description", help="Issue description")
    p_flag.add_argument("files", nargs="*", help="Related files")
    p_flag.set_defaults(func=cmd_flag)

    p_resolve = sub.add_parser("resolve", help="Resolve an issue")
    p_resolve.add_argument("session", help="Session id")
    p_resolve.add_argument("issue_id", help="Issue id")
    p_resolve.set_defaults(func=cmd_resolve)

    p_register = sub.add_parser("register", help="Register a session in the registry")
    p_register.add_argument("role", help="Role / session name")
    p_register.add_argument("session_id", help="Session id")
    p_register.set_defaults(func=cmd_register)

    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
