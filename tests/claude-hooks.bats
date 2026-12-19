#!/usr/bin/env bats
# Tests for the Claude Code hooks in .claude/hooks/.

bats_require_minimum_version 1.5.0

load helpers

setup() {
  HOOKS="${REPO_ROOT}/.claude/hooks"
  BOARD_PROJECT_ENV="${BATS_TEST_TMPDIR}/project.env"
  printf 'PROJECT_OWNER=gsdevme\nPROJECT_NUMBER=2\n' >"$BOARD_PROJECT_ENV"
  export BOARD_PROJECT_ENV
  HOOK_BRANCH=feat/12-x
  export HOOK_BRANCH
  GH_STUB_OUTPUT="$(cat "${REPO_ROOT}/tests/fixtures/project-items.json")"
  export GH_STUB_OUTPUT
  setup_gh_stub
}

# Create an empty git repo with one commit at $BATS_TEST_TMPDIR/repo and cd
# into it.
make_repo() {
  local repo="${BATS_TEST_TMPDIR}/repo"
  git init -q "$repo"
  cd "$repo"
  git config user.email test@example.com
  git config user.name test
  git config commit.gpgsign false
  git config core.hooksPath /dev/null
  echo a >a.txt
  git add a.txt
  git commit -q -m "build: init"
}

# Add a commit to the current repo.
add_commit() {
  echo "$1" >>a.txt
  git commit -q -am "feat: $1"
}

# Print the additionalContext of a hook JSON response.
context_of() {
  jq -r '.hookSpecificOutput.additionalContext' <<<"$1"
}

# Run the pre-commit hook for a Bash command string in session s1.
run_pre_commit() {
  local input
  input="$(jq -nc --arg c "$1" '{session_id: "s1", tool_name: "Bash", tool_input: {command: $c}}')"
  run --separate-stderr "${HOOKS}/pre-commit-reconcile.sh" <<<"$input"
}

@test "session-start injects branch issue and active board items" {
  make_repo
  run --separate-stderr "${HOOKS}/session-start.sh" <<<'{"session_id":"s1","hook_event_name":"SessionStart","source":"startup"}'
  [ "$status" -eq 0 ]
  [ "$(jq -r '.hookSpecificOutput.hookEventName' <<<"$output")" = SessionStart ]
  ctx="$(context_of "$output")"
  [[ "$ctx" == *"#12"* ]] || false
  [[ "$ctx" == *$'#1\tIn Progress\tSet up agentic development workflow\t@gsdevme'* ]] || false
  [[ "$ctx" == *$'#3\tReady\tUnclaimed work\t(unassigned)'* ]] || false
  [[ "$ctx" == *"Assignees"* ]] || false
  [[ "$ctx" == *"In Progress"* ]] || false
  [[ "$ctx" != *"Finished work"* ]] || false
}

@test "session-start degrades when gh is absent" {
  make_repo
  remove_gh
  run --separate-stderr "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  [ "$status" -eq 0 ]
  [ -z "$stderr" ]
  jq -e . <<<"$output" >/dev/null
  [[ "$(context_of "$output")" == *feat/12-x* ]] || false
}

@test "session-start records the starting HEAD once per session" {
  make_repo
  start="$(git rev-parse HEAD)"
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  [ "$(head -n1 .git/claude-reconcile-s1)" = "$start" ]
  add_commit b
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1","source":"compact"}'
  [ "$(head -n1 .git/claude-reconcile-s1)" = "$start" ]
}

@test "session-start bounds gh calls with timeout when available" {
  make_repo
  local dir="${BATS_TEST_TMPDIR}/timeout-stub"
  mkdir -p "$dir"
  cat >"$dir/timeout" <<STUB
#!/usr/bin/env bash
echo "\$1" >"${BATS_TEST_TMPDIR}/timeout-called"
shift
exec "\$@"
STUB
  chmod +x "$dir/timeout"
  PATH="$dir:$PATH"
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  [ "$status" -eq 0 ]
  [ -s "${BATS_TEST_TMPDIR}/timeout-called" ]
  [[ "$(context_of "$output")" == *"In Progress"* ]] || false
}

