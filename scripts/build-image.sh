#!/usr/bin/env bash
# scripts/build-image.sh: reproducible mkqnximage build of the Ballast QNX target (plan §13 A, G1, G3).
#
#   scripts/build-image.sh [--clean] [--accept-snippet-overwrite]
#
# - Refuses to run while any QEMU is running.
# - image/snippets/ is the single tracked source; qnx-vm/local/snippets/ is a generated copy.
#   A differing copy file is refreshed only if it is STALE: byte-identical to what this script last
#   synced (manifest qnx-vm/local/misc_files/ballast/snippets.sync.sha256) or to HEAD:image/snippets/.
#   Extra files or any other change: the script prints them with a diff and stops, unless
#   --accept-snippet-overwrite is given. The old copy is always backed up under build/ first.
# - Installs the dev-VM public key (default ~/.ssh/ballast_qnx_ed25519.pub, override with
#   BALLAST_SSH_PUBKEY) into the ignored qnx-vm/local/misc_files/ballast_authorized_keys, used by
#   mkqnximage's --ssh-ident (root, key-only) and by image/snippets/data_files.custom (qnxuser).
# - Requires the HAM package (QSC com.qnx.qnx800.target.os_services.ham) in the SDP, compiles the
#   static target binaries (ballast_bootid_init, ham_probe) with qcc -Werror into build/target/x86_64/
#   and stages them in the ignored qnx-vm/local/misc_files/ballast/; any compile failure stops the build.
# - Runs mkqnximage with explicit flags (G3). --clean is passed only when asked for.
# - Guards after the build: no PermitRootLogin line; boot ID initializer before ham in post_startup.sh.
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
MANIFEST="${VM}/local/misc_files/ballast/snippets.sync.sha256"   # what was last synced (ignored)
MKQ_FLAGS=(--type=qemu --arch=x86_64 --cpu=4 --ram=4G --data-size=4096 "--ssh-ident=${AUTH_REL}")

