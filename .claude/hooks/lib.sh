#!/usr/bin/env bash
# Helpers shared by the Claude Code hooks in this directory.
#
# Sourced, never executed. Sets no shell options. Every hook reads the hook
# event JSON on stdin and answers with hook JSON on stdout; these helpers keep
# that plumbing, the branch lookup and the time-bounded board query in one
# place. Pulls in scripts/lib/board.sh.

HOOK_LIB_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BOARD_LIB="${HOOK_LIB_DIR}/../../scripts/lib/board.sh"
# shellcheck source-path=SCRIPTDIR source=../../scripts/lib/board.sh
source "$BOARD_LIB"

readonly HOOK_GH_TIMEOUT=4

# Print a field of the hook input JSON, or nothing when absent.
#
# Arguments:
#   $1 - hook input JSON
#   $2 - jq path, e.g. .session_id
hook_field() {
  jq -r "$2 // empty" <<<"$1" 2>/dev/null || true
}

# Change into the session's working directory when the hook input names one.
#
# Arguments:
#   $1 - hook input JSON
hook_cd() {
  local dir
  dir="$(hook_field "$1" .cwd)"
  if [[ -n "$dir" && -d "$dir" ]]; then
    cd "$dir" || return 0
  fi
  return 0
}

# Print the current branch; HOOK_BRANCH overrides it (used by tests).
hook_branch() {
  if [[ -n "${HOOK_BRANCH:-}" ]]; then
    printf '%s\n' "$HOOK_BRANCH"
  else
    git rev-parse --abbrev-ref HEAD 2>/dev/null || true
  fi
}

# Print `active_issues` output, bounded by `timeout`/`gtimeout` when either is
# installed so an offline machine cannot stall the session. Runs unbounded
# when neither exists (stock macOS). Never fails.
bounded_active_issues() {
  local limiter
  limiter="$(command -v timeout 2>/dev/null || command -v gtimeout 2>/dev/null || true)"
  if [[ -n "$limiter" ]]; then
    # shellcheck disable=SC2016 # $1 must expand in the child shell, not here.
    "$limiter" "$HOOK_GH_TIMEOUT" bash -c 'source "$1" && active_issues' _ "$BOARD_LIB" 2>/dev/null || true
  else
    active_issues 2>/dev/null || true
  fi
}

# Print the absolute git dir of the current repo, or nothing outside one.
hook_git_dir() {
  git rev-parse --absolute-git-dir 2>/dev/null || true
}

# Print the reconcile state file path for a session, or nothing outside a
# git repo or without a session id. The file is written by session-start.sh
# and has this layout:
#   line 1   HEAD when the session started
#   line 2   last HEAD the Stop hook reminded about (may be empty)
#   line 3+  flags set by pre-commit-reconcile.sh: `commit`, `pr`, and
#            `merge<TAB><pr><TAB><repo>` per attempted `gh pr merge`
#
# Arguments:
#   $1 - session id
reconcile_state_file() {
  local git_dir
  [[ -n "${1:-}" ]] || return 0
  git_dir="$(hook_git_dir)"
  [[ -n "$git_dir" ]] || return 0
  printf '%s\n' "${git_dir}/claude-reconcile-$1"
}

# Succeed only when `gh` confirms a pull request is merged. Bounded by
# `timeout`/`gtimeout` when either is installed. Fails when `gh` is missing,
# offline, unauthenticated, or reports any other state.
#
# Arguments:
#   $1 - PR number, URL or branch
#   $2 - repository as `owner/name`, or empty for the current one
pr_is_merged() {
  local limiter state
  local -a cmd=(gh pr view "$1" --json state --jq .state)
  [[ -n "${1:-}" ]] || return 1
  command -v gh >/dev/null 2>&1 || return 1
  [[ -n "${2:-}" ]] && cmd+=(--repo "$2")
  limiter="$(command -v timeout 2>/dev/null || command -v gtimeout 2>/dev/null || true)"
  [[ -n "$limiter" ]] && cmd=("$limiter" "$HOOK_GH_TIMEOUT" "${cmd[@]}")
  state="$("${cmd[@]}" 2>/dev/null)" || return 1
  [[ "$state" == MERGED ]]
}

# Add a flag to an existing reconcile state file, keeping lines 1 and 2.
# Does nothing when the session has no state file. Never fails.
#
# Arguments:
#   $1 - session id
#   $2 - flag, e.g. commit or pr
record_reconcile_flag() {
  local state start="" reminded="" line
  local -a flags=()
  state="$(reconcile_state_file "${1:-}")"
  [[ -n "$state" && -r "$state" ]] || return 0
  {
    IFS= read -r start
    IFS= read -r reminded
    while IFS= read -r line; do
      [[ -n "$line" && "$line" != "$2" ]] && flags+=("$line")
    done
  } <"$state"
  flags+=("$2")
  printf '%s\n' "$start" "$reminded" "${flags[@]}" >"$state" 2>/dev/null || true
  return 0
}

# Print a hook response that adds context for Claude without any decision.
#
# Arguments:
#   $1 - hook event name, e.g. SessionStart
#   $2 - context text
emit_context() {
  jq -n --arg event "$1" --arg ctx "$2" \
    '{hookSpecificOutput: {hookEventName: $event, additionalContext: $ctx}}'
}
