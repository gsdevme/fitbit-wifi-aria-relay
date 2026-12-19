#!/usr/bin/env bats
# Tests for scripts/board-status.sh.

bats_require_minimum_version 1.5.0

load helpers

# Put a fake `gh` first on PATH that answers by subcommand: the project's
# fields, its items (tests/fixtures/project-items.json) and its id, and logs
# every call to $GH_CALLS. GH_STUB_FAIL names a subcommand (e.g. item-edit)
# that should exit 1.
setup_project_stub() {
  local dir="${BATS_TEST_TMPDIR}/gh-project-stub"
  mkdir -p "$dir"
  cat >"$dir/gh" <<'STUB'
#!/usr/bin/env bash
printf '%s\n' "$*" >>"$GH_CALLS"
[[ "${2:-}" == "${GH_STUB_FAIL:-}" ]] && exit 1
case "$1 ${2:-}" in
  "project field-list") cat "$GH_STUB_FIELDS" ;;
  "project item-list") cat "$GH_STUB_ITEMS" ;;
  "project view") echo PVT_project ;;
  "project item-edit") echo '{}' ;;
  *) exit 1 ;;
esac
STUB
  chmod +x "$dir/gh"
  PATH="$dir:$PATH"
  export PATH
}

setup() {
  BOARD_PROJECT_ENV="${BATS_TEST_TMPDIR}/project.env"
  printf 'PROJECT_OWNER=gsdevme\nPROJECT_NUMBER=2\n' >"$BOARD_PROJECT_ENV"
  GH_CALLS="${BATS_TEST_TMPDIR}/gh-calls"
  GH_STUB_ITEMS="${REPO_ROOT}/tests/fixtures/project-items.json"
  GH_STUB_FIELDS="${BATS_TEST_TMPDIR}/fields.json"
  cat >"$GH_STUB_FIELDS" <<'JSON'
{"fields":[{"id":"PVTF_title","name":"Title","type":"ProjectV2Field"},
{"id":"PVTSSF_status","name":"Status","type":"ProjectV2SingleSelectField","options":[
{"id":"opt_backlog","name":"Backlog"},{"id":"opt_ready","name":"Ready"},
{"id":"opt_progress","name":"In Progress"},{"id":"opt_review","name":"In Review"},
{"id":"opt_done","name":"Done"}]}],"totalCount":2}
JSON
  GH_REPO=gsdevme/fitbit-wifi-aria-relay
  export BOARD_PROJECT_ENV GH_CALLS GH_STUB_ITEMS GH_STUB_FIELDS GH_REPO
  setup_project_stub
}

@test "moves the issue's item to the Status option by id" {
  run "${REPO_ROOT}/scripts/board-status.sh" 1 "In Review"
  [ "$status" -eq 0 ]
  [ "$output" = "board-status: #1 -> In Review" ]
  grep -qx 'project item-edit --id PVTI_lAHOAATgCs4BwaVZzhS-WJU --project-id PVT_project --field-id PVTSSF_status --single-select-option-id opt_review' "$GH_CALLS"
}

@test "treats an issue number with leading zeros as decimal" {
  run "${REPO_ROOT}/scripts/board-status.sh" 01 Done
  [ "$status" -eq 0 ]
  [ "$output" = "board-status: #1 -> Done" ]
  run "${REPO_ROOT}/scripts/board-status.sh" 08 Done
  [ "$status" -eq 1 ]
  [[ "$output" == *"issue #8 is not on project"* ]] || false
}

@test "lists every board item, not just the first page" {
  run "${REPO_ROOT}/scripts/board-status.sh" 3 Done
  [ "$status" -eq 0 ]
  grep -q '^project item-list 2 --owner gsdevme --limit 1000 ' "$GH_CALLS"
}

@test "rejects an unknown Status name and lists the valid ones" {
  run --separate-stderr "${REPO_ROOT}/scripts/board-status.sh" 1 Doing
  [ "$status" -eq 1 ]
  [[ "$stderr" == *"unknown Status 'Doing'"* ]] || false
  [[ "$stderr" == *'"Backlog", "Ready", "In Progress", "In Review", "Done"'* ]] || false
  ! grep -q 'item-edit' "$GH_CALLS"
}

@test "fails when the issue is not on the board" {
  run --separate-stderr "${REPO_ROOT}/scripts/board-status.sh" 99 Done
  [ "$status" -eq 1 ]
  [[ "$stderr" == *"issue #99 is not on project gsdevme/2"* ]] || false
  ! grep -q 'item-edit' "$GH_CALLS"
}

@test "ignores an issue with the same number from another repository" {
  GH_REPO=someone/else run --separate-stderr "${REPO_ROOT}/scripts/board-status.sh" 1 Done
  [ "$status" -eq 1 ]
  [[ "$stderr" == *"issue #1 is not on project"* ]] || false
}

@test "fails when gh item-edit fails" {
  GH_STUB_FAIL=item-edit run --separate-stderr "${REPO_ROOT}/scripts/board-status.sh" 1 Done
  [ "$status" -eq 1 ]
  [[ "$stderr" == *"could not move #1 to Done"* ]] || false
}

@test "fails with a message when gh is unavailable" {
  remove_gh
  run --separate-stderr "${REPO_ROOT}/scripts/board-status.sh" 1 Done
  [ "$status" -eq 1 ]
  [[ "$stderr" == *"gh is not installed"* ]] || false
}

@test "prints usage and exits 2 on bad arguments" {
  run --separate-stderr "${REPO_ROOT}/scripts/board-status.sh" abc Done
  [ "$status" -eq 2 ]
  [[ "$stderr" == usage:* ]] || false
  run --separate-stderr "${REPO_ROOT}/scripts/board-status.sh" 1
  [ "$status" -eq 2 ]
}
