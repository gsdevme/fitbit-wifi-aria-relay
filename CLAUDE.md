# fitbit-wifi-aria-relay

ESP-IDF firmware (C) for an ESP32-C3 Super Mini that acts as a Wi-Fi relay for
Fitbit Aria scales. The firmware is being built under epic #6. GitHub Issues
and the "Aria Relay" Project board are the source of truth for work. Design:
`docs/superpowers/specs/2026-12-19-agentic-dev-workflow-design.md` (workflow),
`docs/superpowers/specs/2026-12-19-aria-relay-firmware-design.md` (firmware).

## Target hardware

- Target `esp32c3`: single-core RISC-V, 400 KB SRAM, 4 MB flash.
- ESP-IDF v5.5.7. App in `main/`, site-config parser in
  `components/site_config/`, host unit tests in `tests/host/`.
- Site config (Wi-Fi SSID/passphrase, BSSID, MAC allowlist, transmit power)
  lives in the gitignored `site-config.conf` (committed
  `site-config.conf.example`). `scripts/gen-site-nvs.sh` turns it into an NVS
  image for the `site` partition. No MQTT.
- Hardware acceptance tests (bench and install) cannot be run by agents. They
  stay human-run checklists on the issue; never tick them yourself.

## The agent loop

1. Pick a `Ready` issue (or create one); move it to `In Progress`
   (`scripts/board-status.sh <N> "In Progress"`); branch `<type>/<N>-<slug>`,
   e.g. `feat/12-parse-aria-upload`.
2. Superpowers: brainstorming → writing-plans → subagent-driven-development /
   TDD → requesting-code-review → finishing-a-development-branch.
3. Commit with reconciliation (see below).
4. Open a PR whose body says `Closes #N`, with a summary and test plan, and
   move the issue to `In Review` (`scripts/board-status.sh <N> "In Review"`).
5. Merge gate, in order:
   1. Wait for the required checks (`pr-lint`, `gitleaks`, `ci`) to pass
      (`gh pr checks <PR> --watch`).
   2. Read the issue (`gh issue view <N>`) and confirm every acceptance and
      exit criterion is met and ticked. Where the work differs from what the
      issue says, amend the issue (or comment) with what actually happened.
      Never tick human-run hardware acceptance items (bench or install); if
      any are unticked, do not merge: hand the PR to the human.
   3. Run `/code-review medium --include-nits <PR>`, always at `medium` (it
      otherwise reuses the last level typed) and with `--include-nits` so a
      broken rule from this file is never dropped. It reviews the diff only,
      not the issue. Only findings marked `important` block the merge: fix
      them, squash the fixes into the commit(s) they belong to,
      `git push --force-with-lease`, wait for the checks again and run
      another round. Fix nits in the same round when that is cheap;
      otherwise list them in a PR comment as accepted, and they do not
      block. **At most 3 rounds:** if round 3 still reports important
      findings, stop, comment on the PR listing them and hand it to the
      human.
   4. Only when a round reports no important findings **and** all three
      checks are green: note the head SHA that round reviewed, make sure the
      PR body has no leftover HTML comment (strip it with
      `gh pr edit <PR> --body-file <file>`), then squash-merge with
      `gh pr merge <PR> --squash --match-head-commit <sha>` (the PR title and
      body become the commit on `main`; the branch is deleted) and move the
      issue to `Done` (`scripts/board-status.sh <N> Done`).
   5. When the PR is handed to the human (hardware checks unticked, or
      important findings left after round 3), comment on the PR with what is
      left, start nothing else, and enter plan mode.
6. **At each break between tasks, enter plan mode so the human can clear
   context and approve the next plan.**

`scripts/board-status.sh` uses your own `gh` login (it needs the `project`
scope) and exits non-zero with a message on an unknown Status or an issue
that is not on the board. The board's built-in "Item closed → Done" workflow
is a backstop for the last move.