CLEAN=0; ACCEPT=0
for a in "$@"; do
  case "${a}" in
    --clean) CLEAN=1 ;;
    --accept-snippet-overwrite) ACCEPT=1 ;;
    -h | --help) sed -n '2,/^set -euo/p' "$0" | sed '$d'; exit 0 ;;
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
  # A differing copy is STALE (safe to refresh) only if it is byte-identical to what this script
  # last synced (manifest) or to the committed HEAD version of the same image/snippets file.
  # Anything else is an unexpected change and stops the build (A4 refinement of the A3 guard).
  extra=(); changed=(); stale=()
  for f in "${DST}"/*; do
    b="$(basename "${f}")"
    if [ ! -e "${SRC}/${b}" ]; then extra+=("${b}")
    elif ! cmp -s "${f}" "${SRC}/${b}"; then
      s="$(sha256sum < "${f}" | cut -c1-64)"
      m=""; [ -f "${MANIFEST}" ] && m="$(awk -v b="${b}" '$2 == b {print $1}' "${MANIFEST}")"
      if [ -n "${m}" ] && [ "${m}" = "${s}" ]; then stale+=("${b}:last-sync")
      elif git -C "${REPO}" cat-file -e "HEAD:image/snippets/${b}" 2> /dev/null &&
           git -C "${REPO}" show "HEAD:image/snippets/${b}" | cmp -s - "${f}"; then stale+=("${b}:HEAD")
      else changed+=("${b}"); fi
    fi
  done
  if [ ${#extra[@]} -gt 0 ] || [ ${#changed[@]} -gt 0 ]; then
    echo "snippets: ${DST} has unexpected content"
    for b in "${extra[@]}"; do echo "  EXTRA (not in image/snippets): ${b}"; done
    for b in "${changed[@]}"; do echo "  CHANGED (matches neither the last sync nor HEAD): ${b}"; diff -u "${SRC}/${b}" "${DST}/${b}" | sed 's/^/    /' || true; done
    if [ "${ACCEPT}" -ne 1 ]; then
      echo "STOP: nothing overwritten. Move wanted changes into image/snippets/, or re-run with --accept-snippet-overwrite." >&2
      exit 1
    fi
  fi
  if [ ${#extra[@]} -gt 0 ] || [ ${#changed[@]} -gt 0 ] || [ ${#stale[@]} -gt 0 ]; then
    for e in "${stale[@]}"; do
      b="${e%%:*}"
      echo "  STALE copy of ${b} (identical to ${e#*:} version), refreshing; diff copy -> source:"
      diff -u "${DST}/${b}" "${SRC}/${b}" | sed 's/^/    /' || true
    done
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
diff -r "${SRC}" "${DST}" > /dev/null || { echo "snippets: copy still differs after sync" >&2; exit 1; }
echo "snippets: verified identical after sync"
mkdir -p "$(dirname "${MANIFEST}")"
(cd "${DST}" && for f in *; do printf '%s  %s\n' "$(sha256sum < "${f}" | cut -c1-64)" "${f}"; done) > "${MANIFEST}"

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

# 4b. Prerequisite: the HAM package (QSC com.qnx.qnx800.target.os_services.ham) must be installed.
(
  set +u
  # shellcheck disable=SC1090
  source "${SDP_ENV}" > /dev/null
  for f in x86_64/usr/sbin/ham x86_64/usr/sbin/hamctrl x86_64/usr/lib/libham.so.2 x86_64/usr/lib/libham.a usr/include/ha/ham.h; do
    [ -e "${QNX_TARGET}/${f}" ] || { echo "MISSING SDP file \$QNX_TARGET/${f}: install the QSC package com.qnx.qnx800.target.os_services.ham" >&2; exit 1; }
  done
) || exit 1
echo "prereq: HAM package files present in the SDP"

# 4c. Compile the Ballast target binaries (static; -Werror) and stage them for the image.
TBIN="${REPO}/build/target/x86_64"
STAGE="${VM}/local/misc_files/ballast"
mkdir -p "${TBIN}" "${STAGE}"
compile() { # <output-name> <source> [extra args...]
  local out="$1" src="$2"; shift 2
  echo "+ qcc -V gcc_ntox86_64 -Wall -Wextra -Werror -std=c11 -static -o build/target/x86_64/${out} ${src#"${REPO}"/} $*"
  (
    set +u
    # shellcheck disable=SC1090
    source "${SDP_ENV}" > /dev/null
    qcc -V gcc_ntox86_64 -Wall -Wextra -Werror -std=c11 -static -o "${TBIN}/${out}" "${src}" "$@"
  ) || { echo "COMPILE FAILED: ${out}; nothing built" >&2; exit 1; }
  install -m 755 "${TBIN}/${out}" "${STAGE}/${out}"
  echo "  ${out}: $(file -b "${TBIN}/${out}" | cut -d, -f1-4); sha256 $(sha256sum < "${TBIN}/${out}" | cut -c1-16)"
}
compile ballast_bootid_init "${REPO}/image/bootid/ballast_bootid_init.c"
compile ham_probe "${REPO}/workloads/probes/ham_probe.c" -lham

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
prl="$(grep -c 'PermitRootLogin' "${VM}/output/build/system.build" || true)"
echo "  PermitRootLogin lines in output/build/system.build: ${prl}"
grep -n 'PermitRootLogin\|PasswordAuthentication\|AuthorizedKeysFile' "${VM}/output/build/system.build" | sed 's/^/    /' || true
if [ "${prl}" != "0" ]; then echo "GUARD FAILED: PermitRootLogin present in the generated sshd_config (root must be key-only)" >&2; exit 1; fi
echo "  post_startup.sh order (boot ID initializer must precede ham):"
grep -n 'ballast_bootid_init\|/system/bin/ham\|qrunc\|qcmgr ' "${VM}/output/build/post_startup.sh" | sed 's/^/    /' || true
li="$(grep -n 'ballast_bootid_init' "${VM}/output/build/post_startup.sh" | head -n1 | cut -d: -f1)"
lh="$(grep -n '/system/bin/ham' "${VM}/output/build/post_startup.sh" | head -n1 | cut -d: -f1)"
if [ -z "${li}" ] || [ -z "${lh}" ] || [ "${li}" -ge "${lh}" ]; then echo "GUARD FAILED: initializer (line ${li:-none}) must come before ham (line ${lh:-none})" >&2; exit 1; fi
echo "  system.build entries for HAM and Ballast binaries:"
grep -n 'bin/ham=\|bin/hamctrl=\|libham\|ballast_bootid_init\|bin/ham_probe=' "${VM}/output/build/system.build" | sed 's/^/    /' || true
echo "  authorized_keys entries in output/build/data.build or its include:"
grep -n 'authorized_keys' "${VM}/output/build/data.build" "${VM}/output/inc/_data_files.inc" 2>/dev/null | sed 's/^/    /' || true
HK_AFTER="$(hostkeys)"
if [ "${HK_BEFORE}" = "${HK_AFTER}" ]; then echo "  host keys unchanged (qnx-vm/local/ssh-ident remains valid)"; else echo "  WARNING: host keys changed"; hostkeys | sed 's/^/    /'; fi
echo "BUILD OK; log: ${LOG}"
