#!/usr/bin/env bats
# Tests for scripts/git-hooks/pre-push.sh.

load helpers

setup() {
  HOOK="${REPO_ROOT}/scripts/git-hooks/pre-push.sh"
  SHA=1111111111111111111111111111111111111111
}

@test "pre-push refuses push to main" {
  run bash -c "printf 'refs/heads/x $SHA refs/heads/main $SHA\n' | '$HOOK' origin git@example.com:r.git"
  [ "$status" -eq 1 ]
  [[ "$output" == *main* ]] || false
}

@test "pre-push allows push to feature branch" {
  run bash -c "printf 'refs/heads/feat/1-x $SHA refs/heads/feat/1-x $SHA\n' | '$HOOK' origin git@example.com:r.git"
  [ "$status" -eq 0 ]
}

@test "pre-push refuses when any of several refs is main" {
  run bash -c "printf 'refs/heads/a $SHA refs/heads/a $SHA\nrefs/heads/b $SHA refs/heads/main $SHA\n' | '$HOOK' origin u"
  [ "$status" -eq 1 ]
}

@test "pre-push allows a branch merely named like main" {
  run bash -c "printf 'refs/heads/x $SHA refs/heads/feat/2-main $SHA\n' | '$HOOK' origin u"
  [ "$status" -eq 0 ]
}

@test "pre-push allows empty stdin" {
  run bash -c "'$HOOK' origin u </dev/null"
  [ "$status" -eq 0 ]
}
