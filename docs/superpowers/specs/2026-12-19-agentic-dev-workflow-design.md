# Agentic development workflow — design

Date: 2026-12-19
Status: draft for approval
Repo: `gsdevme/fitbit-wifi-aria-relay` (public)

## Intent

`fitbit-wifi-aria-relay` will be built mostly by Claude agents. Before any
product code exists, the repository needs a development workflow in which
GitHub Issues and a GitHub Project are the source of truth for work, every
change is reconciled against that work, and releases and dependency updates
are automated. Product requirements for the relay itself arrive separately;
this design is deliberately language-neutral so it can be extended once the
stack is chosen.

The core idea is **reconciling work done with work outstanding**: at commit
time, check what is being committed against the active tasks; at merge time,
close the loop by closing issues and moving board cards.

## Goals

- Issues + a Project board manage features and the build-out.
- Every commit is checked against active work. Commits without an issue are
  allowed (odd, or very low-hanging fruit) but the check happens every time.
- Conventional Commits everywhere, enforced locally and on PRs.
- Automated releases (release-please) and dependency updates (Dependabot).
- Claude code review on PRs via GitHub Actions.
- Superpowers skills drive the agent workflow (brainstorm → plan → execute
  → review → finish).
- At each break between tasks, Claude enters plan mode so the human can clear
  context and approve the next step.

## Non-goals

- Product code and firmware design (a separate brainstorm → epic).
- The firmware CI build, release binaries, app-version wiring and submodule
  Dependabot — specified below but built as phase 1 of the firmware epic, once
  the project layout and IDF version are decided.
- Hard-blocking commits that lack an issue reference.

## Anti-goals

- A workflow that nags so much it gets bypassed (`--no-verify` as habit).
- Board state drifting from reality — the whole point is reconciliation.
- Hooks that only work for agents, or only for humans.

## Approaches considered

| | Approach | Trade-off |
|---|---|---|
| A | Git hooks + GitHub Actions only | Covers humans and agents equally, but a git hook can only print; it can't make an agent actually look at the board. |
| B | Claude Code hooks only | Richest reconciliation for agents; does nothing for manual commits. |
| **C** | **Layered: git hooks + Claude Code hooks + Actions** | **Chosen.** Most moving parts, but reconciles at both ends and covers both humans and agents. |

## Design

### Conventions

- Default branch `main`. Squash-merge only, with squash message = **PR title +
  PR body**. The PR title must be a Conventional Commit; a breaking change is
  declared with a `BREAKING CHANGE:` footer in the PR body so release-please
  sees it on `main`.
- **Agents never merge.** They open PRs and address review feedback; the human
  merges.
- Allowed types: `feat`, `fix`, `docs`, `style`, `refactor`, `perf`, `test`,
  `build`, `ci`, `revert`. **No `chore`.** Breaking changes via a
  `BREAKING CHANGE:` footer only, never `!`.
- Branch names: `<type>/<issue>-<slug>`, e.g. `feat/12-parse-aria-upload`.
  The issue number in the branch is the primary link between work and task.
- Commits reference their issue in the body/footer: `Refs #12`. PR bodies use
  `Closes #12` so GitHub links and closes on merge.

### Layer 1 — Git hooks (Lefthook)

Lefthook (single binary, language-neutral), config in `lefthook.yml`.

- `commit-msg`:
  - Validate the subject against the Conventional Commit rules above
    (shell regex; reject `chore` and `!`). **Blocks** on failure.
  - Issue tie-in: if the message has no `#N` reference, derive `N` from the
    branch name and append `Refs #N`. If neither exists, print a **warning**
    listing the user's open in-progress issues (via `gh`, skipped silently if
    `gh` is unavailable/offline) and allow the commit.
- `pre-push`: refuse direct pushes to `main`.

### Layer 2 — Claude Code hooks (`.claude/settings.json`)

Scripts in `.claude/hooks/`, using `gh` and `jq`.

- **SessionStart**: inject a summary of the Project board — In Progress,
  In Review and Ready items (number, title, assignee) — plus current branch and
  its linked issue. Every fresh context starts from outstanding work.
- **PreToolUse on `Bash(git commit*)`**: inject the active issues and the
  staged file list, and instruct Claude to (1) confirm which issue the commit
  belongs to and include `Refs #N`, or state why none applies; (2) note if the
  staged work completes, partially completes, or diverges from the issue, and
  update the issue (comment / checklist tick) accordingly. Non-blocking.
- **Stop**: if the session finished a task (commit made or PR opened since
  session start), remind Claude to reconcile the board and enter plan mode for
  the next task.

### Layer 3 — GitHub Actions

- `pr-lint.yml`: PR title is a valid Conventional Commit
  (`amannn/action-semantic-pull-request`, types restricted as above). Warn
  (label `no-linked-issue` + comment) if the PR body/branch links no issue.
