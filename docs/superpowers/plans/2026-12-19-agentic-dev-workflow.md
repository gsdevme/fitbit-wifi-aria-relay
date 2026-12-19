# Agentic Development Workflow Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Stand up the layered issue-reconciliation workflow (git hooks + Claude Code hooks + GitHub Actions), release-please, Dependabot and Claude review in `gsdevme/fitbit-wifi-aria-relay`.

**Architecture:** Shell scripts do all logic and are unit-tested with bats. A shared library (`scripts/lib/board.sh`) answers "which issue is this?" and "what is active on the board?" for git hooks, Claude Code hooks and CI alike. GitHub setup is an idempotent `gh` script. This work is itself tracked as issue #1 and lands via PR, dogfooding the workflow.

**Tech Stack:** bash, jq, `gh` CLI, bats, shellcheck, actionlint, Lefthook, gitleaks, GitHub Actions (`amannn/action-semantic-pull-request`, `gitleaks/gitleaks-action`, `anthropics/claude-code-action`, `googleapis/release-please-action`), Projects v2.

**Spec:** `docs/superpowers/specs/2026-12-19-agentic-dev-workflow-design.md`

## Global Constraints

- Commit types: `feat fix docs style refactor perf test build ci revert`. `chore` rejected. `!` after type/scope rejected; breaking changes only via `BREAKING CHANGE:` footer.
- Subject ≤ 72 chars, imperative, no trailing period.
- Branch pattern: `<type>/<issue>-<slug>`, e.g. `feat/12-parse-aria-upload`.
- Commit issue reference form: `Refs #N`. PR body form: `Closes #N`.
- Missing issue reference → warn, never block. Bad Conventional Commit → block.
- Board Status options, in order: `Backlog`, `Ready`, `In Progress`, `In Review`, `Done`. Project title: `Aria Relay`, owner `gsdevme`.
- Labels: `type:feat`, `type:fix`, `type:docs`, `type:ci`, `epic`, `no-linked-issue`, `dependencies`.
- Repo: squash-merge only; squash title = PR title, squash message = PR body; delete branch on merge.
- Branch protection on `main`: PR required, 0 approvals, required checks `pr-lint`, `gitleaks`, `ci`. Agents never merge.
- Secrets: `PROJECT_TOKEN` (PAT, `project` scope), `CLAUDE_CODE_OAUTH_TOKEN`. Neither is ever committed.
- release-please: `release-type: simple`, version file `version.txt`, starting `0.0.0`.
- Dependabot: `github-actions`, weekly, commit prefix `ci(deps)`, label `dependencies`.
- Pin every third-party Action to a full commit SHA with the version in a trailing comment.
- All hook scripts must degrade silently (exit 0, no output) when `gh` is missing, unauthenticated or offline — except the Conventional Commit check, which is pure local.
- Code comments: doc block at top of each script/function; no narrating inline comments (YAML may be commented generously).

## Review Focus

1. **Offline / no `gh` auth** — commit must still succeed with only the format check. Test: `commit-msg passes valid message when gh is absent` (Task 3).
2. **Merge, revert and fixup commits** — `Merge branch…`, `Revert "…"`, `fixup! …`, `squash! …` must not be blocked. Test: `commit-msg allows git-generated messages` (Task 3).
3. **Message already carries a reference** (`#12`, `Closes #12`, `gsdevme/repo#12`) — no duplicate `Refs` appended. Test: `commit-msg does not append when reference exists` (Task 3).
4. **Non-commit Bash commands containing "commit"** (`git log --grep commit`, `echo "git commit"`) must not trigger reconciliation. Test: `pre-commit hook ignores non-commit commands` (Task 4).
5. **Stop hook loop** — reminder fires at most once per new HEAD and never when `stop_hook_active` is true. Test: `stop hook fires once per HEAD` (Task 4).

---

### File structure

