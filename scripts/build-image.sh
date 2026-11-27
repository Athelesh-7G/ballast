#!/usr/bin/env bash
# scripts/build-image.sh: reproducible mkqnximage build of the Ballast QNX target (plan §13 A, G1, G3).
#
#   scripts/build-image.sh [--clean] [--accept-snippet-overwrite]
#
# - Refuses to run while any QEMU is running.
# - image/snippets/ is the single tracked source; qnx-vm/local/snippets/ is a generated copy.
#   The copy is (re)written only when it is missing/empty or identical to the source. If it holds
#   extra or different files, the script prints them with a diff and stops, unless
#   --accept-snippet-overwrite is given (then the old copy is backed up under build/ first).
# - Installs the dev-VM public key (default ~/.ssh/ballast_qnx_ed25519.pub, override with
#   BALLAST_SSH_PUBKEY) into the ignored qnx-vm/local/misc_files/ballast_authorized_keys, used by
#   mkqnximage's --ssh-ident (root, key-only) and by image/snippets/data_files.custom (qnxuser).
# - Runs mkqnximage with explicit flags (G3). --clean is passed only when asked for.
#
# WARNING (PLATFORM_FACTS A3-c): every mkqnximage build regenerates the WHOLE disk, including
# /data (imported container images, /data/home). Host ssh keys persist via local/misc_files.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VM="${REPO}/qnx-vm"
SRC="${REPO}/image/snippets"
DST="${VM}/local/snippets"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"
PUBKEY="${BALLAST_SSH_PUBKEY:-${HOME}/.ssh/ballast_qnx_ed25519.pub}"
AUTH_REL="local/misc_files/ballast_authorized_keys"   # relative to qnx-vm/ (mkqnximage cwd)
MKQ_FLAGS=(--type=qemu --arch=x86_64 --cpu=4 --ram=4G --data-size=4096 "--ssh-ident=${AUTH_REL}")

CLEAN=0; ACCEPT=0
for a in "$@"; do
  case "${a}" in
    --clean) CLEAN=1 ;;
    --accept-snippet-overwrite) ACCEPT=1 ;;
    -h | --help) sed -n '2,19p' "$0"; exit 0 ;;
    *) echo "usage: $0 [--clean] [--accept-snippet-overwrite]" >&2; exit 2 ;;
  esac
done

# 1. Refuse while QEMU runs (checked before anything is written, including the log).
qpid=""
[ -f "${VM}/output/qemu.pid" ] && qpid="$(tr -dc '0-9' < "${VM}/output/qemu.pid")"
if pgrep -f '^qemu-system-x86_64( |$)' > /dev/null 2>&1 || { [ -n "${qpid}" ] && kill -0 "${qpid}" 2> /dev/null; }; then
  echo "REFUSED: QEMU is running ($(pgrep -a -f '^qemu-system-x86_64( |$)' | cut -c1-80)). Stop it first (Ctrl+A then x in the QNX console)." >&2
  exit 1
fi

mkdir -p "${REPO}/results/logs"
TS="$(date +%Y%m%d-%H%M%S)"
LOG="${REPO}/results/logs/build-${TS}.txt"
exec > >(tee -a "${LOG}") 2>&1
echo "# build-image ${TS} clean=${CLEAN} accept_snippet_overwrite=${ACCEPT}"
echo "# repo HEAD $(git -C "${REPO}" rev-parse --short HEAD) (worktree $(git -C "${REPO}" status --porcelain=v1 | wc -l | tr -d ' ') changed paths)"

for p in "${SDP_ENV}" "${PUBKEY}" "${SRC}"; do
  [ -e "${p}" ] || { echo "MISSING: ${p}" >&2; exit 1; }
done

