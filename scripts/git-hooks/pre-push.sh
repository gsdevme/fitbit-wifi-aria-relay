#!/usr/bin/env bash
# Git pre-push hook: refuse to push directly to `main`.
#
# Usage: pre-push.sh <remote-name> <remote-url>   (git supplies both)
#
# Reads git's pre-push stdin, one `<local-ref> <local-sha> <remote-ref>
# <remote-sha>` line per ref being pushed, and exits 1 if any remote ref is
# `refs/heads/main`. Changes reach `main` only through a pull request.

set -euo pipefail

# Entry point. Arguments are accepted for git's calling convention but unused.
main() {
  local local_ref remote_ref
  while read -r local_ref _ remote_ref _; do
    if [[ "$remote_ref" == "refs/heads/main" ]]; then
      printf 'pre-push: refusing to push %s to main; open a pull request instead.\n' "$local_ref" >&2
      exit 1
    fi
  done
  exit 0
}

main "$@"
