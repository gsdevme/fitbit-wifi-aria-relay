#!/usr/bin/env bats
# Tests for scripts/setup-github.sh.

bats_require_minimum_version 1.5.0

load helpers

# Put a fake `gh` first on PATH that logs every call to $GH_CALLS, one call
# per line, and succeeds.
setup_logging_stub() {
  local dir="${BATS_TEST_TMPDIR}/gh-logging-stub"
  mkdir -p "$dir"
  cat >"$dir/gh" <<'STUB'
#!/usr/bin/env bash
printf '%s\n' "$*" >>"$GH_CALLS"
STUB
  chmod +x "$dir/gh"
  PATH="$dir:$PATH"
  export PATH
}

setup() {
  GH_CALLS="${BATS_TEST_TMPDIR}/gh-calls"
  export GH_CALLS
  setup_logging_stub
}

@test "settings lets Actions open PRs and keeps the default token read-only" {
  run --separate-stderr "${REPO_ROOT}/scripts/setup-github.sh" settings
  [ "$status" -eq 0 ]
  local call
  call="$(grep '^api -X PUT repos/gsdevme/fitbit-wifi-aria-relay/actions/permissions/workflow ' "$GH_CALLS")"
  [[ " $call " == *" -f default_workflow_permissions=read "* ]] || false
  [[ " $call " == *" -F can_approve_pull_request_reviews=true "* ]] || false
}

@test "settings still configures squash-only merges" {
  run --separate-stderr "${REPO_ROOT}/scripts/setup-github.sh" settings
  [ "$status" -eq 0 ]
  grep -q '^repo edit gsdevme/fitbit-wifi-aria-relay --enable-squash-merge ' "$GH_CALLS"
  grep -q '^api -X PATCH repos/gsdevme/fitbit-wifi-aria-relay ' "$GH_CALLS"
}
