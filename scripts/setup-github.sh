#!/usr/bin/env bash
#
# Idempotent GitHub setup for gsdevme/fitbit-wifi-aria-relay.
#
# Configures the repository merge settings, the label set, the "Aria Relay"
# Projects v2 board and the main-branch ruleset. Every subcommand can be run
# repeatedly; it converges on the desired state and leaves it alone once there.
#
# Usage: scripts/setup-github.sh <settings|labels|project|protect|all>
#
#   settings  squash-merge only, PR title/body as squash message, delete
#             branch on merge; let Actions create and approve PRs
#             (release-please needs to create them) while the default
#             token stays read-only, as each workflow declares its own
#             permissions
#   labels    create or update the workflow labels
#   project   find or create the board, set its Status options, link it to
#             the repository and write .github/project.env
#   protect   create or update the "main-protection" ruleset (run only once
#             the pr-lint, gitleaks and ci checks exist)
#   all       settings, labels and project (not protect)
#
# Requires: gh (authenticated with repo and project scopes), jq.

set -euo pipefail

readonly OWNER="gsdevme"
readonly REPO_NAME="fitbit-wifi-aria-relay"
readonly REPO="${OWNER}/${REPO_NAME}"
readonly PROJECT_TITLE="Aria Relay"
readonly RULESET_NAME="main-protection"
readonly STATUS_OPTIONS=("Backlog" "Ready" "In Progress" "In Review" "Done")
readonly STATUS_COLORS=("GRAY" "BLUE" "YELLOW" "PURPLE" "GREEN")
readonly REQUIRED_CHECKS=("pr-lint" "gitleaks" "ci")

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
readonly ROOT_DIR
readonly PROJECT_ENV="${ROOT_DIR}/.github/project.env"

#
# Print a progress message to stderr.
#
log() {
  printf '%s\n' "$*" >&2
}

#
# Restrict merges to squash, use the PR title and body as the squash commit
# message, and delete head branches after merge. Allow GITHUB_TOKEN to
# create and approve pull requests so release-please can open its release
# PR, keeping the token's default permissions read-only. GitHub has no
# create-only option. Approval by Actions is harmless while main-protection
# requires 0 approvals; raising that count would let any workflow with
# pull-requests: write satisfy it.
#
cmd_settings() {
  log "settings: configuring merge options on ${REPO}"
  gh repo edit "${REPO}" \
    --enable-squash-merge \
    --enable-merge-commit=false \
    --enable-rebase-merge=false \
    --delete-branch-on-merge >/dev/null
  gh api -X PATCH "repos/${REPO}" \
    -f squash_merge_commit_title=PR_TITLE \
    -f squash_merge_commit_message=PR_BODY >/dev/null
  gh api -X PUT "repos/${REPO}/actions/permissions/workflow" \
    -f default_workflow_permissions=read \
    -F can_approve_pull_request_reviews=true >/dev/null
}

#
# Create or update every label used by the workflow. `--force` updates the
# colour and description of a label that already exists.
#
cmd_labels() {
  log "labels: syncing labels on ${REPO}"
  local entry name color description
  local -a labels=(
    "type:feat|1d76db|New functionality"
    "type:fix|d73a4a|Bug fix"
    "type:docs|0075ca|Documentation"
    "type:ci|5319e7|CI, tooling and repository automation"
    "epic|3e4b9e|Tracks a multi-issue piece of work"
    "no-linked-issue|fbca04|PR does not reference an issue"
    "dependencies|0366d6|Dependency update"
  )
  for entry in "${labels[@]}"; do
    IFS='|' read -r name color description <<<"${entry}"
    gh label create "${name}" --repo "${REPO}" --color "${color}" \
      --description "${description}" --force >/dev/null
  done
}

#
# Print the number of the project titled PROJECT_TITLE owned by OWNER, or
# nothing when it does not exist.
#
find_project_number() {
  gh project list --owner "${OWNER}" --limit 100 --format json |
    jq -r --arg title "${PROJECT_TITLE}" \
      '.projects[] | select(.title == $title) | .number' | head -n 1
}

#
# Make the built-in Status field carry exactly STATUS_OPTIONS, in order.
# Leaves the field untouched when it already matches. Replacing options
# discards item assignments to removed options, which is acceptable because
# the option names are fixed by the workflow.
#
# Arguments: $1 project number
#
sync_status_field() {
  local number="$1" field current desired options_json
  field="$(gh project field-list "${number}" --owner "${OWNER}" --format json |
    jq -c '.fields[] | select(.name == "Status")')"
  current="$(jq -c '[.options[].name]' <<<"${field}")"
  desired="$(printf '%s\n' "${STATUS_OPTIONS[@]}" | jq -R . | jq -sc .)"
  if [[ "${current}" == "${desired}" ]]; then
    log "project: Status options already correct"
    return
  fi
  log "project: setting Status options to ${desired}"
  options_json="$(
    for i in "${!STATUS_OPTIONS[@]}"; do
      jq -n --arg name "${STATUS_OPTIONS[$i]}" --arg color "${STATUS_COLORS[$i]}" \
        '{name: $name, color: $color, description: ""}'
    done | jq -sc .
  )"
  jq -n --arg fieldId "$(jq -r '.id' <<<"${field}")" --argjson options "${options_json}" '{
      query: "mutation($fieldId: ID!, $options: [ProjectV2SingleSelectFieldOptionInput!]) { updateProjectV2Field(input: {fieldId: $fieldId, singleSelectOptions: $options}) { projectV2Field { ... on ProjectV2SingleSelectField { id } } } }",
      variables: {fieldId: $fieldId, options: $options}
    }' | gh api graphql --input - >/dev/null
}

