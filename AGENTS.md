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