| Path | Responsibility |
|---|---|
| `scripts/lib/board.sh` | `issue_from_branch`, `issue_refs_in`, `active_issues` (shared) |
| `scripts/git-hooks/commit-msg.sh` | format check + `Refs #N` append + warning |
| `scripts/git-hooks/pre-push.sh` | refuse push to `main` |
| `lefthook.yml` | wires commit-msg, pre-push, gitleaks pre-commit |
| `.claude/settings.json` | registers Claude Code hooks |
| `.claude/hooks/session-start.sh` | board summary into context |
| `.claude/hooks/pre-commit-reconcile.sh` | reconcile prompt before `git commit` |
| `.claude/hooks/stop-reconcile.sh` | end-of-task reconcile + plan-mode reminder |
| `scripts/ci/reconcile.sh` | PR open/merge board moves + reconciliation comment |
| `scripts/setup-github.sh` | idempotent repo/labels/project/protection setup |
| `.github/project.env` | `PROJECT_OWNER`, `PROJECT_NUMBER` (non-secret, committed) |
| `.github/workflows/{pr-lint,gitleaks,ci,claude-review,reconcile,release-please}.yml` | Actions |
| `.github/dependabot.yml`, `.github/ISSUE_TEMPLATE/*.yml`, `.github/pull_request_template.md` | GitHub config |
| `release-please-config.json`, `.release-please-manifest.json`, `version.txt` | releases |
| `tests/*.bats`, `tests/helpers.bash` | bats tests; `helpers.bash` puts a stub `gh` on `PATH` driven by `GH_STUB_*` env vars |
| `CLAUDE.md`, `README.md`, `docs/setup-checklist.md`, `.gitignore` | docs/config |

---

### Task 1: Bootstrap repo, GitHub settings, project and tracking issue

**Files:**
- Create: `.gitignore`, `README.md`, `version.txt`, `scripts/setup-github.sh`, `.github/project.env`

**Interfaces:**
- Produces: `.github/project.env` with `PROJECT_OWNER=gsdevme` and `PROJECT_NUMBER=<n>`; issue #1; branch `ci/1-agentic-workflow`.

- [ ] **Step 1:** `.gitignore` covers `sdkconfig`, `sdkconfig.old`, `sdkconfig.local`, `**/site_config.h`, `build/`, `managed_components/`, `.env*`, `.claude/settings.local.json`, `.DS_Store`. `version.txt` contains `0.0.0`. `README.md`: one paragraph on the project and a link to the design spec.
- [ ] **Step 2:** Commit `build: add repository baseline` and push: `git push -u origin main`. Expected: `main` exists on GitHub.
- [ ] **Step 3:** Write `scripts/setup-github.sh` with subcommands `settings`, `labels`, `project`, `protect` (and `all` = first three). Each is idempotent:
  - `settings`: `gh repo edit --enable-squash-merge --enable-merge-commit=false --enable-rebase-merge=false --delete-branch-on-merge`, then `gh api -X PATCH repos/{owner}/{repo} -f squash_merge_commit_title=PR_TITLE -f squash_merge_commit_message=PR_BODY`.
  - `labels`: `gh label create <name> --force` for every label in Global Constraints.
  - `project`: find project titled `Aria Relay` (`gh project list --owner gsdevme --format json`) or create it; set the built-in Status field's options to the five in order via GraphQL `updateProjectV2Field`; `gh project link <n> --owner gsdevme --repo gsdevme/fitbit-wifi-aria-relay`; write `.github/project.env`.
  - `protect`: create/update a repository ruleset named `main-protection` on `~DEFAULT_BRANCH` via `gh api repos/{owner}/{repo}/rulesets`: `pull_request` rule (0 approvals), `required_status_checks` for `pr-lint`, `gitleaks`, `ci`; `non_fast_forward`; `deletion`.