@test "pre-commit hook injects reconcile instructions, active issues and staged files" {
  make_repo
  echo new >staged-file.txt
  git add staged-file.txt
  run_pre_commit 'git commit -m "feat: x"'
  [ "$status" -eq 0 ]
  [ "$(jq -r '.hookSpecificOutput.hookEventName' <<<"$output")" = PreToolUse ]
  [ "$(jq -r '.hookSpecificOutput.permissionDecision // "none"' <<<"$output")" = none ]
  ctx="$(context_of "$output")"
  [[ "$ctx" == *"Refs #"* ]] || false
  [[ "$ctx" == *"#12"* ]] || false
  [[ "$ctx" == *checklist* ]] || false
  [[ "$ctx" == *comment* ]] || false
  [[ "$ctx" == *"partially completes"* ]] || false
  [[ "$ctx" == *diverges* ]] || false
  [[ "$ctx" == *$'#1\tIn Progress\tSet up agentic development workflow'* ]] || false
  [[ "$ctx" == *staged-file.txt* ]] || false
}

@test "pre-commit hook degrades when gh is absent" {
  make_repo
  remove_gh
  run_pre_commit 'git commit -m "feat: x"'
  [ "$status" -eq 0 ]
  [ -z "$stderr" ]
  [[ "$(context_of "$output")" == *"Refs #"* ]] || false
}

@test "pre-commit hook ignores non-commit commands" {
  make_repo
  local cmd
  for cmd in 'git log --grep commit' 'echo "git commit"' 'git commit-tree HEAD^{tree}' \
    'git status' "echo 'a; git commit'" 'ls' \
    $'cat >notes.md <<\'EOF\'\nrun `git add . && git commit` later\nEOF' \
    $'cat <<-END\n\tgit commit -m x\n\tEND\necho done'; do
    run_pre_commit "$cmd"
    [ "$status" -eq 0 ]
    [ -z "$output" ] || { echo "triggered on: $cmd"; false; }
  done
}

@test "pre-commit hook triggers on commit forms" {
  make_repo
  local cmd
  for cmd in 'git -C x commit -m y' 'cd a && git commit' 'git commit' \
    'GIT_EDITOR=true git commit --amend' 'git add . ; git commit -am z' \
    'git -c user.name=x --no-pager commit -m y' \
    $'git commit -F - <<\'EOF\'\nfeat: x\nEOF'; do
    run_pre_commit "$cmd"
    [ "$status" -eq 0 ]
    [[ "$(context_of "$output")" == *"Refs #"* ]] || { echo "missed: $cmd"; false; }
  done
}

@test "stop hook fires once per new commit" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'

  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":false}'
  [ "$status" -eq 0 ]
  [ -z "$output" ]

  run_pre_commit 'git commit -m "feat: b"'
  add_commit b
  run --separate-stderr "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":false}'
  [ "$status" -eq 0 ]
  [ "$(jq -r .decision <<<"$output")" = block ]
  reason="$(jq -r .reason <<<"$output")"
  [[ "$reason" == *board-status.sh* ]] || false
  [[ "$reason" == *"/code-review medium --include-nits <PR>"* ]] || false
  [[ "$reason" == *"gh issue view"* ]] || false
  [[ "$reason" == *"marked important"* ]] || false
  [[ "$reason" == *"--match-head-commit <sha>"* ]] || false
  [[ "$reason" == *"gh pr edit <PR> --body-file"* ]] || false
  [[ "$reason" == *"start nothing else, and enter plan mode"* ]] || false
  [[ "$reason" != *"You merged a PR"* ]] || false

  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":false}'
  [ "$status" -eq 0 ]
  [ -z "$output" ]

  run_pre_commit 'git commit -m "feat: c"'
  add_commit c
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":true}'
  [ "$status" -eq 0 ]
  [ -z "$output" ]

  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ "$(jq -r .decision <<<"$output")" = block ]
}

