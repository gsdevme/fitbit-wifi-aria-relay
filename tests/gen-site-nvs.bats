#!/usr/bin/env bats
# Tests for scripts/gen-site-nvs.sh.

bats_require_minimum_version 1.5.0

load helpers

# Install the stub generator and the paths each test uses. The stub records its
# arguments to $ARGS and a copy of the CSV to $CAPTURED, then touches the
# output file, all under the per-test temporary directory.
setup() {
  SCRIPT="${REPO_ROOT}/scripts/gen-site-nvs.sh"
  CONF="${BATS_TEST_TMPDIR}/site-config.conf"
  OUT="${BATS_TEST_TMPDIR}/out/site-nvs.bin"
  CAPTURED="${BATS_TEST_TMPDIR}/captured.csv"
  ARGS="${BATS_TEST_TMPDIR}/args"
  local stub="${BATS_TEST_TMPDIR}/nvs-gen-stub"
  cat >"$stub" <<STUB
#!/usr/bin/env bash
printf '%s\n' "\$@" >"${ARGS}"
cp "\$2" "${CAPTURED}"
touch "\$3"
STUB
  chmod +x "$stub"
  NVS_PARTITION_GEN="$stub"
  export NVS_PARTITION_GEN
}

# Write a complete, valid site config to $CONF.
write_valid_conf() {
  printf '%s\n' \
    'wifi_ssid=Home Net' \
    'wifi_pass=placeholder-pass' \
    'allow_macs=00:00:00:00:00:01, 00:00:00:00:00:02' \
    'tx_power=34' >"$CONF"
}

# Read the stub's recorded arguments, one per line, into the array `args`
# (bash 3.2 has no mapfile).
read_args() {
  args=()
  local line
  while IFS= read -r line; do
    args+=("$line")
  done <"$ARGS"
}

# Assert the run failed with a gen-site-nvs message and never called the stub.
assert_rejected() {
  [ "$status" -ne 0 ]
  [[ "$output" == *gen-site-nvs:* ]] || false
  [ ! -e "$ARGS" ]
}

@test "generates CSV with namespace and string entries" {
  write_valid_conf
  run "$SCRIPT" "$CONF" "$OUT"
  [ "$status" -eq 0 ]
  expected=$(printf '%s\n' \
    'key,type,encoding,value' \
    'site,namespace,,' \
    'wifi_ssid,data,string,"Home Net"' \
    'wifi_pass,data,string,"placeholder-pass"' \
    'allow_macs,data,string,"00:00:00:00:00:01, 00:00:00:00:00:02"' \
    'tx_power,data,string,"34"')
  [ "$(cat "$CAPTURED")" = "$expected" ]
  read_args
  [ "${#args[@]}" -eq 4 ]
  [ "${args[0]}" = generate ]
  [ "${args[2]}" = "$OUT" ]
  [ "${args[3]}" = 0x4000 ]
  [ -f "$OUT" ]
}

@test "removes the temporary CSV on exit" {
  write_valid_conf
  run "$SCRIPT" "$CONF" "$OUT"
  [ "$status" -eq 0 ]
  read_args
  [ ! -e "${args[1]}" ]
}

@test "preserves passphrase bytes" {
  write_valid_conf
  printf '%s\n' 'wifi_pass= p,a"s=s ' >>"$CONF"
  sed -i.bak '/^wifi_pass=placeholder-pass$/d' "$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  [ "$status" -eq 0 ]
  grep -qxF 'wifi_pass,data,string," p,a""s=s "' "$CAPTURED"
}

@test "trims keys" {
  write_valid_conf
  printf '%s\n' '  ap_hidden  =1' >>"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  [ "$status" -eq 0 ]
  grep -qxF 'ap_hidden,data,string,"1"' "$CAPTURED"
}