- `claude-review.yml`: Claude code review on PR open/sync, plus `@claude`
  mentions (`anthropics/claude-code-action`). Needs `CLAUDE_CODE_OAUTH_TOKEN`
  or `ANTHROPIC_API_KEY` secret.
- `reconcile.yml`: on PR opened → move linked issues to **In Review**; on PR
  merged → linked issues closed (native `Closes #N`) and moved to **Done**;
  post a reconciliation comment on the PR listing issues closed, issues
  referenced but left open, and commits with no issue. Needs a `PROJECT_TOKEN`
  secret (PAT with `project` scope) because `GITHUB_TOKEN` cannot write to a
  user-owned Projects v2 board.
- `release-please.yml`: `release-type: simple` with manifest config; opens/
  maintains a release PR from Conventional Commits on `main`, tags and creates
  GitHub releases on merge.
- `.github/dependabot.yml`: `github-actions` ecosystem, weekly, commit prefix
  `ci(deps)`. Further ecosystems added with the stack.

### GitHub setup

- Repo `gsdevme/fitbit-wifi-aria-relay` already exists (public, empty; currently rebase-merge only). Add it as `origin` and push `main`.
- Repo settings: public, squash-merge only, squash message = PR title + body,
  delete branches on merge. Branch protection on `main`: PR required, **no
  approval count** (solo repo), required checks `pr-lint` and `gitleaks`
  (firmware `build` added in the firmware epic). Claude review is advisory.
- Claude runs this setup with `gh` (already authenticated with `repo`,
  `project`, `workflow`). Manual steps for the human, as a checklist: enable
  the Project's built-in workflows (web UI only) and add the secrets
  `PROJECT_TOKEN` and `CLAUDE_CODE_OAUTH_TOKEN`.
- Project (v2) "Aria Relay" with Status: Backlog, Ready, In Progress,
  In Review, Done. Built-in workflows: item added → Backlog; closed → Done.
- Labels: `type:feat`, `type:fix`, `type:docs`, `type:ci`, `epic`,
  `no-linked-issue`, `dependencies`.
- Issue templates: feature, bug, task (each with acceptance criteria and
  exit-criteria checklist). PR template with `Closes #`, summary, test plan.

### Agent workflow (`CLAUDE.md`)

Project `CLAUDE.md` documents the loop:

1. Pick a Ready issue (or create one); move to In Progress; branch
   `<type>/<N>-<slug>`.
2. Superpowers: brainstorming → writing-plans → subagent-driven-development /
   TDD → requesting-code-review → finishing-a-development-branch.
3. Commit with reconciliation (hooks do the checking).
4. Open PR with `Closes #N`; Claude review; address findings; the human
   squash-merges; reconcile.yml closes out.
5. **At each break between tasks, enter plan mode** so the human can clear
   context and approve the next plan.

Large multi-phase work uses an epic issue + phase issues (task-list links).

### Stack implications (ESP-IDF firmware for ESP32-C3)

Product requirements arrived: ESP-IDF firmware (C) for an ESP32-C3 Super
Mini, possibly based on `martin-ger/esp32_nat_router`. Firmware design is a
separate brainstorm; it becomes an epic + phase issues on the board. What the
workflow needs from it:

- **Secret scanning**: the firmware holds a Wi-Fi passphrase, MQTT
  credentials, BSSID and MAC allowlist. Add a `gitleaks` pre-commit hook
  (Lefthook) and a gitleaks job on PRs. Site config lives in an untracked file
  (e.g. `sdkconfig.local` / `site_config.h`) with a committed `.example`;
  `.gitignore` covers it from day one.
- **Built now:** gitleaks, `.gitignore` for site config, `CLAUDE.md` context.
  **Built in firmware phase 1:** everything else in this section.
- Whether the code is a GitHub fork, submodule or copy of
  `martin-ger/esp32_nat_router` is a firmware design decision. This repo is
  created fresh (not a GitHub fork) either way, so it stays independent.
- **CI build**: `build.yml` builds the firmware for `esp32c3` with
  `espressif/esp-idf-ci-action` (pinned IDF version) on every PR, using the
  example config. Required check on `main` once firmware exists.
- **Releases**: release-please stays `release-type: simple` (version in
  `version.txt`, also fed to the firmware's app version). On release, a job
  builds and attaches the firmware `.bin` files (bootloader, partition table,
  app, and a merged image) to the GitHub release.
- **Dependabot**: `github-actions` plus `gitsubmodule` if the upstream router
  is vendored as a submodule. ESP-IDF component manager deps aren't supported
  by Dependabot; the IDF version is pinned in CI and bumped deliberately.
- **Code review** context: `CLAUDE.md` notes the target (esp32c3, single core,
  400 KB SRAM), that secrets never enter the repo, and the hardware-only
  acceptance tests that agents cannot run (bench and install tests stay
  human-run checklists on the issues).

## Builder's discretion

- Exact shell implementation of hooks and regexes.
- Wording of injected context and reconciliation comments.
- Whether reconcile logic uses `gh` CLI in a script or `actions/github-script`.
