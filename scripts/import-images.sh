#!/usr/bin/env bash
# scripts/import-images.sh: idempotent import of LOCKED container images into the QNX target (A5).
#
#   scripts/import-images.sh [--lock PATH] [--verify-only] (--all | <name>...)
#
# For each entry of workloads/images.lock.json (or --lock PATH; used only by negative tests):
#   1. the archive build/images/<archive> must exist and its SHA-256 must equal archive_sha256,
#      else exit 3 (nothing copied). Import never rebuilds.
#   2. the target image list (qcmctl image list -O json, as root) decides:
#      present with the locked image ID      -> skip ("already present")
#      present with any other ID              -> exit 4, nothing changed
#      absent                                 -> put to /data/var/ballast_stage/, check the copy's
#                                                SHA-256, qcmctl image import -n <image_ref> <abs path>,
#                                                verify, then delete the staged archive.
#   "Locked image ID" means BOTH: spec.image == image_id (config digest; table IMAGE ID is its
#   first 12 hex) AND repo_digests contains manifest_digest (proven in A5 Task 1(c)).
# Failure recovery (import error or post-import mismatch): keep the staged archive, log the full
# target image list, and remove the image under <image_ref> ONLY if this invocation confirmed the
# ref absent immediately before its own import (ownership); removal is by image_ref (never by ID,
# which other refs could share) and is verified. Then exit 5, with no further imports in this run.
# If safe removal cannot be proven: exit 6 with the exact target state. Never retries.
# --verify-only: report lock-vs-target for every selected entry; change nothing; exit 0 only if all
#   are present with the locked ID (else 1).
# Exit codes: 0 ok, 1 verify-only mismatch, 2 usage, 3 archive integrity, 4 different image under the
# ref, 5 failed import cleaned up, 6 unsafe state (stop), 7 target/precondition error.
# Every run appends its full output to results/logs/import-images-<date>.txt.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
LOCK="${REPO}/workloads/images.lock.json"
ARCHDIR="${REPO}/build/images"
STAGE="/data/var/ballast_stage"
T="${REPO}/scripts/target.sh"

usage() { echo "usage: $0 [--lock PATH] [--verify-only] (--all | <name>...)" >&2; exit 2; }
ALL=0; VERIFY=0; names=()
while [ "$#" -gt 0 ]; do
  case "$1" in
    --all) ALL=1 ;;
    --verify-only) VERIFY=1 ;;
    --lock) [ "$#" -ge 2 ] || usage; LOCK="$2"; shift ;;
    -*) usage ;;
    *) names+=("$1") ;;
  esac
  shift
done
{ [ "${ALL}" -eq 1 ] && [ "${#names[@]}" -eq 0 ]; } || { [ "${ALL}" -eq 0 ] && [ "${#names[@]}" -gt 0 ]; } || usage
[ -f "${LOCK}" ] || { echo "error: lock ${LOCK} not found" >&2; exit 2; }

mkdir -p "${REPO}/results/logs"
log_init "${REPO}/results/logs/import-images-$(date +%F).txt" "$0" "${ORIG_ARGS[@]}"
log_on_signal
echo "# lock=${LOCK#"${REPO}"/} verify_only=${VERIFY} selection=$([ "${ALL}" -eq 1 ] && echo --all || echo "${names[*]}")"

# Lock entries as TSV: name ref archive archive_sha256 image_id manifest_digest
mapfile -t entries < <(python3 - "${LOCK}" <<'EOF'
import json, re, sys
lock = json.load(open(sys.argv[1]))
for name, e in lock.get("images", {}).items():
    a = e["archive"]
    assert not a.startswith("/") and ".." not in a.split("/"), f"bad archive path {a}"
    assert re.fullmatch(r"local/[a-z0-9._-]+:[A-Za-z0-9._-]+", e["image_ref"]), e["image_ref"]
    for k in ("archive_sha256",):
        assert re.fullmatch(r"[0-9a-f]{64}", e[k]), k
    for k in ("image_id", "manifest_digest"):
        assert re.fullmatch(r"sha256:[0-9a-f]{64}", e[k]), k
    print("\t".join([name, e["image_ref"], a, e["archive_sha256"], e["image_id"], e["manifest_digest"]]))
EOF
)
[ "${#entries[@]}" -gt 0 ] || { echo "error: no entries in the lock" >&2; exit 2; }
if [ "${ALL}" -eq 0 ]; then
  sel=()
  for n in "${names[@]}"; do
    hit=""; for e in "${entries[@]}"; do [ "${e%%$'\t'*}" = "${n}" ] && hit="${e}"; done
    [ -n "${hit}" ] || { echo "error: '${n}' is not in the lock" >&2; exit 2; }
    sel+=("${hit}")
  done
  entries=("${sel[@]}")
fi

target_list() { "${T}" ssh root 'qcmctl image list -O json'; }
# Prints: absent | match | mismatch <detail>
classify() { # <json> <ref> <image_id> <manifest_digest>
  python3 -c '
import json, sys
data, ref, iid, mdg = sys.argv[1:5]
repo, tag = ref.rsplit(":", 1)
hits = [i for i in json.loads(data) if i.get("id") == repo and tag in i.get("repo_tags", [])]
if not hits:
    print("absent")
elif len(hits) == 1 and hits[0].get("spec", {}).get("image") == iid and mdg in hits[0].get("repo_digests", []):
    print("match")
else:
    print("mismatch", json.dumps([{"image": h.get("spec", {}).get("image"), "repo_digests": h.get("repo_digests")} for h in hits]))
' "$1" "$2" "$3" "$4"
}

