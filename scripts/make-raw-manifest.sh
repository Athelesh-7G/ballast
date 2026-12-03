#!/usr/bin/env bash
# scripts/make-raw-manifest.sh: manifest (sha256, size, repo-relative path) of an ignored raw-data directory,
# optionally with a verified .tar.gz archive outside the repo (A8b Task 3). Raw files are only read.
#   scripts/make-raw-manifest.sh [--archive DIR] <results/raw/NAME>
#       writes results/qnx/NAME/raw-manifest.sha256; with --archive also writes DIR/NAME-raw-<YYYYMMDD>.tar.gz
#       (refused if it exists), checks it with tar -tzf and records its sha256 in the manifest header.
#   scripts/make-raw-manifest.sh --verify <manifest>     re-hash every listed file (exit 1 on any mismatch)
# Options for tests: --repo DIR (repo root, default: this script's repo), --out FILE, --date YYYYMMDD,
#   --archive-label TEXT (how the archive directory is written in the header; default "~/ballast-archive").
# Manifest lines: "<sha256>  <size>  <path>"; header lines start with "#". No absolute path is written.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT=""; ARCH=""; LABEL="~/ballast-archive"; DATE="$(date +%Y%m%d)"; VERIFY=""; DIR=""
die() { echo "error: $*" >&2; exit 2; }
while [ $# -gt 0 ]; do
  case "$1" in
    --repo) REPO="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --archive) ARCH="$2"; shift 2 ;;
    --archive-label) LABEL="$2"; shift 2 ;;
    --date) DATE="$2"; shift 2 ;;
    --verify) VERIFY="$2"; shift 2 ;;
    -h | --help) sed -n '2,10p' "$0"; exit 0 ;;
    -*) die "unknown option $1" ;;
    *) [ -z "${DIR}" ] || die "only one directory"; DIR="$1"; shift ;;
  esac
done
cd "${REPO}"

if [ -n "${VERIFY}" ]; then
  [ -f "${VERIFY}" ] || die "manifest not found: ${VERIFY}"
  n=0; bad=0
  while IFS= read -r line; do
    case "${line}" in '#'* | '') continue ;; esac
    h="${line%%  *}"; rest="${line#*  }"; size="${rest%%  *}"; path="${rest#*  }"
    n=$((n + 1))
    if [ ! -f "${path}" ]; then echo "MISSING ${path}"; bad=$((bad + 1)); continue; fi
    gh="$(sha256sum -- "${path}" | cut -d' ' -f1)"; gs="$(stat -c %s -- "${path}")"
    if [ "${gh}" != "${h}" ] || [ "${gs}" != "${size}" ]; then echo "MISMATCH ${path}"; bad=$((bad + 1)); fi
  done < "${VERIFY}"
  echo "verify: ${n} files, ${bad} bad"
  [ "${bad}" -eq 0 ] || exit 1
  exit 0
fi

[ -n "${DIR}" ] || die "usage: $0 [--archive DIR] <results/raw/NAME> | --verify <manifest>"
case "${DIR}" in /*) die "directory must be repo-relative: ${DIR}" ;; esac
case "/${DIR}/" in */../* | */./*) die "directory must not contain . or .. components: ${DIR}" ;; esac
DIR="${DIR%/}"
[ -d "${DIR}" ] || die "directory not found: ${DIR}"
NAME="$(basename "${DIR}")"
[[ "${DATE}" =~ ^[0-9]{8}$ ]] || die "bad --date ${DATE}"
[ -n "${OUT}" ] || OUT="results/qnx/${NAME}/raw-manifest.sha256"

LIST="$(mktemp)"; TMPM="$(mktemp)"
trap 'rm -f "${LIST}" "${TMPM}"' EXIT
find "${DIR}" -type f -print0 | LC_ALL=C sort -z > "${LIST}"
nfiles="$(tr -cd '\0' < "${LIST}" | wc -c)"
[ "${nfiles}" -gt 0 ] || die "no files under ${DIR}"

{
  while IFS= read -r -d '' f; do
    s="$(stat -c %s -- "${f}")"
    printf '%s  %s  %s\n' "$(sha256sum -- "${f}" | cut -d' ' -f1)" "${s}" "${f}"
  done < "${LIST}"
} > "${TMPM}.body"
bytes="$(awk '{s += $2} END {print s + 0}' "${TMPM}.body")"

archline=""
if [ -n "${ARCH}" ]; then
  mkdir -p "${ARCH}"
  AF="${ARCH}/${NAME}-raw-${DATE}.tar.gz"
  [ ! -e "${AF}" ] || { rm -f "${TMPM}.body"; die "archive exists, not overwritten: ${LABEL}/${NAME}-raw-${DATE}.tar.gz"; }
  tar --null -T "${LIST}" -czf "${AF}.partial"
  listed="$(tar -tzf "${AF}.partial" | grep -vc '/$' || true)"
  if [ "${listed}" != "${nfiles}" ]; then rm -f "${AF}.partial" "${TMPM}.body"; die "archive check failed: tar -tzf lists ${listed} files, expected ${nfiles}"; fi
  mv -n "${AF}.partial" "${AF}"
  archline="# archive: ${LABEL}/${NAME}-raw-${DATE}.tar.gz sha256 $(sha256sum "${AF}" | cut -d' ' -f1)"
  archcheck="# archive check: tar -tzf lists ${listed} files (= files above)"
fi

{
  echo "# raw-data manifest of ${DIR} (ignored by git); generated $(date -Iseconds) by scripts/make-raw-manifest.sh"
  echo "# files ${nfiles}; bytes ${bytes}"
  [ -z "${archline}" ] || { echo "${archline}"; echo "${archcheck}"; }
  echo "# columns: sha256  size_bytes  repo-relative path; check: scripts/make-raw-manifest.sh --verify <this file>"
  cat "${TMPM}.body"
} > "${TMPM}"
rm -f "${TMPM}.body"
mkdir -p "$(dirname "${OUT}")"
mv "${TMPM}" "${OUT}"
echo "manifest: ${OUT} (${nfiles} files, ${bytes} bytes)${archline:+; ${archline#\# }}"