# 2. Snippet sync (never silently replace a changed snippet).
mkdir -p "${DST}"
if [ -z "$(ls -A "${DST}")" ]; then
  echo "snippets: ${DST} empty -> copying from image/snippets/"
  cp -p "${SRC}"/* "${DST}/"
else
  extra=(); differ=()
  for f in "${DST}"/*; do
    b="$(basename "${f}")"
    if [ ! -e "${SRC}/${b}" ]; then extra+=("${b}")
    elif ! cmp -s "${f}" "${SRC}/${b}"; then differ+=("${b}"); fi
  done
  if [ ${#extra[@]} -gt 0 ] || [ ${#differ[@]} -gt 0 ]; then
    echo "snippets: ${DST} differs from image/snippets/"
    for b in "${extra[@]}"; do echo "  EXTRA (not in image/snippets): ${b}"; done
    for b in "${differ[@]}"; do echo "  DIFFERS: ${b}"; diff -u "${SRC}/${b}" "${DST}/${b}" | sed 's/^/    /' || true; done
    if [ "${ACCEPT}" -ne 1 ]; then
      echo "STOP: nothing overwritten. Move wanted changes into image/snippets/, or re-run with --accept-snippet-overwrite." >&2
      exit 1
    fi
    BK="${REPO}/build/snippets-backup-${TS}"
    mkdir -p "${BK}" && cp -p "${DST}"/* "${BK}/"
    echo "snippets: old copy backed up to ${BK}; replacing with image/snippets/"
    rm -f "${DST:?}"/*
    cp -p "${SRC}"/* "${DST}/"
  else
    for f in "${SRC}"/*; do
      b="$(basename "${f}")"
      [ -e "${DST}/${b}" ] || { echo "snippets: adding missing ${b}"; cp -p "${f}" "${DST}/"; }
    done
    echo "snippets: ${DST} identical to image/snippets/"
  fi
fi
diff -r "${SRC}" "${DST}" > /dev/null && echo "snippets: verified identical after sync"

# 3. Public key into the ignored local area (root via --ssh-ident, qnxuser via data_files.custom).
mkdir -p "${VM}/local/misc_files"
AUTH="${VM}/${AUTH_REL}"
if [ -e "${AUTH}" ] && cmp -s "${PUBKEY}" "${AUTH}"; then
  echo "key: ${AUTH_REL} up to date"
else
  install -m 600 "${PUBKEY}" "${AUTH}"
  echo "key: installed ${PUBKEY} -> qnx-vm/${AUTH_REL}"
fi
echo "key: $(ssh-keygen -lf "${AUTH}")"

# 4. Host keys before (known-hosts handling: qnx-vm/local/ssh-ident must stay valid).
hostkeys() { for k in "${VM}"/local/misc_files/ssh_host_{rsa,ed25519}_key.pub; do [ -e "${k}" ] && ssh-keygen -lf "${k}"; done; }
echo "host keys before:"; hostkeys | sed 's/^/  /'
HK_BEFORE="$(hostkeys)"

# 5. Build.
if [ "${CLEAN}" -eq 1 ]; then
  echo "--clean: mkqnximage will remove output/option_files, output/inc/*, output/build/*, output/*.part"
  echo "         (bin/mkqnximage:1306-1312). /data is regenerated in any case."
  MKQ_FLAGS+=(--clean)
fi
echo "NOTE: this build regenerates the whole disk including /data (PLATFORM_FACTS A3-c)."
[ -e "${VM}/output/disk-qemu" ] && echo "previous disk: $(stat -c '%y %s bytes' "${VM}/output/disk-qemu")"
echo "+ (cd qnx-vm && mkqnximage ${MKQ_FLAGS[*]} --build)"
set +e
(
  set +u
  # shellcheck disable=SC1090
  source "${SDP_ENV}" > /dev/null
  cd "${VM}"
  mkqnximage "${MKQ_FLAGS[@]}" --build
)
rc=$?
set -e
echo "mkqnximage exit=${rc}"
[ "${rc}" -eq 0 ] || { echo "BUILD FAILED (exit ${rc}); log: ${LOG}" >&2; exit "${rc}"; }

# 6. Post-build checks (generated files only; the target is verified after boot).
echo "post-build:"
[ -e "${VM}/output/disk-qemu" ] && echo "  disk: $(stat -c '%y %s bytes' "${VM}/output/disk-qemu")"
echo "  PermitRootLogin lines in output/build/system.build: $(grep -c 'PermitRootLogin' "${VM}/output/build/system.build" || true)"
grep -n 'PermitRootLogin\|PasswordAuthentication\|AuthorizedKeysFile' "${VM}/output/build/system.build" | sed 's/^/    /' || true
echo "  authorized_keys entries in output/build/data.build or its include:"
grep -n 'authorized_keys' "${VM}/output/build/data.build" "${VM}/output/inc/_data_files.inc" 2>/dev/null | sed 's/^/    /' || true
HK_AFTER="$(hostkeys)"
if [ "${HK_BEFORE}" = "${HK_AFTER}" ]; then echo "  host keys unchanged (qnx-vm/local/ssh-ident remains valid)"; else echo "  WARNING: host keys changed"; hostkeys | sed 's/^/    /'; fi
echo "BUILD OK; log: ${LOG}"
