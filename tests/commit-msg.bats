#!/usr/bin/env bats
# Tests for scripts/git-hooks/commit-msg.sh.

bats_require_minimum_version 1.5.0

load helpers

setup() {
  HOOK="${REPO_ROOT}/scripts/git-hooks/commit-msg.sh"
  MSG="${BATS_TEST_TMPDIR}/COMMIT_EDITMSG"
  BOARD_PROJECT_ENV="${BATS_TEST_TMPDIR}/project.env"
  printf 'PROJECT_OWNER=gsdevme\nPROJECT_NUMBER=2\n' >"$BOARD_PROJECT_ENV"
  export BOARD_PROJECT_ENV
  HOOK_BRANCH=feat/12-x
  export HOOK_BRANCH
  setup_gh_stub
}

# Write $1 verbatim to the message file (printf %s, so no implicit newline).
write_msg() {
  printf '%s' "$1" >"$MSG"
}

@test "commit-msg accepts scoped conventional subject" {
  write_msg $'feat(auth): add refresh-token rotation\n\nRefs #12\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
}

@test "commit-msg accepts unscoped conventional subject" {
  write_msg $'fix: handle empty response\n\nRefs #12\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
}

@test "commit-msg rejects chore type and names it" {
  write_msg $'chore: bump deps\n'
  run --separate-stderr "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
  [[ "$stderr" == *chore* ]] || false
}

@test "commit-msg rejects bang breaking marker" {
  write_msg $'feat!: drop api\n'
  run --separate-stderr "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
  [[ "$stderr" == *BREAKING\ CHANGE* ]] || false
}

@test "commit-msg rejects scoped bang breaking marker" {
  write_msg $'feat(api)!: drop api\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
}

@test "commit-msg rejects non-conventional subject" {
  write_msg $'Added stuff\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
}

@test "commit-msg accepts 72-char subject" {
  local subject
  subject="feat: $(printf 'a%.0s' {1..66})"
  [ "${#subject}" -eq 72 ]
  write_msg "${subject}"$'\n\nRefs #12\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
}

@test "commit-msg rejects 73-char subject" {
  local subject
  subject="feat: $(printf 'a%.0s' {1..67})"
  [ "${#subject}" -eq 73 ]
  write_msg "${subject}"$'\n'
  run --separate-stderr "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
  [[ "$stderr" == *72* ]] || false
}

@test "commit-msg rejects subject ending in period" {
  write_msg $'fix: handle empty response.\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
}

@test "commit-msg allows git-generated messages" {
  local m before
  for m in "Merge branch 'x'" 'Revert "feat: x"' 'fixup! feat: x' 'squash! feat: x'; do
    write_msg "${m}"$'\n'
    before="$(cat "$MSG")"
    run "$HOOK" "$MSG"
    [ "$status" -eq 0 ]
    [ "$(cat "$MSG")" = "$before" ]
  done
}

@test "commit-msg appends Refs from branch when no reference" {
  write_msg $'feat: add thing\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  [ "$(cat "$MSG")" = $'feat: add thing\n\nRefs #12' ]
}

@test "commit-msg appends Refs after body with one blank line" {
  write_msg $'feat: add thing\n\nSome body.\n\n\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  [ "$(cat "$MSG")" = $'feat: add thing\n\nSome body.\n\nRefs #12' ]
}

@test "commit-msg inserts Refs before trailing git comment block" {
  write_msg $'feat: add thing\n\n# Please enter the commit message\n# On branch feat/12-x\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  [ "$(cat "$MSG")" = $'feat: add thing\n\nRefs #12\n\n# Please enter the commit message\n# On branch feat/12-x' ]
}

@test "commit-msg inserts Refs before a trailer block so trailers stay last" {
  write_msg $'feat: add thing\n\nBody.\n\nCo-Authored-By: A <a@example.com>\nSigned-off-by: B <b@example.com>\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  [ "$(cat "$MSG")" = $'feat: add thing\n\nBody.\n\nRefs #12\n\nCo-Authored-By: A <a@example.com>\nSigned-off-by: B <b@example.com>' ]
  run git interpret-trailers --parse "$MSG"
  [ "$output" = $'Co-Authored-By: A <a@example.com>\nSigned-off-by: B <b@example.com>' ]
}

@test "commit-msg does not treat a trailer-like subject as a trailer block" {
  write_msg $'fix: x\n'
  run "$HOOK" "$MSG"
  [ "$(cat "$MSG")" = $'fix: x\n\nRefs #12' ]
}

@test "commit-msg does not append when reference exists" {
  local body before
  for body in 'Closes #12' 'Refs #9' 'See #12' 'gsdevme/fitbit-wifi-aria-relay#12'; do
    write_msg $'feat: add thing\n\n'"${body}"$'\n'
    before="$(cat "$MSG")"
    run "$HOOK" "$MSG"
    [ "$status" -eq 0 ]
    [ "$(cat "$MSG")" = "$before" ]
  done
}

@test "commit-msg warns with active issues when no issue found" {
  HOOK_BRANCH=main
  GH_STUB_OUTPUT="$(cat "${REPO_ROOT}/tests/fixtures/project-items.json")"
  export GH_STUB_OUTPUT
  write_msg $'feat: add thing\n'
  run --separate-stderr "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  [[ "$stderr" == *"no linked issue"* ]] || false
  [[ "$stderr" == *$'#1\tIn Progress\tSet up agentic development workflow'* ]] || false
  [ "$(cat "$MSG")" = 'feat: add thing' ]
}

@test "commit-msg passes valid message when gh is absent" {
  remove_gh
  HOOK_BRANCH=main
  write_msg $'feat: add thing\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
}

@test "commit-msg treats a line-leading #N as a git comment, not a reference" {
  write_msg $'feat: add thing\n\n#12\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  [ "$(cat "$MSG")" = $'feat: add thing\n\nRefs #12\n\n#12' ]
}

@test "commit-msg ignores git comment lines when finding the subject" {
  write_msg $'# leading comment\n\nfeat: add thing\n# Please enter the commit message\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  write_msg $'# chore: not the subject\nfeat: add thing\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  write_msg $'# feat: commented out\nAdded stuff\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
}

@test "commit-msg ignores everything below the scissors line" {
  write_msg $'feat: add thing\n# ------------------------ >8 ------------------------\ndiff --git a/x b/x\n+Refs #99\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 0 ]
  [ "$(head -3 "$MSG")" = $'feat: add thing\n\nRefs #12' ]
}

@test "commit-msg rejects empty message" {
  write_msg $'# only comments\n\n'
  run "$HOOK" "$MSG"
  [ "$status" -eq 1 ]
}