- [ ] **Step 4:** Run `shellcheck scripts/setup-github.sh` → no findings. Run `scripts/setup-github.sh all` twice → second run succeeds with no changes. Verify: `gh repo view --json squashMergeAllowed,rebaseMergeAllowed,mergeCommitAllowed,deleteBranchOnMerge` shows `true,false,false,true`; `gh label list` shows all seven; `gh project field-list <n> --owner gsdevme --format json` shows the five Status options.
- [ ] **Step 5:** Create issue #1 "Set up agentic development workflow" (label `type:ci`, body: link to spec + this plan, checklist of Tasks 2–8), add it to the project with Status `In Progress`, create branch `ci/1-agentic-workflow`.
- [ ] **Step 6:** Commit `ci: add idempotent GitHub setup script` with `Refs #1`.

### Task 2: bats harness and shared board library

**Files:**
- Create: `scripts/lib/board.sh`, `tests/helpers.bash`, `tests/board.bats`

**Interfaces:**
- Produces (source `scripts/lib/board.sh`):
  - `issue_from_branch <branch>` → prints `N` or nothing; exit 0.
  - `issue_refs_in <text>` → prints each referenced issue number on its own line (matches `#N`, `owner/repo#N`, `Closes|Fixes|Resolves|Refs #N`, case-insensitive).
  - `active_issues` → prints lines `#N<TAB>Status<TAB>Title` for board items with Status `Ready`, `In Progress` or `In Review`, reading `.github/project.env`; falls back to `gh issue list --state open --assignee @me` (Status column `open`); prints nothing and exits 0 if `gh` is unavailable or fails.
  - `tests/helpers.bash`: `setup_gh_stub` puts a fake `gh` first on `PATH` that echoes `$GH_STUB_OUTPUT` and exits `$GH_STUB_EXIT` (default 0); `remove_gh` makes `gh` resolve to nothing.

- [ ] **Step 1: Write failing tests** in `tests/board.bats`:
  - `issue_from_branch feat/12-parse-aria-upload` → `12`; `ci/1-agentic-workflow` → `1`; `main` → empty; `feat/no-number` → empty.
  - `issue_refs_in $'fix: x\n\nRefs #12'` → `12`; `"Closes gsdevme/fitbit-wifi-aria-relay#7"` → `7`; `"see #3 and #4"` → `3` then `4`; `"no refs"` → empty.
  - `active_issues` with `remove_gh` → empty output, status 0; with `GH_STUB_EXIT=1` → empty, status 0; with `GH_STUB_OUTPUT` set to a fixture `gh project item-list --format json` payload containing one `In Progress` and one `Done` item → only the `In Progress` line.
- [ ] **Step 2:** `bats tests/board.bats` → FAIL (functions not defined).
- [ ] **Step 3:** Implement `scripts/lib/board.sh`.
- [ ] **Step 4:** `bats tests/board.bats` → PASS; `shellcheck scripts/lib/board.sh` → clean.
- [ ] **Step 5:** Commit `test: add board library with bats harness` (`Refs #1`).

### Task 3: Git hooks via Lefthook (commit-msg, pre-push, gitleaks)

**Files:**
- Create: `scripts/git-hooks/commit-msg.sh`, `scripts/git-hooks/pre-push.sh`, `lefthook.yml`, `tests/commit-msg.bats`, `tests/pre-push.bats`

**Interfaces:**
- Consumes: `issue_from_branch`, `issue_refs_in`, `active_issues` (Task 2).
- Produces: `commit-msg.sh <msg-file>` — exit 1 with an explanation on a bad subject; otherwise may append `\n\nRefs #N` to the file; prints warning to stderr when no issue found. Branch is read from `git rev-parse --abbrev-ref HEAD`, overridable with `HOOK_BRANCH` env for tests. `pre-push.sh` reads git's pre-push stdin and exits 1 if any remote ref is `refs/heads/main`.

