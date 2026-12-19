#!/usr/bin/env bash
# Claude Code SessionStart hook: start every context from outstanding work.
#
# Injects the current branch, the issue it is linked to and the board's
# Ready / In Progress / In Review items, with their assignees, as
# additionalContext. Also records the
# starting HEAD in `<git-dir>/claude-reconcile-<session_id>` (first line) so
# the Stop hook can tell whether the session committed anything; an existing
# record is kept, so resume/compact keep the original baseline.
#
# Never blocks: without jq, git or gh it prints what it can, or nothing.

set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source-path=SCRIPTDIR source=lib.sh
source "${SCRIPT_DIR}/lib.sh"

# Write the starting HEAD for a session unless one is already recorded.
#
# Arguments:
#   $1 - session id
record_start_head() {
  local session="$1" git_dir head state
  [[ -n "$session" ]] || return 0
  git_dir="$(hook_git_dir)"
  [[ -n "$git_dir" ]] || return 0
  head="$(git rev-parse --verify -q HEAD 2>/dev/null)" || return 0
  state="${git_dir}/claude-reconcile-${session}"
  [[ -e "$state" ]] || printf '%s\n' "$head" >"$state" 2>/dev/null || true
}

# Entry point.
main() {
  command -v jq >/dev/null 2>&1 || exit 0
  local input branch issue active ctx
  input="$(cat)"
  hook_cd "$input"

  record_start_head "$(hook_field "$input" .session_id)"

  branch="$(hook_branch)"
  issue="$(issue_from_branch "$branch")"
  active="$(bounded_active_issues)"

  ctx="Current branch: ${branch:-unknown}"
  if [[ -n "$issue" ]]; then
    ctx+=" (linked issue #${issue})"
  else
    ctx+=" (no linked issue; branches should be <type>/<issue>-<slug>)"
  fi
  if [[ -n "$active" ]]; then
    ctx+=$'\n\nActive board items (#N, Status, Title, Assignees):\n'"$active"
  else
    ctx+=$'\n\nBoard unavailable or no active items (gh missing, offline or unauthenticated).'
  fi

  emit_context SessionStart "$ctx"
}

main "$@"
