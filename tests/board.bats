#!/usr/bin/env bats
# Tests for scripts/lib/board.sh.

load helpers

setup() {
  # shellcheck source=../scripts/lib/board.sh
  source "${REPO_ROOT}/scripts/lib/board.sh"
  BOARD_PROJECT_ENV="${BATS_TEST_TMPDIR}/project.env"
  printf 'PROJECT_OWNER=gsdevme\nPROJECT_NUMBER=2\n' >"$BOARD_PROJECT_ENV"
  export BOARD_PROJECT_ENV
}

@test "issue_from_branch extracts number from feature branch" {
  run issue_from_branch feat/12-parse-aria-upload
  [ "$status" -eq 0 ]
  [ "$output" = "12" ]
}

@test "issue_from_branch extracts number from ci branch" {
  run issue_from_branch ci/1-agentic-workflow
  [ "$status" -eq 0 ]
  [ "$output" = "1" ]
}

@test "issue_from_branch prints nothing for main" {
  run issue_from_branch main
  [ "$status" -eq 0 ]
  [ -z "$output" ]
}

@test "issue_from_branch prints nothing for branch without number" {
  run issue_from_branch feat/no-number
  [ "$status" -eq 0 ]
  [ -z "$output" ]
}

@test "issue_refs_in finds Refs trailer" {
  run issue_refs_in $'fix: x\n\nRefs #12'
  [ "$status" -eq 0 ]
  [ "$output" = "12" ]
}

@test "issue_refs_in keeps owner/repo#N naming this repository" {
  run issue_refs_in "Closes gsdevme/fitbit-wifi-aria-relay#7" gsdevme/fitbit-wifi-aria-relay
  [ "$status" -eq 0 ]
  [ "$output" = "7" ]
}

@test "issue_refs_in matches this repository case-insensitively" {
  run issue_refs_in "Closes GSDevMe/Fitbit-WiFi-Aria-Relay#7" gsdevme/fitbit-wifi-aria-relay
  [ "$status" -eq 0 ]
  [ "$output" = "7" ]
}

@test "issue_refs_in drops references to other repositories" {
  run issue_refs_in "Port fix from martin-ger/esp32_nat_router#42, see step #3" gsdevme/fitbit-wifi-aria-relay
  [ "$status" -eq 0 ]
  [ "$output" = "3" ]
}

@test "issue_refs_in takes this repository from GH_REPO by default" {
  GH_REPO=gsdevme/fitbit-wifi-aria-relay run issue_refs_in "gsdevme/fitbit-wifi-aria-relay#7 espressif/esp-idf#9"
  [ "$status" -eq 0 ]
  [ "$output" = "7" ]
}

@test "issue_refs_in takes this repository from the origin remote" {
  local repo="${BATS_TEST_TMPDIR}/clone"
  git init -q "$repo"
  git -C "$repo" remote add origin git@github.com:gsdevme/fitbit-wifi-aria-relay.git
  cd "$repo"
  unset GH_REPO GITHUB_REPOSITORY
  run issue_refs_in "gsdevme/fitbit-wifi-aria-relay#7 other/repo#9"
  [ "$status" -eq 0 ]
  [ "$output" = "7" ]
}

@test "issue_refs_in drops every cross-repo reference when the repository is unknown" {
  cd "$BATS_TEST_TMPDIR"
  unset GH_REPO GITHUB_REPOSITORY
  run issue_refs_in "gsdevme/fitbit-wifi-aria-relay#7 and #8"
  [ "$status" -eq 0 ]
  [ "$output" = "8" ]
}

@test "issue_refs_in lists multiple references in order" {
  run issue_refs_in "see #3 and #4"
  [ "$status" -eq 0 ]
  [ "$output" = $'3\n4' ]
}

@test "issue_refs_in matches keywords case-insensitively" {
  run issue_refs_in "fixes #9"
  [ "$status" -eq 0 ]
  [ "$output" = "9" ]
}

@test "issue_refs_in prints nothing without references" {
  run issue_refs_in "no refs"
  [ "$status" -eq 0 ]
  [ -z "$output" ]
}

@test "active_issues is silent when gh is unavailable" {
  remove_gh
  run active_issues
  [ "$status" -eq 0 ]
  [ -z "$output" ]
}

@test "active_issues is silent when gh fails" {
  setup_gh_stub
  export GH_STUB_EXIT=1 GH_STUB_OUTPUT="error: offline"
  run active_issues
  [ "$status" -eq 0 ]
  [ -z "$output" ]
}

@test "active_issues lists only active board items" {
  setup_gh_stub
  GH_STUB_OUTPUT="$(cat "${REPO_ROOT}/tests/fixtures/project-items.json")"
  export GH_STUB_OUTPUT
  run active_issues
  [ "$status" -eq 0 ]
  [ "$output" = $'#1\tIn Progress\tSet up agentic development workflow\t@gsdevme\n#3\tReady\tUnclaimed work\t(unassigned)' ]
}

@test "active_issues falls back to assigned open issues without project config" {
  setup_gh_stub
  BOARD_PROJECT_ENV="${BATS_TEST_TMPDIR}/missing.env"
  export GH_STUB_OUTPUT='[{"number":5,"title":"Assigned thing","assignees":[{"login":"gsdevme"}]}]'
  run active_issues
  [ "$status" -eq 0 ]
  [ "$output" = $'#5\topen\tAssigned thing\t@gsdevme' ]
}

@test "library functions are safe under set -euo pipefail callers" {
  remove_gh
  run bash -c 'set -euo pipefail
    source "$1"
    issue_refs_in "no refs"
    issue_from_branch main
    active_issues
    echo survived' _ "${REPO_ROOT}/scripts/lib/board.sh"
  [ "$status" -eq 0 ]
  [ "$output" = "survived" ]
}

@test "active_issues reads the last project.env line without a trailing newline" {
  setup_gh_stub
  printf 'PROJECT_OWNER=gsdevme\nPROJECT_NUMBER=2' >"$BOARD_PROJECT_ENV"
  GH_STUB_OUTPUT="$(cat "${REPO_ROOT}/tests/fixtures/project-items.json")"
  export GH_STUB_OUTPUT
  run active_issues
  [ "$status" -eq 0 ]
  [[ "$output" == $'#1\tIn Progress\tSet up agentic development workflow'* ]] || false
}