#
# Link the project to the repository unless it is already linked.
#
# Arguments: $1 project number
#
link_project() {
  local number="$1" linked
  linked="$(jq -n --arg owner "${OWNER}" --arg name "${REPO_NAME}" '{
      query: "query($owner: String!, $name: String!) { repository(owner: $owner, name: $name) { projectsV2(first: 100) { nodes { number owner { ... on User { login } ... on Organization { login } } } } } }",
      variables: {owner: $owner, name: $name}
    }' | gh api graphql --input - |
    jq -r --argjson n "${number}" --arg owner "${OWNER}" \
      '.data.repository.projectsV2.nodes[] | select(.number == $n and .owner.login == $owner) | .number')"
  if [[ -n "${linked}" ]]; then
    log "project: already linked to ${REPO}"
    return
  fi
  log "project: linking #${number} to ${REPO}"
  gh project link "${number}" --owner "${OWNER}" --repo "${REPO}" >/dev/null
}

#
# Write .github/project.env, rewriting it only when its content changes.
#
# Arguments: $1 project number
#
write_project_env() {
  local number="$1" content
  content="$(printf 'PROJECT_OWNER=%s\nPROJECT_NUMBER=%s' "${OWNER}" "${number}")"
  if [[ -f "${PROJECT_ENV}" && "$(cat "${PROJECT_ENV}")" == "${content}" ]]; then
    log "project: ${PROJECT_ENV#"${ROOT_DIR}/"} already up to date"
    return
  fi
  mkdir -p "$(dirname "${PROJECT_ENV}")"
  printf '%s\n' "${content}" >"${PROJECT_ENV}"
  log "project: wrote ${PROJECT_ENV#"${ROOT_DIR}/"}"
}

#
# Find or create the board, then converge its Status field, repository link
# and the committed project.env.
#
cmd_project() {
  local number
  number="$(find_project_number)"
  if [[ -z "${number}" ]]; then
    log "project: creating \"${PROJECT_TITLE}\""
    number="$(gh project create --owner "${OWNER}" --title "${PROJECT_TITLE}" \
      --format json | jq -r '.number')"
  else
    log "project: found \"${PROJECT_TITLE}\" as #${number}"
  fi
  sync_status_field "${number}"
  link_project "${number}"
  write_project_env "${number}"
}

#
# Print the JSON body for the main-protection ruleset: PR required with no
# approvals, the required status checks, no force pushes and no deletion.
#
ruleset_body() {
  printf '%s\n' "${REQUIRED_CHECKS[@]}" | jq -R '{context: .}' | jq -s \
    --arg name "${RULESET_NAME}" '{
      name: $name,
      target: "branch",
      enforcement: "active",
      conditions: {ref_name: {include: ["~DEFAULT_BRANCH"], exclude: []}},
      rules: [
        {type: "pull_request", parameters: {
          required_approving_review_count: 0,
          dismiss_stale_reviews_on_push: false,
          require_code_owner_review: false,
          require_last_push_approval: false,
          required_review_thread_resolution: false
        }},
        {type: "required_status_checks", parameters: {
          strict_required_status_checks_policy: false,
          required_status_checks: .
        }},
        {type: "non_fast_forward"},
        {type: "deletion"}
      ]
    }'
}

#
# Create the main-protection ruleset, or update it in place when a ruleset
# with that name already exists.
#
cmd_protect() {
  local id
  id="$(gh api "repos/${REPO}/rulesets" |
    jq -r --arg name "${RULESET_NAME}" '.[] | select(.name == $name) | .id' | head -n 1)"
  if [[ -z "${id}" ]]; then
    log "protect: creating ruleset ${RULESET_NAME}"
    ruleset_body | gh api -X POST "repos/${REPO}/rulesets" --input - >/dev/null
  else
    log "protect: updating ruleset ${RULESET_NAME} (#${id})"
    ruleset_body | gh api -X PUT "repos/${REPO}/rulesets/${id}" --input - >/dev/null
  fi
}

#
# Print usage and exit non-zero.
#
usage() {
  sed -n '9,22p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2
  exit 64
}

#
# Dispatch the requested subcommand.
#
main() {
  case "${1:-}" in
    settings) cmd_settings ;;
    labels) cmd_labels ;;
    project) cmd_project ;;
    protect) cmd_protect ;;
    all)
      cmd_settings
      cmd_labels
      cmd_project
      ;;
    *) usage ;;
  esac
}

main "$@"
