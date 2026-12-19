# Setup checklist

Manual steps that the scripts in this repository cannot do for you. Work
through them once per repository (and the first section once per machine).

## Every clone

- [ ] Install the tools:

  ```bash
  brew install lefthook gitleaks bats shellcheck actionlint jq gh
  ```

- [ ] Install the git hooks: `lefthook install`. This wires the gitleaks
  pre-commit scan, the Conventional Commit check (`commit-msg`) and the
  refusal to push to `main` (`pre-push`) from `lefthook.yml`. If `gitleaks`
  is not on `PATH` the local secret scan is skipped with a warning; the
  required `gitleaks` CI check still scans every PR.
- [ ] Authenticate the GitHub CLI: `gh auth login`, then
  `gh auth refresh -s project` so the Claude Code hooks can read the board
  and `scripts/board-status.sh` can move cards on it. Board moves and PR
  reviews run locally under this login; no CI secret is needed for them.

## Repository, labels and board

- [ ] Run `scripts/setup-github.sh all`. It sets squash-merge only, lets
  GitHub Actions create and approve pull requests (release-please needs to
  open its release PR; GitHub has no create-only option, and approval is
  harmless while `main` requires 0 approvals; the default workflow token
  stays read-only), creates the
  labels, finds or creates the "Aria Relay" board (Project #2, recorded in
  `.github/project.env`) and links it to the repository. Safe to re-run.

## Secrets

- [ ] **`RELEASE_PLEASE_TOKEN`** (optional, recommended). Create a
  fine-grained personal access token scoped to this repository only, with
  Contents and Pull requests set to read and write. Then:

  ```bash
  gh secret set RELEASE_PLEASE_TOKEN --repo gsdevme/fitbit-wifi-aria-relay
  ```

  Without it, release-please still opens its release PR, using
  `GITHUB_TOKEN` (allowed by `setup-github.sh settings`). Events from
  `GITHUB_TOKEN` do not trigger other workflows, so the release PR's
  required checks do not start by themselves. Re-trigger them by closing
  and reopening the PR as yourself
  (`gh pr close <PR> && gh pr reopen <PR>`); the checks run only on
  `pull_request` events, so `gh workflow run` cannot start them.

## Project built-in workflows

- [ ] At <https://github.com/users/gsdevme/projects/2/workflows>, enable:
  - **Item added to project** → Status `Backlog`
  - **Item closed** → Status `Done`
  - **Pull request merged** → Status `Done`

  These back up the moves agents make themselves with
  `scripts/board-status.sh`.

## Branch protection

- [ ] Once `pr-lint`, `gitleaks` and `ci` have each reported on a PR at least
  once, run `scripts/setup-github.sh protect`. It creates the
  `main-protection` ruleset: PR required with 0 approvals, those three
  checks required, no force-push, no deletion. Confirm with:

  ```bash
  gh api repos/gsdevme/fitbit-wifi-aria-relay/rulesets
  ```