- [ ] **Step 1: Write failing tests** in `tests/commit-msg.bats` (each writes a temp msg file):
  - accepts `feat(auth): add refresh-token rotation`; accepts `fix: handle empty response`.
  - rejects `chore: bump deps` (stderr mentions `chore`); rejects `feat!: drop api`; rejects `Added stuff`; rejects a 73-char subject; rejects subject ending in `.`.
  - `commit-msg allows git-generated messages`: `Merge branch 'x'`, `Revert "feat: x"`, `fixup! feat: x`, `squash! feat: x` all exit 0 unchanged.
  - `HOOK_BRANCH=feat/12-x` + no ref → file ends with `Refs #12`.
  - `commit-msg does not append when reference exists`: `HOOK_BRANCH=feat/12-x` + body `Closes #12` → file unchanged; body `Refs #9` → unchanged.
  - `HOOK_BRANCH=main` + no ref + stub `active_issues` output → exit 0, stderr contains `no linked issue` and the stub issue line.
  - `commit-msg passes valid message when gh is absent`: `remove_gh`, `HOOK_BRANCH=main` → exit 0.
  - message lines starting with `#` (git comments) are ignored when finding the subject.
- [ ] **Step 2:** `tests/pre-push.bats`: stdin `refs/heads/x <sha> refs/heads/main <sha>` → exit 1; `... refs/heads/feat/1-x ...` → exit 0.
- [ ] **Step 3:** Run both → FAIL.
- [ ] **Step 4:** Implement both scripts. `lefthook.yml`: `commit-msg` runs `scripts/git-hooks/commit-msg.sh {1}`; `pre-push` runs `scripts/git-hooks/pre-push.sh` with `use_stdin: true`; `pre-commit` runs `gitleaks git --staged --redact --no-banner` (comment each key).
- [ ] **Step 5:** Run both → PASS; shellcheck clean.
- [ ] **Step 6:** `brew install lefthook gitleaks && lefthook install`. Manual check: `git commit --allow-empty -m "chore: x"` is rejected; `git commit --allow-empty -m "test: verify hook"` succeeds and `git log -1` ends with `Refs #1`; then `git reset --soft HEAD~1`.
- [ ] **Step 7:** Commit `build: add lefthook git hooks for commit format and issue refs` (`Refs #1`).

### Task 4: Claude Code hooks

**Files:**
- Create: `.claude/settings.json`, `.claude/hooks/session-start.sh`, `.claude/hooks/pre-commit-reconcile.sh`, `.claude/hooks/stop-reconcile.sh`, `tests/claude-hooks.bats`

**Interfaces:**
- Consumes: `active_issues`, `issue_from_branch` (Task 2).
- Produces: each script reads hook JSON on stdin and writes hook JSON on stdout. Before implementing, confirm the current hook input/output schema for `SessionStart`, `PreToolUse` (`hookSpecificOutput.additionalContext`) and `Stop` (`decision: "block"`, `reason`, `stop_hook_active`) against the Claude Code hooks docs (ask a `claude-code-guide` agent).

- [ ] **Step 1: Write failing tests** in `tests/claude-hooks.bats`:
  - `session-start` with stub board output and `HOOK_BRANCH=feat/12-x` → stdout JSON whose `hookSpecificOutput.additionalContext` contains `#12`, the stub item line and `In Progress`; with `remove_gh` → valid JSON, context still contains the branch, no error.
  - `pre-commit-reconcile` with `{"tool_input":{"command":"git commit -m \"feat: x\""}}` → `additionalContext` contains `Refs #`, an instruction to comment on / tick the issue checklist when the work completes, partially completes or diverges from it, the active issue lines and the output of `git diff --cached --name-only` (temp repo fixture).
  - `pre-commit hook ignores non-commit commands`: `git log --grep commit`, `echo "git commit"`, `git commit-tree` → empty stdout, exit 0. `git -C x commit -m y` and `cd a && git commit` → triggers.
  - `stop hook fires once per HEAD`: temp repo with a commit made after a recorded session-start HEAD → first call outputs `{"decision":"block",...}` with reason mentioning reconciling the board and entering plan mode; second call with same HEAD → empty; input with `"stop_hook_active":true` → empty. State file: `$(git rev-parse --git-dir)/claude-reconcile-<session_id>` (session-start writes the starting HEAD there).
