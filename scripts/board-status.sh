#!/usr/bin/env bash
# Move an issue's card on the "Aria Relay" board to a Status column.
#
# Usage: scripts/board-status.sh <issue-number> <Status>
#
#   scripts/board-status.sh 12 "In Progress"   when starting work on #12
#   scripts/board-status.sh 12 "In Review"     when opening its PR
#   scripts/board-status.sh 12 Done            after merging that PR
#
# Agents run this deliberately at each step of the loop in CLAUDE.md, using
# their own `gh` login (which needs the `project` scope), so no CI secret is
# involved. The board comes from PROJECT_OWNER/PROJECT_NUMBER in
# `.github/project.env` (override the path with BOARD_PROJECT_ENV). The Status
# field id, its option ids and the issue's item id are looked up by name at
# run time, so nothing board-specific is hard-coded.
#
# Unlike the hooks this is not silent: it exits 2 on bad usage and 1, with a
# message on stderr, when `gh` or `jq` is missing, the Status name is not an
# option on the board, the issue has no card on the board, or a `gh` call
# fails.

BOARD_STATUS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source-path=SCRIPTDIR source=lib/board.sh
source "$BOARD_STATUS_DIR/lib/board.sh"

# Print a message prefixed with the script name to stderr and exit 1.
#
# Arguments:
#   $* - message
die() {
  printf 'board-status: %s\n' "$*" >&2
  exit 1
}

# Set PROJECT_OWNER and PROJECT_NUMBER from the project config file.
load_project_env() {
  local env_file="${BOARD_PROJECT_ENV:-$BOARD_STATUS_DIR/../.github/project.env}" key value
  [[ -r "$env_file" ]] || die "cannot read $env_file"
  PROJECT_OWNER="" PROJECT_NUMBER=""
  while IFS='=' read -r key value || [[ -n "$key" ]]; do
    case "$key" in
      PROJECT_OWNER) PROJECT_OWNER="$value" ;;
      PROJECT_NUMBER) PROJECT_NUMBER="$value" ;;
    esac
  done <"$env_file"
  [[ -n "$PROJECT_OWNER" && -n "$PROJECT_NUMBER" ]] \
    || die "PROJECT_OWNER/PROJECT_NUMBER missing from $env_file"
}

# Print `<field id> <option id>` for a Status option name, or fail listing
# the valid names.
#
# Input (stdin): `gh project field-list --format json` output.
#
# Arguments:
#   $1 - Status option name, e.g. "In Review"
status_ids() {
  local fields field_id option_id names
  fields="$(jq -c '.fields[]? | select(.name == "Status")')"
  [[ -n "$fields" ]] || die "no Status field on project $PROJECT_OWNER/$PROJECT_NUMBER"
  field_id="$(jq -r '.id' <<<"$fields")"
  option_id="$(jq -r --arg s "$1" '.options[]? | select(.name == $s) | .id' <<<"$fields")"
  if [[ -z "$option_id" ]]; then
    names="$(jq -r '[.options[]?.name | "\"\(.)\""] | join(", ")' <<<"$fields")"
    die "unknown Status '$1'; expected one of: $names"
  fi
  printf '%s %s\n' "$field_id" "$option_id"
}

# Print the board item id of an issue in this repository, or nothing.
# Matches on the repository too when it is known, so an issue with the same
# number in another repository on the board is never moved.
#
# Input (stdin): `gh project item-list --format json` output.
#
# Arguments:
#   $1 - issue number
#   $2 - this repository as `owner/name`, or empty to match any repository
item_id() {
  jq -r --argjson n "$1" --arg repo "$2" '
    [.items[]?
     | select(.content.type == "Issue" and .content.number == $n
              and ($repo == "" or (.content.repository // "" | ascii_downcase) == ($repo | ascii_downcase)))
     | .id][0] // empty'
}

# Entry point. See the file doc block for usage.
#
# Arguments:
#   $1 - issue number
#   $2 - Status option name
main() {
  set -euo pipefail
  local issue="${1:-}" status="${2:-}"
  if [[ $# -ne 2 || ! "$issue" =~ ^[0-9]+$ || -z "$status" ]]; then
    echo 'usage: board-status.sh <issue-number> <Status>  (e.g. 12 "In Review")' >&2
    return 2
  fi
  issue=$((10#$issue))
  command -v gh >/dev/null 2>&1 || die "gh is not installed"
  command -v jq >/dev/null 2>&1 || die "jq is not installed"

  load_project_env

  local fields ids field_id option_id items item project_id
  fields="$(gh project field-list "$PROJECT_NUMBER" --owner "$PROJECT_OWNER" --format json)" \
    || die "could not read the fields of project $PROJECT_OWNER/$PROJECT_NUMBER"
  ids="$(status_ids "$status" <<<"$fields")"
  field_id="${ids% *}" option_id="${ids#* }"

  items="$(gh project item-list "$PROJECT_NUMBER" --owner "$PROJECT_OWNER" --limit 1000 --format json)" \
    || die "could not list the items of project $PROJECT_OWNER/$PROJECT_NUMBER"
  item="$(item_id "$issue" "$(board_current_repo)" <<<"$items")"
  [[ -n "$item" ]] || die "issue #$issue is not on project $PROJECT_OWNER/$PROJECT_NUMBER; add it with: gh project item-add $PROJECT_NUMBER --owner $PROJECT_OWNER --url <issue-url>"

  project_id="$(gh project view "$PROJECT_NUMBER" --owner "$PROJECT_OWNER" --format json --jq '.id')" \
    || die "could not read project $PROJECT_OWNER/$PROJECT_NUMBER"
  gh project item-edit --id "$item" --project-id "$project_id" \
    --field-id "$field_id" --single-select-option-id "$option_id" >/dev/null \
    || die "could not move #$issue to $status"
  echo "board-status: #$issue -> $status"
}

main "$@"