@test "stop hook ignores HEAD moves that are not commits" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  add_commit pulled
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ "$status" -eq 0 ]
  [ -z "$output" ]
}

@test "stop hook stays silent when a flagged commit did not land" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'git commit -m "feat: rejected"'
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ -z "$output" ]
  add_commit pulled
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ -z "$output" ]
}

@test "stop hook fires once after gh pr create and points at the merge gate" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr create --fill'
  [ "$status" -eq 0 ]
  [ -z "$output" ]
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ "$(jq -r .decision <<<"$output")" = block ]
  reason="$(jq -r .reason <<<"$output")"
  [[ "$reason" == *"gh pr merge"* ]] || false
  [[ "$reason" != *"You merged a PR"* ]] || false
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ -z "$output" ]
}

@test "stop hook sends the agent to plan mode once after a confirmed merge" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr merge 7 --squash'
  [ "$status" -eq 0 ]
  [ -z "$output" ]
  grep -qx $'merge\t7\t' .git/claude-reconcile-s1
  export GH_STUB_OUTPUT=MERGED
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ "$(jq -r .decision <<<"$output")" = block ]
  reason="$(jq -r .reason <<<"$output")"
  [[ "$reason" == *"You merged a PR"* ]] || false
  [[ "$reason" == *"board-status.sh <N> Done"* ]] || false
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ -z "$output" ]
}

@test "stop hook prefers the merge reminder over a commit made in the same turn" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'git commit -m "fix: b"'
  add_commit b
  run_pre_commit 'gh pr checks 7 --watch && gh pr merge 7 --squash'
  export GH_STUB_OUTPUT=MERGED
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [[ "$(jq -r .reason <<<"$output")" == *"You merged a PR"* ]] || false
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ -z "$output" ]
}

@test "stop hook keeps the agent in the merge gate when the merge did not happen" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr checks 7 --watch && gh pr merge 7 --squash'
  export GH_STUB_OUTPUT=OPEN
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ "$(jq -r .decision <<<"$output")" = block ]
  reason="$(jq -r .reason <<<"$output")"
  [[ "$reason" == *"/code-review medium --include-nits <PR>"* ]] || false
  [[ "$reason" != *"You merged a PR"* ]] || false
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ -z "$output" ]
}

@test "stop hook falls back to the gate reminder when gh cannot confirm a merge" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr merge 7 --squash'
  export GH_STUB_EXIT=1 GH_STUB_OUTPUT=MERGED
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [[ "$(jq -r .reason <<<"$output")" != *"You merged a PR"* ]] || false

  run_pre_commit 'gh pr merge 7 --squash'
  remove_gh
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ "$(jq -r .decision <<<"$output")" = block ]
  [[ "$(jq -r .reason <<<"$output")" != *"You merged a PR"* ]] || false
}

@test "stop hook asks gh about the merged PR and repository" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr merge --squash -t "release notes" -R gsdevme/other 7'
  grep -qx $'merge\t7\tgsdevme/other' .git/claude-reconcile-s1
  local dir="${BATS_TEST_TMPDIR}/gh-view-stub"
  mkdir -p "$dir"
  cat >"$dir/gh" <<'STUB'
#!/usr/bin/env bash
[[ "$*" == "pr view 7 --json state --jq .state --repo gsdevme/other" ]] && echo MERGED
STUB
  chmod +x "$dir/gh"
  PATH="$dir:$PATH"
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [[ "$(jq -r .reason <<<"$output")" == *"You merged a PR"* ]] || false
}

@test "stop hook still gives the merge reminder once inside a stop-hook continuation" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'git commit -m "fix: b"'
  add_commit b
  run_pre_commit 'gh pr merge 7 --squash'
  export GH_STUB_OUTPUT=MERGED
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":true}'
  [ "$(jq -r .decision <<<"$output")" = block ]
  [[ "$(jq -r .reason <<<"$output")" == *"You merged a PR"* ]] || false
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":true}'
  [ -z "$output" ]
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ -z "$output" ]
}

