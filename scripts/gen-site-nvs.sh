#!/usr/bin/env bash
# Build the `site` NVS partition image from a site-config file.
#
# Usage: gen-site-nvs.sh [INPUT] [OUTPUT]
#   INPUT  - site-config file (default: site-config.conf)
#   OUTPUT - NVS image to write (default: site-nvs.bin, in the current
#            directory); its directory is created if needed
#
# The input holds `key=value` lines; blank lines and lines starting with `#`
# are ignored and CRLF endings are accepted. Keys are trimmed, values are kept
# byte for byte (only a trailing `\r` is stripped), and a key with an empty
# value is left out of the image. This script checks only the shape of the
# file: known keys, no duplicates, required keys present, and no value still
# holding the example's CHANGE_ME placeholder. The firmware's site_config
# parser validates the values themselves.
#
# The entries are written to a temporary CSV in input order and passed to
# `$NVS_PARTITION_GEN generate <csv> <OUTPUT> 0x4000`. NVS_PARTITION_GEN
# defaults to `python3 -m esp_idf_nvs_partition_gen` and is word-split.
#
# Exits non-zero with a `gen-site-nvs: ...` message on stderr when the input is
# missing or malformed.

set -euo pipefail

readonly KNOWN_KEYS="wifi_ssid wifi_pass bssid allow_macs tx_power ap_hidden"
readonly REQUIRED_KEYS="wifi_ssid wifi_pass allow_macs tx_power"
readonly NVS_SIZE=0x4000

# Print an error to stderr and exit 1.
#
# Arguments:
#   $1 - message
die() {
  printf 'gen-site-nvs: %s\n' "$1" >&2
  exit 1
}

# Succeed when a word appears in a space-separated list.
#
# Arguments:
#   $1 - word
#   $2 - space-separated list
in_list() {
  [[ " $2 " == *" $1 "* ]]
}

# Strip leading and trailing whitespace and print the result.
#
# Arguments:
#   $1 - text
trim() {
  local s="$1"
  s="${s#"${s%%[![:space:]]*}"}"
  s="${s%"${s##*[![:space:]]}"}"
  printf '%s' "$s"
}

# Print one CSV string entry, doubling any `"` in the value.
#
# Arguments:
#   $1 - key
#   $2 - value
csv_row() {
  printf '%s,data,string,"%s"\n' "$1" "${2//\"/\"\"}"
}

# Parse the site-config file and write the NVS CSV.
#
# Arguments:
#   $1 - input file
#   $2 - CSV file to write
write_csv() {
  local input="$1" csv="$2"
  local line key value seen="" present="" n=0 required

  printf 'key,type,encoding,value\nsite,namespace,,\n' >"$csv"

  while IFS= read -r line || [[ -n "$line" ]]; do
    n=$((n + 1))
    line="${line%$'\r'}"
    [[ -z "$(trim "$line")" || "$(trim "$line")" == \#* ]] && continue
    [[ "$line" == *=* ]] || die "${input}:${n}: expected key=value"

    key="$(trim "${line%%=*}")"
    value="${line#*=}"
    [[ $key =~ ^[a-z_]+$ ]] || die "${input}:${n}: invalid key '${key}'"
    in_list "$key" "$KNOWN_KEYS" || die "${input}:${n}: unknown key '${key}'"
    in_list "$key" "$seen" && die "${input}:${n}: duplicate key '${key}'"
    seen+=" $key"

    [[ -z "$value" ]] && continue
    [[ "$value" == *CHANGE_ME* ]] && die "${input}:${n}: ${key} still has a placeholder value"
    present+=" $key"
    csv_row "$key" "$value" >>"$csv"
  done <"$input"

  for required in $REQUIRED_KEYS; do
    in_list "$required" "$present" || die "${input}: missing required key '${required}'"
  done
}

# Entry point.
#
# Arguments:
#   $1 - input file (optional)
#   $2 - output image (optional)
main() {
  local input="${1:-site-config.conf}" output="${2:-site-nvs.bin}"
  local -a generator
  read -r -a generator <<<"${NVS_PARTITION_GEN:-python3 -m esp_idf_nvs_partition_gen}"

  [[ -f "$input" ]] || die "input file not found: ${input}"

  CSV="$(mktemp "${TMPDIR:-/tmp}/site-nvs-csv.XXXXXX")"
  trap 'rm -f "$CSV"' EXIT

  write_csv "$input" "$CSV"
  mkdir -p "$(dirname "$output")"
  "${generator[@]}" generate "$CSV" "$output" "$NVS_SIZE"
}

main "$@"
