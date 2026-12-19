#!/usr/bin/env bash
# Claude Code Stop hook: one-shot reminder of the next step in the agent loop
# (CLAUDE.md) after a commit, a new PR or a merge.
#
# Reads the session's reconcile state file (layout in `reconcile_state_file`,
# lib.sh), whose flags pre-commit-reconcile.sh sets. Blocks the stop (decision
# "block") with one of two reasons:
#
# - a `merge` flag whose PR `gh` confirms is MERGED (`pr_is_merged`, lib.sh):
#   finish the board move and enter plan mode for the next task. This takes
#   precedence over the other flags.
# - otherwise, a `merge` flag gh cannot confirm (the merge failed, was
#   short-circuited by `&&`, or gh is offline), a `pr` flag, or a `commit`
#   flag with HEAD different from both the starting HEAD and the last HEAD
#   reminded about: reconcile the issue and carry on through the merge gate.
#   It never says to enter plan mode, so opening a PR, squashing review fixes
#   or a failed merge cannot skip the gate.
#
# The flags are written before the command runs (PreToolUse), which is why
# a merge is confirmed with gh rather than trusted.
#
# Any flags are cleared on every run, and HEAD is recorded on line 2 when it
# reminds, so each reminder fires at most once per new commit, PR or merge.
# Pulls, checkouts and rebases set no flag and never trigger it.
#
# When `stop_hook_active` is true the agent is already working through an
# earlier block (the merge gate usually runs as one), so the gate reminder is
# never given and the state file is left alone, except for a confirmed merge:
# that still blocks with the merge reminder and clears every flag, so a
# continuation blocks at most once per confirmed merge and cannot loop.
#
# Silent when there is no recorded session, outside a git repo, or without
# jq.
#
# Known limitations: a merge run with a leading `GH_REPO=` or a gh-level `-R`
# before `pr` is not recorded against that repository. Without
# `timeout`/`gtimeout`, a hanging `gh pr view` can run past the Stop hook's
# time limit; the flag then survives for the next stop.

set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source-path=SCRIPTDIR source=lib.sh
source "${SCRIPT_DIR}/lib.sh"

readonly GATE_REASON="You committed or opened a PR this session. Before stopping, reconcile and carry on through the merge gate (CLAUDE.md agent loop, steps 4-5): comment on and tick the issue's checklist; open or update the PR with \`Closes #N\` and move the issue to In Review (\`scripts/board-status.sh <N> \"In Review\"\`); wait for pr-lint, gitleaks and ci (\`gh pr checks <PR> --watch\`); read the issue (\`gh issue view <N>\`) and confirm every acceptance and exit criterion is met and ticked; run \`/code-review medium --include-nits <PR>\`. Only findings marked important block: fix them, squash, force-push and review again, for at most 3 rounds. Fix cheap nits in the same round and list the rest in a PR comment as accepted. Once a round has no important findings and the checks are green, note the head SHA that round reviewed, strip any leftover HTML comment from the PR body (\`gh pr edit <PR> --body-file\`), then run \`gh pr merge <PR> --squash --match-head-commit <sha>\` and \`scripts/board-status.sh <N> Done\`. If round 3 still has important findings, or the issue has unticked hardware acceptance checks, hand the PR to the human instead: comment on the PR with what is left, start nothing else, and enter plan mode."
readonly MERGE_REASON="You merged a PR this session. Move its issue to Done (\`scripts/board-status.sh <N> Done\`) if you have not already and check the issue closed, then enter plan mode to plan the next task."

# Entry point.
main() {
  command -v jq >/dev/null 2>&1 || exit 0
  local input state head line start="" reminded="" committed=false pr=false merged=false reason="" ref repo active=false
  local -a merges=()
  input="$(cat)"
  [[ "$(hook_field "$input" .stop_hook_active)" == true ]] && active=true
  hook_cd "$input"

  state="$(reconcile_state_file "$(hook_field "$input" .session_id)")"
  [[ -n "$state" && -r "$state" ]] || exit 0
  head="$(git rev-parse --verify -q HEAD 2>/dev/null)" || exit 0

  {
    IFS= read -r start
    IFS= read -r reminded
    while IFS= read -r line; do
      [[ "$line" == commit ]] && committed=true
      [[ "$line" == pr ]] && pr=true
      [[ "$line" == merge$'\t'* ]] && merges+=("${line#merge$'\t'}")
    done
  } <"$state"
  [[ -n "$start" ]] || exit 0

  for line in ${merges[@]+"${merges[@]}"}; do
    ref="${line%%$'\t'*}" repo="${line#*$'\t'}"
    if pr_is_merged "$ref" "$repo"; then
      merged=true
      break
    fi
  done

  if [[ "$merged" == true ]]; then
    reason="$MERGE_REASON"
  elif [[ "$active" == true ]]; then
    exit 0
  elif [[ "$pr" == true || ${#merges[@]} -gt 0 ]] \
    || [[ "$committed" == true && "$head" != "$start" && "$head" != "$reminded" ]]; then
    reason="$GATE_REASON"
  fi
  [[ -n "$reason" ]] && reminded="$head"
  if [[ "$committed" == true || "$pr" == true || ${#merges[@]} -gt 0 ]]; then
    printf '%s\n%s\n' "$start" "$reminded" >"$state" 2>/dev/null || true
  fi

  [[ -n "$reason" ]] || exit 0
  jq -n --arg reason "$reason" '{decision: "block", reason: $reason}'
}

main "$@"