Multi-phase work (a migration, the firmware itself) is an epic issue (label
`epic`) carrying the strategy and a task list (`- [ ] #NN`) of phase issues,
each phase issue sized to one or a few PRs with exit criteria and opening with
a reference to the epic.

## Reconciliation

- Before committing, link the commit to an issue (`Refs #N`) or say why none
  applies.
- When work completes, partially completes or diverges from the issue, comment
  on the issue and tick (or amend) its checklist.
- Hooks help: `.claude/hooks/session-start.sh` injects the branch's issue and
  the board's active items; `pre-commit-reconcile.sh` prompts before
  `git commit`; `stop-reconcile.sh` reminds once per new commit, PR or merge:
  to carry on through the merge gate, or, only once `gh` confirms the PR is
  merged, to enter plan mode. They degrade silently without `gh`. The
  PreToolUse prompt is advisory (its context arrives alongside the commit, not
  before it); the `commit-msg` git hook is what enforces the issue reference.

## Conventions

- Conventional Commits: `type(scope): subject`, types `feat fix docs style
  refactor perf test build ci revert`. No `chore`. No `!`; breaking changes go
  in a `BREAKING CHANGE:` footer. Subject ≤ 72 chars, imperative, no trailing
  period. One atomic commit per change; squash review fixups.
- Commits reference issues as `Refs #N`; the commit-msg hook appends it from
  the branch name. PR bodies use `Closes #N`.
- The PR title becomes the squash commit subject on `main` (release-please
  reads it), so it must be a valid Conventional Commit too. The PR body
  becomes the commit body verbatim, so it carries no HTML comments or
  placeholder text; a breaking change is declared with the footer at the end
  of the body.
- `main` is protected: PR required, checks `pr-lint`, `gitleaks`, `ci` must
  pass, no direct pushes (the pre-push hook refuses them too).
- Labels: `type:feat`, `type:fix`, `type:docs`, `type:ci`, `epic`,
  `no-linked-issue`, `dependencies`. Board Status: `Backlog`, `Ready`,
  `In Progress`, `In Review`, `Done`.
- Pin third-party Actions to a full commit SHA with the version in a trailing
  comment.
- Scripts: doc block at the top of each script and function, no narrating
  inline comments (YAML may be commented generously). Hook scripts exit 0
  silently when `gh` is missing, unauthenticated or offline.

## Secrets

Never commit secrets or site config. `gitleaks` runs on every commit (Lefthook)
and on every PR. The one repository secret, `RELEASE_PLEASE_TOKEN`, lives only
in GitHub. Board moves and reviews run locally through `gh` and Claude Code,
so they need no CI secret.

## Before opening a PR

```bash
bats tests/
git ls-files -z '*.sh' | xargs -0 shellcheck
actionlint
cmake -S tests/host -B build/host && cmake --build build/host && ctest --test-dir build/host --output-on-failure
```

The firmware build runs in the `ci` job; locally:
`docker run --rm --user "$(id -u):$(id -g)" -v "$PWD:/project" -w /project -e IDF_TARGET=esp32c3 -e IDF_COMPONENT_MANAGER=0 -e CCACHE_DISABLE=1 espressif/idf:v5.5.7 idf.py build`.

## Setup

After cloning: `brew install lefthook gitleaks bats shellcheck actionlint jq gh cmake`
then `lefthook install` (without `gitleaks` on PATH the local secret scan is
skipped with a warning; the CI `gitleaks` check still runs). One-off
repository setup: `docs/setup-checklist.md` and `scripts/setup-github.sh`.

## Review

There is no review bot in CI. Agents review their own PRs with
`/code-review medium --include-nits <PR>` in step 5 of the agent loop; it
reviews the diff against this file. Only `important` findings block a merge;
nits are fixed when cheap or listed on the PR as accepted. Checking the PR
against the linked issue is a separate gate step: the agent reads the issue
and confirms its criteria before merging.
