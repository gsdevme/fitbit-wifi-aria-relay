#!/usr/bin/env bash
# Claude Code PreToolUse hook (matcher: Bash): reconcile a commit with its
# issue before it is made.
#
# When the Bash command runs `git commit`, injects the branch's linked issue,
# the board's active issues and the staged file list, with instructions to
# reference the issue (`Refs #N`) and to update it when the commit completes,
# partially completes or diverges from it. Any other command gets no output.
#
# Also flags the session's reconcile state file (see `reconcile_state_file`
# in lib.sh) with `commit` for `git commit`, `pr` for `gh pr create` and
# `merge<TAB><pr><TAB><repo>` for `gh pr merge`, so the Stop hook reminds only
# after real commits, a new PR or a merge, never after a pull, checkout or
# rebase. This hook runs before the command, so a flag only says the command
# was attempted: the Stop hook checks HEAD for commits and asks `gh` whether
# the PR really merged before it treats a merge as done.
#
# Non-blocking: never returns a permission decision and always exits 0. The
# context is advisory; the commit-msg git hook is what enforces `Refs #N`.

set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source-path=SCRIPTDIR source=lib.sh
source "${SCRIPT_DIR}/lib.sh"

# Print a command line with every here-document body removed, keeping the
# line that opens it and dropping lines up to and including its delimiter.
#
# Arguments:
#   $1 - command line
strip_heredocs() {
  awk '
    delim != "" {
      line = $0
      sub(/^\t+/, "", line)
      if (line == delim) delim = ""
      next
    }
    {
      print
      if (match($0, /<<-?[ \t]*["\047]?[A-Za-z_][A-Za-z0-9_]*/)) {
        delim = substr($0, RSTART, RLENGTH)
        sub(/^<<-?[ \t]*["\047]?/, "", delim)
      }
    }
  ' <<<"$1"
}

# Print each simple command of a shell command line on its own line, with
# leading VAR=value assignments removed.
#
# Here-document bodies are dropped and quoted strings blanked first so
# `echo "git commit"` or a heredoc mentioning it does not match, then the line
# is split on `;`, `&`, `|`, parentheses, backticks and newlines.
#
# Arguments:
#   $1 - command line
command_segments() {
  local cmd segment i
  local -a words
  cmd="$(strip_heredocs "$1" | sed -E "s/'[^']*'/Q/g; s/\"([^\"\\\\]|\\\\.)*\"/Q/g")"
  while IFS= read -r segment; do
    read -ra words <<<"$segment"
    i=0
    while ((i < ${#words[@]})) && [[ "${words[$i]}" =~ ^[A-Za-z_][A-Za-z0-9_]*= ]]; do
      i=$((i + 1))
    done
    ((i < ${#words[@]})) && printf '%s\n' "${words[*]:i}"
  done < <(tr ';&|()`' '\n' <<<"$cmd")
  return 0
}

# Succeed when a shell command line invokes `git commit` as a command.
#
# Within each of `command_segments`, git's global options (`-C <path>`,
# `-c <k=v>`, `--no-pager`, ...) are skipped; the next word must be exactly
# `commit`, which excludes `commit-tree` and `log --grep commit`.
#
# Arguments:
#   $1 - command line
is_git_commit() {
  local segment i
  local -a words
  while IFS= read -r segment; do
    read -ra words <<<"$segment"
    i=0
    [[ "${words[$i]:-}" == git ]] || continue
    i=$((i + 1))
    while ((i < ${#words[@]})); do
      if [[ "${words[$i]}" =~ ^[0-9]*[\<\>]+$ ]]; then
        i=$((i + 2))
        continue
      fi
      if [[ "${words[$i]}" =~ ^[0-9]*[\<\>] ]]; then
        i=$((i + 1))
        continue
      fi
      case "${words[$i]}" in
        -C | -c | --git-dir | --work-tree | --namespace | --exec-path | --config-env) i=$((i + 2)) ;;
        -*) i=$((i + 1)) ;;
        *) break ;;
      esac
    done
    [[ "${words[$i]:-}" == commit ]] && return 0
  done < <(command_segments "$1")
  return 1
}

# Succeed when a shell command line runs `gh pr <subcommand>`.
#
# Arguments:
#   $1 - command line
#   $2 - gh pr subcommand, e.g. create or merge
is_gh_pr() {
  local segment
  while IFS= read -r segment; do
    [[ "$segment" == "gh pr $2" || "$segment" == "gh pr $2 "* ]] && return 0
  done < <(command_segments "$1")
  return 1
}

# Print `<pr><TAB><repo>` for the first `gh pr merge` in a command line, or
# nothing when there is none. `<pr>` is the number, URL or branch argument,
# or the current branch when the argument is omitted (or quoted, since
# `command_segments` blanks quoted strings); `<repo>` is the `-R`/`--repo`
# value or empty. Values of flags that take one (`--match-head-commit <sha>`,
# `-t <subject>`, ...) and redirections (`2>&1`, `>/dev/null`, `> file`,
# `<file`) are never taken as the PR. File-descriptor duplications are removed
# before splitting, because `command_segments` splits on `&`.
#
# Arguments:
#   $1 - command line
gh_pr_merge_target() {
  local segment pr repo i
  local -a words
  while IFS= read -r segment; do
    [[ "$segment" == "gh pr merge" || "$segment" == "gh pr merge "* ]] || continue
    read -ra words <<<"$segment"
    pr="" repo="" i=3
    while ((i < ${#words[@]})); do
      if [[ "${words[$i]}" =~ ^[0-9]*[\<\>]+$ ]]; then
        i=$((i + 2))
        continue
      fi
      if [[ "${words[$i]}" =~ ^[0-9]*[\<\>] ]]; then
        i=$((i + 1))
        continue
      fi
      case "${words[$i]}" in
        -R | --repo) repo="${words[$((i + 1))]:-}" i=$((i + 2)) ;;
        --repo=*) repo="${words[$i]#--repo=}" i=$((i + 1)) ;;
        -A | --author-email | -b | --body | -F | --body-file | -t | --subject | --match-head-commit) i=$((i + 2)) ;;
        -*) i=$((i + 1)) ;;
        *)
          [[ -z "$pr" ]] && pr="${words[$i]}"
          i=$((i + 1))
          ;;
      esac
    done
    [[ "$pr" == Q ]] && pr=""
    [[ "$repo" == Q ]] && repo=""
    [[ -n "$pr" ]] || pr="$(hook_branch)"
    printf '%s\t%s\n' "$pr" "$repo"
    return 0
  done < <(command_segments "$(sed -E 's/[0-9]*[<>]&[0-9]*-?//g; s/&>/>/g' <<<"$1")")
  return 0
}

# Entry point.
main() {
  command -v jq >/dev/null 2>&1 || exit 0
  local input command session branch issue active staged ctx
  input="$(cat)"
  command="$(hook_field "$input" .tool_input.command)"
  session="$(hook_field "$input" .session_id)"
  if is_gh_pr "$command" create; then
    hook_cd "$input"
    record_reconcile_flag "$session" pr
  fi
  if is_gh_pr "$command" merge; then
    hook_cd "$input"
    record_reconcile_flag "$session" "merge"$'\t'"$(gh_pr_merge_target "$command")"
  fi
  is_git_commit "$command" || exit 0
  hook_cd "$input"
  record_reconcile_flag "$session" commit

  branch="$(hook_branch)"
  issue="$(issue_from_branch "$branch")"
  active="$(bounded_active_issues)"
  staged="$(git diff --cached --name-only 2>/dev/null || true)"

  ctx="About to run git commit. Reconcile it with the issue it belongs to:"
  ctx+=$'\n'"1. Confirm which issue this commit belongs to and include \`Refs #N\` in the message, or state why no issue applies."
  if [[ -n "$issue" ]]; then
    ctx+=" Branch ${branch} is linked to #${issue}."
  fi
  ctx+=$'\n'"2. Note whether the staged work completes, partially completes or diverges from that issue, and update the issue to match: tick its checklist items that are now done, and comment on what was done, what remains or how the work diverged."
  ctx+=$'\n\nActive issues (#N, Status, Title, Assignees):\n'"${active:-(board unavailable)}"
  ctx+=$'\n\nStaged files:\n'"${staged:-(none staged)}"

  emit_context PreToolUse "$ctx"
}

main "$@"