if ! list="$(target_list)"; then echo "error: cannot read the target image list (is QEMU up?)" >&2; exit 7; fi

rc_all=0
for e in "${entries[@]}"; do
  IFS=$'\t' read -r name ref arch asha iid mdg <<< "${e}"
  echo "== ${name}: ${ref} (archive ${arch}, image_id ${iid})"
  local_state="missing"
  if [ -f "${ARCHDIR}/${arch}" ]; then
    lsha="$(sha256sum < "${ARCHDIR}/${arch}" | cut -c1-64)"
    if [ "${lsha}" = "${asha}" ]; then local_state="ok"; else local_state="sha256-mismatch(${lsha})"; fi
  fi
  st="$(classify "${list}" "${ref}" "${iid}" "${mdg}")"

  if [ "${VERIFY}" -eq 1 ]; then
    echo "   local archive: ${local_state}; target: ${st}"
    [ "${st}" = "match" ] || rc_all=1
    continue
  fi

  if [ "${local_state}" != "ok" ]; then
    echo "REFUSED (exit 3): local archive ${local_state}; expected sha256 ${asha}; nothing copied"
    exit 3
  fi
  echo "   local archive sha256 OK (${asha})"
  case "${st}" in
    match) echo "   already present with the locked image ID: skip"; continue ;;
    mismatch*) echo "REFUSED (exit 4): ${ref} is on the target with a different image: ${st#mismatch }; nothing changed"; exit 4 ;;
  esac

  # absent: this invocation confirmed the ref absent just now, so an image under it after our own
  # import attempt is owned by this invocation.
  echo "   absent on target (confirmed just now): importing"
  dst="${STAGE}/${arch##*/}"
  if ! "${T}" ssh root "mkdir -p ${STAGE} && chmod 700 ${STAGE} && test ! -e ${dst}"; then
    echo "STOP (exit 7): staged file ${dst} already exists on the target (left by an earlier failed run?); inspect and remove it by hand"
    exit 7
  fi
  "${T}" put root "${ARCHDIR}/${arch}" "${dst}"
  tsha="$("${T}" ssh root "openssl dgst -sha256 ${dst}" | sed 's/.*= *//')"
  if [ "${tsha}" != "${asha}" ]; then
    echo "STOP (exit 6): staged copy sha256 ${tsha} != lock ${asha}; staged file kept at ${dst}; target image list unchanged"
    exit 6
  fi
  echo "   staged ${dst} (sha256 verified on target)"
  set +e
  out="$("${T}" ssh root "qcmctl image import -n ${ref} ${dst}" 2>&1)"; irc=$?
  set -e
  echo "   qcmctl image import exit=${irc}: ${out}"
  after="$(target_list)" || { echo "STOP (exit 6): cannot read the target image list after import; staged file kept"; exit 6; }
  st2="$(classify "${after}" "${ref}" "${iid}" "${mdg}")"
  if [ "${irc}" -eq 0 ] && [ "${st2}" = "match" ]; then
    "${T}" ssh root "rm -f ${dst} && test ! -e ${dst}" || { echo "STOP (exit 6): imported OK but could not delete ${dst}"; exit 6; }
    echo "   imported and verified (image_id ${iid}); staged archive deleted"
    continue
  fi

  # Failure recovery.
  echo "IMPORT FAILED or VERIFY MISMATCH for ${ref}: import exit ${irc}; target state now: ${st2}"
  echo "   staged archive kept: ${dst}"
  echo "   full target image list (json):"; echo "${after}" | sed 's/^/     /'
  if [ "${st2}" = "absent" ]; then
    echo "   nothing under ${ref} on the target; nothing to remove"
    echo "EXIT 5: failed import, target unchanged apart from the kept staged archive; no further imports"
    exit 5
  fi
  echo "   ${ref} exists and was created by this invocation (absent before our import): removing it by image_ref"
  set +e
  rout="$("${T}" ssh root "qcmctl image remove ${ref}" 2>&1)"; rrc=$?
  set -e
  echo "   qcmctl image remove ${ref} exit=${rrc}: ${rout}"
  final="$(target_list)" || { echo "STOP (exit 6): cannot read the image list after removal"; exit 6; }
  st3="$(classify "${final}" "${ref}" "${iid}" "${mdg}")"
  if [ "${rrc}" -eq 0 ] && [ "${st3}" = "absent" ]; then
    echo "   removal verified: ${ref} no longer listed"
    echo "EXIT 5: failed import cleaned up (only the image this invocation created was removed); staged archive kept; no further imports"
    exit 5
  fi
  echo "STOP (exit 6): removal of ${ref} not proven (remove exit ${rrc}; state ${st3}). Target image list:"
  echo "${final}" | sed 's/^/     /'
  exit 6
done
[ "${VERIFY}" -eq 1 ] && echo "verify-only result: $([ "${rc_all}" -eq 0 ] && echo 'all present with the locked image ID' || echo 'NOT all present/matching')"
exit "${rc_all}"
