#!/usr/bin/env bash
# Shared board library: answers "which issue is this?" and "what is active on
# the board?" for git hooks, Claude Code hooks and CI scripts.
#
# This file is meant to be sourced. It sets no shell options so it never
# changes the behaviour of its caller. Every function exits 0; anything that
# needs `gh` degrades to printing nothing when `gh` is missing, unauthenticated
# or offline.

# Print the issue number encoded in a branch name of the form
# `<type>/<issue>-<slug>` (or `<type>/<issue>`), or nothing if absent.
#
# Arguments:
#   $1 - branch name, e.g. feat/12-parse-aria-upload
issue_from_branch() {
  local branch="${1:-}"
  if [[ "$branch" =~ ^[A-Za-z]+/([0-9]+)(-|$) ]]; then
    printf '%s\n' "${BASH_REMATCH[1]}"
  fi
  return 0
}

# Print `owner/name` of the current repository: GH_REPO, else
# GITHUB_REPOSITORY, else parsed from the `origin` remote URL. Prints nothing
# when none of those is available. Never touches the network.
board_current_repo() {
  local repo="${GH_REPO:-${GITHUB_REPOSITORY:-}}" url
  if [[ -z "$repo" ]]; then
    url="$(git remote get-url origin 2>/dev/null)" || url=""
    if [[ "$url" =~ [:/]([^/:]+/[^/]+)$ ]]; then
      repo="${BASH_REMATCH[1]%.git}"
    fi
  fi
  [[ -n "$repo" ]] && printf '%s\n' "$repo"
  return 0
}

# Print each issue number referenced in a block of text, one per line, in
# first-seen order without duplicates. Recognises `#N`, `owner/repo#N` and the
# keyword forms `Closes|Fixes|Resolves|Refs #N` in any case. A `#` glued to a
# preceding word or entity (e.g. `page#3`, `&#39;`) is not a reference.
#
# `owner/repo#N` counts only when `owner/repo` names this repository
# (compared case-insensitively); references to other repositories are
# dropped, as are all cross-repo references when this repository is unknown.
#
# Arguments:
#   $1 - text to scan, e.g. a commit message or PR body
#   $2 - this repository as `owner/name` (default: `board_current_repo`)
issue_refs_in() {
  local text="${1:-}" repo="${2-}"
  [[ $# -ge 2 ]] || repo="$(board_current_repo)"
  printf '%s\n' "$text" \
    | grep -oE '(^|[^[:alnum:]_&/#])([[:alnum:]_.-]+/[[:alnum:]_.-]+)?#[0-9]+' \
    | awk -v repo="$repo" '
        {
          i = index($0, "#")
          prefix = substr($0, 1, i - 1)
          number = substr($0, i + 1)
          sub(/^[^[:alnum:]_.-]/, "", prefix)
          if (prefix != "" && (repo == "" || tolower(prefix) != tolower(repo))) next
          if (!seen[number]++) print number
        }' || true
  return 0
}

# Print the issues currently in flight as
# `#N<TAB>Status<TAB>Title<TAB>Assignees` lines, where Assignees is a
# comma-separated `@login` list or `(unassigned)`.
#
# Reads PROJECT_OWNER and PROJECT_NUMBER from `.github/project.env` at the repo
# root (override the path with BOARD_PROJECT_ENV) and lists board items whose
# Status is Ready, In Progress or In Review. Without a usable project config,
# or if the board query fails, falls back to open issues assigned to the
# current user with the Status column set to `open`. Prints nothing when `gh`
# is unavailable or every query fails.
active_issues() {
  command -v gh >/dev/null 2>&1 || return 0
  command -v jq >/dev/null 2>&1 || return 0

  local env_file="${BOARD_PROJECT_ENV:-}"
  if [[ -z "$env_file" ]]; then
    local root
    root="$(git rev-parse --show-toplevel 2>/dev/null)" || root=""
    [[ -n "$root" ]] && env_file="$root/.github/project.env"
  fi

  local owner="" number="" key value
  if [[ -n "$env_file" && -r "$env_file" ]]; then
    while IFS='=' read -r key value || [[ -n "$key" ]]; do
      case "$key" in
        PROJECT_OWNER) owner="$value" ;;
        PROJECT_NUMBER) number="$value" ;;
      esac
    done <"$env_file"
  fi

  local json
  if [[ -n "$owner" && -n "$number" ]] \
    && json="$(gh project item-list "$number" --owner "$owner" --limit 200 --format json 2>/dev/null)" \
    && _board_print_active "$json"; then
    return 0
  fi

  json="$(gh issue list --state open --assignee @me --json number,title,assignees 2>/dev/null)" || return 0
  jq -r '
    .[]
    | ([.assignees[]?.login | "@\(.)"] | join(",")) as $who
    | "#\(.number)\topen\t\(.title)\t\(if $who == "" then "(unassigned)" else $who end)"
  ' <<<"$json" 2>/dev/null
  return 0
}

# Print active items from a `gh project item-list --format json` payload.
# Returns non-zero if the payload is not valid project JSON.
#
# Arguments:
#   $1 - JSON payload
_board_print_active() {
  jq -e '.items | type == "array"' <<<"$1" >/dev/null 2>&1 || return 1
  jq -r '
    .items[]
    | select(.content.number != null
             and (.status == "Ready" or .status == "In Progress" or .status == "In Review"))
    | ([.assignees[]? | "@\(.)"] | join(",")) as $who
    | "#\(.content.number)\t\(.status)\t\(.content.title // .title)\t\(if $who == "" then "(unassigned)" else $who end)"
  ' <<<"$1"
}