- [ ] **Step 2:** `bats tests/claude-hooks.bats` → FAIL.
- [ ] **Step 3:** Implement scripts; `.claude/settings.json` registers `SessionStart` → `session-start.sh`, `PreToolUse` matcher `Bash` → `pre-commit-reconcile.sh`, `Stop` → `stop-reconcile.sh`, all via `"$CLAUDE_PROJECT_DIR"/.claude/hooks/...`. All hooks non-blocking except the one-shot Stop reminder.
- [ ] **Step 4:** `bats tests/claude-hooks.bats` → PASS; shellcheck clean; `jq . .claude/settings.json` valid.
- [ ] **Step 5:** Commit `feat(claude): add board-aware session, commit and stop hooks` (`Refs #1`).

### Task 5: PR checks, templates and Claude review

**Files:**
- Create: `.github/workflows/pr-lint.yml`, `.github/workflows/gitleaks.yml`, `.github/workflows/ci.yml`, `.github/workflows/claude-review.yml`, `.github/ISSUE_TEMPLATE/{feature,bug,task}.yml`, `.github/ISSUE_TEMPLATE/config.yml`, `.github/pull_request_template.md`

**Interfaces:**
- Consumes: `issue_from_branch`, `issue_refs_in` (Task 2) in pr-lint's linked-issue step.
- Produces: job ids exactly `pr-lint`, `gitleaks`, `ci` (required by Task 1's `protect`).

- [ ] **Step 1:** `pr-lint.yml` (`pull_request: opened, edited, synchronize, reopened`), job `pr-lint`: semantic title via `amannn/action-semantic-pull-request` with `types` = the ten allowed, `subjectPattern` rejecting trailing `.`; a step that rejects `!` in the title; a step using `scripts/lib/board.sh` on PR body + head branch — if no issue, add label `no-linked-issue` and post one comment (update, not duplicate); if an issue is found, remove the label. Warning only.
- [ ] **Step 2:** `gitleaks.yml`, job `gitleaks`: `gitleaks/gitleaks-action` on `pull_request` and `push` to `main`, `fetch-depth: 0`.
- [ ] **Step 3:** `ci.yml`, job `ci`: install bats, run `shellcheck scripts/**/*.sh .claude/hooks/*.sh`, `bats tests/`, `actionlint`.
- [ ] **Step 4:** `claude-review.yml`: `anthropics/claude-code-action` on `pull_request` (opened, synchronize, ready_for_review) with a review prompt pointing at `CLAUDE.md` conventions, and on `issue_comment`/`pull_request_review_comment` containing `@claude`. Secret `CLAUDE_CODE_OAUTH_TOKEN`. Skip when the PR comes from a fork. Not a required check.
- [ ] **Step 5:** Issue forms each have: summary, acceptance criteria, exit-criteria checklist; feature adds label `type:feat`, bug `type:fix`, task no type label. `config.yml`: `blank_issues_enabled: false`. PR template: `Closes #`, Summary, Test plan, a commented hint that breaking changes go as a `BREAKING CHANGE:` footer in the body.
- [ ] **Step 6:** `actionlint` → clean.
- [ ] **Step 7:** Commit `ci: add PR lint, gitleaks, ci and Claude review workflows` (`Refs #1`).

### Task 6: Board reconciliation on PR open/merge

**Files:**
- Create: `scripts/ci/reconcile.sh`, `.github/workflows/reconcile.yml`, `tests/reconcile.bats`

**Interfaces:**
- Consumes: `issue_refs_in` (Task 2), `.github/project.env` (Task 1).
- Produces: `reconcile.sh opened <pr>` → linked issues' Status = `In Review`. `reconcile.sh merged <pr>` → linked issues Status = `Done` (closing is native via `Closes #N`), then posts/updates one PR comment. Linked issues = GraphQL `closingIssuesReferences` ∪ `issue_refs_in` of PR body. Pure function `unlinked_commits` reads `sha<TAB>message` records (NUL-separated) on stdin and prints short SHAs + subjects of commits with no issue reference.

- [ ] **Step 1: Failing tests** in `tests/reconcile.bats`: `unlinked_commits` on fixture of three commits (one `Refs #1`, one `Closes #2`, one bare) → prints only the bare one. `render_comment` given closed `1 2`, referenced-open `3`, unlinked `abc1234 feat: x` → output contains headings `Closed`, `Referenced, still open`, `Commits with no issue` and each item; given all empty → contains `Fully reconciled`.
- [ ] **Step 2:** `bats tests/reconcile.bats` → FAIL.
- [ ] **Step 3:** Implement `reconcile.sh` (status moves via `gh project item-edit` with field/option ids looked up by name).
- [ ] **Step 4:** `reconcile.yml`: `pull_request` types `opened, reopened, ready_for_review, closed`; `closed` runs only if `merged == true`; `GH_TOKEN: ${{ secrets.PROJECT_TOKEN }}`; skip with a notice when the secret is empty (forks).
- [ ] **Step 5:** `bats tests/` → PASS; shellcheck + actionlint clean.
- [ ] **Step 6:** Commit `ci: reconcile board and issues on PR open and merge` (`Refs #1`).

### Task 7: release-please and Dependabot

**Files:**
- Create: `release-please-config.json`, `.release-please-manifest.json`, `.github/workflows/release-please.yml`, `.github/dependabot.yml`

- [ ] **Step 1:** Config: package `.` with `release-type: simple`, `version-file: version.txt`, changelog sections for `feat`, `fix`, `perf`, `revert`, `docs` (others hidden). Manifest `{".": "0.0.0"}`.
- [ ] **Step 2:** Workflow on `push` to `main`, `googleapis/release-please-action` with `config-file` and `manifest-file`; permissions `contents: write`, `pull-requests: write`.
- [ ] **Step 3:** Dependabot per Global Constraints.
- [ ] **Step 4:** `actionlint` clean; `jq . release-please-config.json .release-please-manifest.json` valid.
- [ ] **Step 5:** Commit `ci: add release-please and dependabot` (`Refs #1`).

### Task 8: Agent docs, PR, protection, end-to-end verification

**Files:**
- Create: `CLAUDE.md`, `docs/setup-checklist.md`
- Modify: `README.md`

- [ ] **Step 1:** `CLAUDE.md`: project purpose (ESP32-C3 Wi-Fi relay for Fitbit Aria; firmware epic pending); commit/branch/PR conventions from Global Constraints; the agent loop from the spec (pick Ready issue → In Progress → branch → superpowers brainstorming/plan/execute/review/finish → commit with reconciliation → PR `Closes #N` → human merges); **"Agents never merge"**; **"At each break between tasks, enter plan mode so the human can clear context and approve the next plan"**; epic + phase issues for multi-phase work; secrets never committed; hardware acceptance tests are human-run checklists; `bats tests/` + `shellcheck` + `actionlint` before PR; run `lefthook install` after clone.
- [ ] **Step 2:** `docs/setup-checklist.md`: manual steps — create PAT (`project` scope) → `gh secret set PROJECT_TOKEN`; `claude setup-token` → `gh secret set CLAUDE_CODE_OAUTH_TOKEN`; enable Project built-in workflows (Item added → Backlog, Item closed → Done, PR merged → Done); `brew install lefthook gitleaks && lefthook install`. README links it.
- [ ] **Step 3:** Commit `docs: add agent workflow guide and setup checklist` (`Refs #1`). Push branch, open PR titled `ci: set up agentic development workflow` with body `Closes #1`, summary and test plan.
- [ ] **Step 4:** Verify on the PR: `pr-lint`, `gitleaks`, `ci` green; `no-linked-issue` label absent; issue #1 moved to `In Review` (only if `PROJECT_TOKEN` is set — otherwise record as pending the checklist). Then run `scripts/setup-github.sh protect` and confirm `gh api repos/gsdevme/fitbit-wifi-aria-relay/rulesets` lists `main-protection`.
- [ ] **Step 5:** Hand the PR to the human to merge. After merge, verify: issue #1 closed and `Done` on the board, reconciliation comment posted, release-please opened its release PR.