@test "stop hook never gives the gate reminder inside a stop-hook continuation" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'git commit -m "fix: b"'
  add_commit b
  run_pre_commit 'gh pr create --fill'
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":true}'
  [ "$status" -eq 0 ]
  [ -z "$output" ]
  run_pre_commit 'gh pr merge 7 --squash'
  export GH_STUB_OUTPUT=OPEN
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":true}'
  [ -z "$output" ]
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1","stop_hook_active":true}'
  [ -z "$output" ]
}

@test "pre-commit hook records the current branch for gh pr merge without a PR argument" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr merge --squash --delete-branch'
  grep -qx $'merge\tfeat/12-x\t' .git/claude-reconcile-s1
}

@test "pre-commit hook skips redirections when finding the merged PR" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  local cmd
  for cmd in 'gh pr merge 7 --squash 2>&1' 'gh pr merge --squash >/dev/null 7' \
    'gh pr merge --squash > out.log 7' 'gh pr merge <in.txt 7 --squash' \
    'gh pr merge --squash 2>/dev/null 7' 'gh pr merge 2>&1 7' 'gh pr merge &>/dev/null 7' \
    'gh pr merge --squash >&2 7'; do
    printf '%s\n\n' "$(head -n1 .git/claude-reconcile-s1)" >.git/claude-reconcile-s1
    run_pre_commit "$cmd"
    grep -qx $'merge\t7\t' .git/claude-reconcile-s1 || { echo "wrong target for: $cmd"; cat .git/claude-reconcile-s1; false; }
  done
}

@test "pre-commit hook records the PR for a merge pinned to the reviewed head" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr merge 7 --squash --match-head-commit 0123abcd'
  grep -qx $'merge\t7\t' .git/claude-reconcile-s1
  printf '%s\n\n' "$(head -n1 .git/claude-reconcile-s1)" >.git/claude-reconcile-s1
  run_pre_commit 'gh pr merge --match-head-commit 0123abcd --squash 7'
  grep -qx $'merge\t7\t' .git/claude-reconcile-s1
}

@test "pre-commit hook does not flag gh pr commands other than create and merge" {
  make_repo
  run "${HOOKS}/session-start.sh" <<<'{"session_id":"s1"}'
  run_pre_commit 'gh pr view 7 --json mergeable'
  run_pre_commit 'echo "gh pr merge"'
  ! grep -q '^merge' .git/claude-reconcile-s1
  ! grep -qx pr .git/claude-reconcile-s1
}

@test "pre-commit hook records nothing without a recorded session" {
  make_repo
  run_pre_commit 'git commit -m "feat: x"'
  [ "$status" -eq 0 ]
  [ ! -e .git/claude-reconcile-s1 ]
}

@test "stop hook is silent without a recorded session" {
  make_repo
  add_commit b
  run "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"unknown"}'
  [ "$status" -eq 0 ]
  [ -z "$output" ]
}

@test "stop hook is silent outside a git repo" {
  cd "$BATS_TEST_TMPDIR"
  run --separate-stderr "${HOOKS}/stop-reconcile.sh" <<<'{"session_id":"s1"}'
  [ "$status" -eq 0 ]
  [ -z "$output" ]
  [ -z "$stderr" ]
}

@test "claude settings registers the three hooks" {
  local s="${REPO_ROOT}/.claude/settings.json"
  jq -e . "$s" >/dev/null
  [[ "$(jq -r '.hooks.SessionStart[0].hooks[0].command' "$s")" == *'"$CLAUDE_PROJECT_DIR"/.claude/hooks/session-start.sh' ]] || false
  [ "$(jq -r '.hooks.PreToolUse[0].matcher' "$s")" = Bash ]
  [[ "$(jq -r '.hooks.PreToolUse[0].hooks[0].command' "$s")" == *'"$CLAUDE_PROJECT_DIR"/.claude/hooks/pre-commit-reconcile.sh' ]] || false
  [[ "$(jq -r '.hooks.Stop[0].hooks[0].command' "$s")" == *'"$CLAUDE_PROJECT_DIR"/.claude/hooks/stop-reconcile.sh' ]] || false
}
