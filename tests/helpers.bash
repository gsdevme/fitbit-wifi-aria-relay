#!/usr/bin/env bash
# Shared bats helpers.
#
# Provides a stub `gh` CLI so tests never touch the network, and a way to make
# `gh` unresolvable to exercise the "gh unavailable" degradation path.

REPO_ROOT="$(cd "$(dirname "${BATS_TEST_FILENAME}")/.." && pwd)"
export REPO_ROOT

# Put a fake `gh` first on PATH. It prints $GH_STUB_OUTPUT and exits with
# $GH_STUB_EXIT (default 0), regardless of arguments.
setup_gh_stub() {
  local dir="${BATS_TEST_TMPDIR}/gh-stub"
  mkdir -p "$dir"
  cat >"$dir/gh" <<'STUB'
#!/usr/bin/env bash
printf '%s\n' "${GH_STUB_OUTPUT:-}"
exit "${GH_STUB_EXIT:-0}"
STUB
  chmod +x "$dir/gh"
  PATH="$dir:$PATH"
  export PATH
}

# Make `gh` resolve to nothing. Every PATH entry that contains a `gh` is
# replaced by a shadow directory symlinking all of its other executables, so
# unrelated tools (jq, git, ...) remain available.
remove_gh() {
  local new_path="" entry shadow file i=0
  local IFS=:
  for entry in $PATH; do
    if [[ -n "$entry" && -e "$entry/gh" ]]; then
      i=$((i + 1))
      shadow="${BATS_TEST_TMPDIR}/no-gh-$i"
      mkdir -p "$shadow"
      for file in "$entry"/*; do
        [[ "$(basename "$file")" == gh ]] && continue
        ln -sf "$file" "$shadow/"
      done
      entry="$shadow"
    fi
    new_path="${new_path:+$new_path:}$entry"
  done
  PATH="$new_path"
  export PATH
  hash -r
}