@test "skips comments, blank lines and CRLF endings" {
  printf '%s\r\n' \
    '# a comment' \
    '' \
    'wifi_ssid=Home' \
    '   # indented comment' \
    'wifi_pass=placeholder-pass' \
    'allow_macs=00:00:00:00:00:01' \
    'tx_power=34' >"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  [ "$status" -eq 0 ]
  expected=$(printf '%s\n' \
    'key,type,encoding,value' \
    'site,namespace,,' \
    'wifi_ssid,data,string,"Home"' \
    'wifi_pass,data,string,"placeholder-pass"' \
    'allow_macs,data,string,"00:00:00:00:00:01"' \
    'tx_power,data,string,"34"')
  [ "$(cat "$CAPTURED")" = "$expected" ]
}

@test "omits keys with empty values" {
  write_valid_conf
  printf '%s\n' 'bssid=' >>"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  [ "$status" -eq 0 ]
  run grep -q '^bssid,' "$CAPTURED"
  [ "$status" -ne 0 ]
}

@test "rejects unknown key" {
  write_valid_conf
  printf '%s\n' 'colour=blue' >>"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  assert_rejected
  [[ "$output" == *colour* ]] || false
}

@test "rejects key containing spaces" {
  write_valid_conf
  printf '%s\n' 'wifi_ssid wifi_pass=x' >>"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  assert_rejected
  [[ "$output" == *"invalid key"* ]] || false
}

@test "rejects duplicate key" {
  write_valid_conf
  printf '%s\n' 'tx_power=40' >>"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  assert_rejected
  [[ "$output" == *tx_power* ]] || false
}

@test "rejects line without =" {
  write_valid_conf
  printf '%s\n' 'just some text' >>"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  assert_rejected
}

@test "rejects missing required key" {
  local key
  for key in wifi_ssid wifi_pass allow_macs tx_power; do
    write_valid_conf
    sed -i.bak "/^${key}=/d" "$CONF"
    rm -f "$ARGS"
    run "$SCRIPT" "$CONF" "$OUT"
    assert_rejected
    [[ "$output" == *"$key"* ]] || false
  done
}

@test "rejects required key with empty value" {
  write_valid_conf
  sed -i.bak 's/^tx_power=.*/tx_power=/' "$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  assert_rejected
  [[ "$output" == *tx_power* ]] || false
}

@test "fails when input file is missing" {
  run "$SCRIPT" "${BATS_TEST_TMPDIR}/nope.conf" "$OUT"
  assert_rejected
}

@test "rejects a CHANGE_ME placeholder value" {
  write_valid_conf
  sed -i.bak 's/^wifi_ssid=.*/wifi_ssid=my-CHANGE_ME-net/' "$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  assert_rejected
  [[ "$output" == *"gen-site-nvs: ${CONF}:1: wifi_ssid still has a placeholder value"* ]] || false
}

@test "example file is rejected until edited" {
  local example="${REPO_ROOT}/site-config.conf.example"
  run "$SCRIPT" "$example" "$OUT"
  assert_rejected
  [[ "$output" == *"still has a placeholder value"* ]] || false

  sed 's/CHANGE_ME[A-Z0-9_]*/edited-value/' "$example" >"$CONF"
  run "$SCRIPT" "$CONF" "$OUT"
  [ "$status" -eq 0 ]
  [ -f "$OUT" ]
}

@test "writes site-nvs.bin in the current directory by default" {
  write_valid_conf
  cd "$BATS_TEST_TMPDIR"
  run "$SCRIPT" "$CONF"
  [ "$status" -eq 0 ]
  read_args
  [ "${args[2]}" = site-nvs.bin ]
  [ -f "${BATS_TEST_TMPDIR}/site-nvs.bin" ]
}

@test "real site config is gitignored" {
  git -C "$REPO_ROOT" check-ignore -q site-config.conf
  git -C "$REPO_ROOT" check-ignore -q site-config.conf.bak
  git -C "$REPO_ROOT" check-ignore -q 'site-config.conf~'
  run git -C "$REPO_ROOT" check-ignore -q site-config.conf.example
  [ "$status" -ne 0 ]
}

@test "generated image and legacy site config are gitignored" {
  git -C "$REPO_ROOT" check-ignore -q site-nvs.bin
  git -C "$REPO_ROOT" check-ignore -q sdkconfig.local
}

@test "site_config component header is not gitignored" {
  run git -C "$REPO_ROOT" check-ignore -q components/site_config/include/site_config.h
  [ "$status" -ne 0 ]
}
