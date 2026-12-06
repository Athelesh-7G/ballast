# scripts/lib/target-clean.sh (sourced): block-start cleanliness check over the output of
# "scripts/target/cond-trial.sh check; keephot.sh check" (sections "check: <name>:" each followed by its entries or by
# the single line "  none"). PROMPT 24: the earlier test (at least two "  none" lines) let a block start with 5 stale
# /dev/shmem harness objects (processes none + spinhot none = 2).
#   target_clean_ok SECTION... < check-output    exit 0 only if every named section is present and holds exactly
#                                                 one line, "  none"; prints the offending section otherwise
target_clean_ok() {
  local out; out="$(cat)"
  local s body
  for s in "$@"; do
    grep -qx "check: ${s}:" <<< "${out}" || { echo "target_clean_ok: section ${s} missing"; return 1; }
    body="$(awk -v h="check: ${s}:" '$0 == h {on = 1; next} /^check: / {on = 0} on' <<< "${out}")"
    [ "${body}" = "  none" ] || { echo "target_clean_ok: section ${s} not empty:"; sed 's/^/  | /' <<< "${body}"; return 1; }
  done
  return 0
}
