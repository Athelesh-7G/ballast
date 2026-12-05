#!/usr/bin/env bash
# scripts/build-container-image.sh: build ONE container package archive and pin it (A5, gate G2, §17).
#
#   scripts/build-container-image.sh <name> [--rebuild]
#
# <name> comes from workloads/images.def. Steps (host only; never touches the target):
#   qcc -V gcc_ntox86_64 -static -Wall -Wextra -Werror  ->  build/images/stage/<name>/rootfs/<binary>
#   (an images.def entry declared "dynamic" omits -static and pins its interpreter and NEEDED list; A7)
#   deterministic rootfs tar (GNU tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner)
#   docker import --platform linux/amd64 --change 'ENTRYPOINT ["<entrypoint>"]'  ->  local/<name>:<tag>
#   docker save  ->  build/images/<name>-<tag>.tar   (the file the lock pins and import ships)
# Then the entry <name> in workloads/images.lock.json is rewritten (only that entry) with the
# archive SHA-256, rootfs tar SHA-256, image ID (= config digest, what QNX lists), manifest digest,
# layer diffID, source SHA-256 and commit, binary SHA-256, compiler version and build time.
# Measured in A5 (PLATFORM_FACTS): the rootfs tar and the diffID are reproducible, but the
# config digest and the archive are not (docker import stamps "created"), so an archive is built
# ONCE and pinned; import never rebuilds.
# Refuses if the archive exists, unless --rebuild (then the old archive is moved to
# build/images/old/, never deleted). The source file must be committed (clean in git).
# A11: "the source" is the file named in images.def plus its quoted local #include closure
# (scripts/lib/include-closure.py): all of it must be clean, source_commit is the last commit touching
# any of it, and the lock records the list as source_deps (a variant file includes the shared agent code).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
source "${REPO}/scripts/lib/lock-diff.sh"
ORIG_ARGS=("$@")
DEF="${REPO}/workloads/images.def"
LOCK="${REPO}/workloads/images.lock.json"
OUT="${REPO}/build/images"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"

usage() { echo "usage: $0 <name> [--rebuild]   (names: $(awk '!/^#/ && NF {printf "%s ", $1}' "${DEF}"))" >&2; exit 2; }
NAME=""; REBUILD=0
for a in "$@"; do
  case "${a}" in
    --rebuild) REBUILD=1 ;;
    -*) usage ;;
    *) [ -z "${NAME}" ] || usage; NAME="${a}" ;;
  esac
done
[ -n "${NAME}" ] || usage

read -r _ SRC BIN ENTRY TAG LINK LIBS EXTRAS < <(awk -v n="${NAME}" '!/^#/ && $1 == n {print; exit}' "${DEF}") || true
[ -n "${SRC:-}" ] && [ -n "${TAG:-}" ] || { echo "error: '${NAME}' not in ${DEF#"${REPO}"/}" >&2; usage; }
[[ "${BIN}" =~ ^[A-Za-z0-9._-]+$ ]] && [[ "${ENTRY}" == "/${BIN}" ]] || { echo "error: bad binary/entrypoint for ${NAME}" >&2; exit 2; }
# optional 6th column: link mode (A7: QNX SDP 8.0.5 has no static libsocket, so a networked binary
# must be dynamic):
#   static               default; -static, enforced
#   dynamic              dynamic binary only; loader/libraries must come from elsewhere (A7: this
#                        did NOT start in a container, see PLATFORM_FACTS R1 diagnosis)
#   dynamic-sdp          QNX-documented layout ("Building a base QNX Container image"): the loader and
#                        the NEEDED closure are copied from $QNX_TARGET/x86_64 into /proc/boot/ in the
#                        image, plus the symlink /usr/lib/ldqnx-64.so.2 -> /proc/boot/ldqnx-64.so.2;
#                        every file 0755, every directory 0755, all root:root
#   dynamic-sdp-nointerp the same WITHOUT the /usr/lib/ldqnx-64.so.2 symlink (A7 negative control only)
#   The image archive then holds SDP library bytes: it lives only under the ignored build/ and is
#   never committed or published. The lock records each library name, its path relative to
#   $QNX_TARGET and its SHA-256.
# optional 7th column: comma-separated link libraries (e.g. -lsocket); "-" or absent = none
LINK="${LINK:-static}"; [ "${LINK}" = "-" ] && LINK=static
case "${LINK}" in static|dynamic|dynamic-sdp|dynamic-sdp-nointerp) ;; *) echo "error: bad link column '${LINK}' for ${NAME} (static|dynamic|dynamic-sdp|dynamic-sdp-nointerp)" >&2; exit 2 ;; esac
LIBS="${LIBS:-}"; [ "${LIBS}" = "-" ] && LIBS=""
[ -z "${LIBS}" ] || [[ "${LIBS}" =~ ^-l[a-z0-9_]+(,-l[a-z0-9_]+)*$ ]] || { echo "error: bad link-libs column '${LIBS}' for ${NAME}" >&2; exit 2; }
LIBARGS=(); [ -z "${LIBS}" ] || IFS=, read -r -a LIBARGS <<< "${LIBS}"
# optional 8th column (A13): rootfs extras spec (repo-relative, committed; part of the source closure below)
EXTRAS="${EXTRAS:-}"; [ "${EXTRAS}" = "-" ] && EXTRAS=""
[ -z "${EXTRAS}" ] || [ -f "${REPO}/${EXTRAS}" ] || { echo "error: rootfs extras spec ${EXTRAS} missing" >&2; exit 1; }
REF="local/${NAME}:${TAG}"
ARCH="${NAME}-${TAG}.tar"
[ -f "${REPO}/${SRC}" ] || { echo "error: source ${SRC} missing" >&2; exit 1; }
mapfile -t DEPS < <(python3 "${REPO}/scripts/lib/include-closure.py" --root "${REPO}" "${SRC}") || { echo "error: include closure of ${SRC} failed" >&2; exit 1; }
[ "${#DEPS[@]}" -ge 1 ] || { echo "error: empty include closure for ${SRC}" >&2; exit 1; }
[ -z "${EXTRAS}" ] || DEPS+=("${EXTRAS}")
if [ -n "$(git -C "${REPO}" status --porcelain -- "${DEPS[@]}")" ]; then
  echo "error: ${SRC} or a file it includes (${DEPS[*]}) has uncommitted changes; commit first so the lock can name its commit" >&2; exit 1
fi
mkdir -p "${OUT}"
if [ -e "${OUT}/${ARCH}" ]; then
  if [ "${REBUILD}" -ne 1 ]; then
    echo "REFUSED: ${OUT#"${REPO}"/}/${ARCH} exists (pinned in the lock). Use --rebuild to replace it (the old one is kept in build/images/old/)." >&2
    exit 1
  fi
fi

mkdir -p "${REPO}/results/logs"
TS="$(date +%Y%m%d-%H%M%S)"
LOG="${REPO}/results/logs/build-container-${NAME}-${TS}.txt"
log_init "${LOG}" "$0" "${ORIG_ARGS[@]}"
echo "# build-container-image ${NAME} ${TS} rebuild=${REBUILD}"
echo "def: name=${NAME} source=${SRC} binary=${BIN} entrypoint=${ENTRY} tag=${TAG} image_ref=${REF} link=${LINK} link_libs=${LIBS:--}"

if [ -e "${OUT}/${ARCH}" ]; then
  mkdir -p "${OUT}/old"
  mv -n "${OUT}/${ARCH}" "${OUT}/old/${NAME}-${TAG}.${TS}.tar"
  [ ! -e "${OUT}/${ARCH}" ] || { echo "error: could not move the old archive aside" >&2; exit 1; }
  echo "--rebuild: old archive moved to build/images/old/${NAME}-${TAG}.${TS}.tar"
fi

ST="${OUT}/stage/${NAME}"
rm -rf "${ST}"   # staging only (ignored build/ area; regenerated every build)
mkdir -p "${ST}/rootfs"
QCC_VERSION="$(
  set +u
  # shellcheck disable=SC1090
  source "${SDP_ENV}" > /dev/null
  ntox86_64-gcc --version | head -n 1
)"
STATIC_FLAG=(); [ "${LINK}" = static ] && STATIC_FLAG=(-static)
echo "+ qcc -V gcc_ntox86_64 ${STATIC_FLAG[*]:+${STATIC_FLAG[*]} }-Wall -Wextra -Werror -o build/images/stage/${NAME}/${BIN} ${SRC}${LIBS:+ ${LIBARGS[*]}}"
(
  set +u
  # shellcheck disable=SC1090
  source "${SDP_ENV}" > /dev/null
  qcc -V gcc_ntox86_64 ${STATIC_FLAG[@]+"${STATIC_FLAG[@]}"} -Wall -Wextra -Werror -o "${ST}/${BIN}" "${REPO}/${SRC}" ${LIBARGS[@]+"${LIBARGS[@]}"}
) || { echo "COMPILE FAILED" >&2; exit 1; }
if [ "${LINK}" = static ]; then
  file -b "${ST}/${BIN}" | grep -q 'statically linked' || { echo "error: ${BIN} is not statically linked" >&2; exit 1; }
  INTERP=""; NEEDED=""
else
  file -b "${ST}/${BIN}" | grep -q 'dynamically linked' || { echo "error: ${BIN} declared dynamic but is not dynamically linked" >&2; exit 1; }
  RE="${HOME}/qnx805/host/linux/x86_64/usr/bin/x86_64-pc-nto-qnx8.0.0-readelf"
  INTERP="$("${RE}" -l "${ST}/${BIN}" | sed -n 's/.*Requesting program interpreter: \(.*\)]/\1/p')"
  NEEDED="$("${RE}" -d "${ST}/${BIN}" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | paste -sd, -)"
  [ -n "${INTERP}" ] && [ -n "${NEEDED}" ] || { echo "error: could not read interpreter/NEEDED of ${BIN}" >&2; exit 1; }
  echo "dynamic binary: interpreter=${INTERP} needed=${NEEDED}"
fi
install -m 0755 "${ST}/${BIN}" "${ST}/rootfs/${BIN}"
SDP_LIBS_JSON="[]"
if [ "${LINK}" = dynamic-sdp ] || [ "${LINK}" = dynamic-sdp-nointerp ]; then
  QT="$(set +u; source "${SDP_ENV}" > /dev/null; echo "${QNX_TARGET}")"
  [ -d "${QT}/x86_64" ] || { echo "error: QNX_TARGET/x86_64 not found" >&2; exit 1; }
  # loader + transitive NEEDED closure, each found in $QNX_TARGET/x86_64/{lib,usr/lib}; copied to /proc/boot/
  SDP_LIBS_JSON="$(python3 - "${RE}" "${QT}" "${ST}/${BIN}" "${INTERP}" "${ST}/rootfs" <<'PYEOF'
import hashlib, json, os, re, shutil, subprocess, sys
readelf, qt, binary, interp, rootfs = sys.argv[1:6]
def needed(path):
    out = subprocess.run([readelf, "-d", path], capture_output=True, text=True, check=True).stdout
    return re.findall(r"\(NEEDED\).*\[(.*)\]", out)
def find(name):
    for d in ("lib", "usr/lib"):
        p = os.path.join(qt, "x86_64", d, name)
        if os.path.isfile(p):
            return p
    sys.exit("error: %s not found under QNX_TARGET/x86_64/{lib,usr/lib}" % name)
want, todo, found = [], list(needed(binary)), {}
while todo:
    n = todo.pop(0)
    if n in found:
        continue
    found[n] = find(n)
    want.append(n)
    todo += needed(found[n])
loader = os.path.basename(interp)
found[loader] = find(loader)
boot = os.path.join(rootfs, "proc", "boot")
os.makedirs(boot, exist_ok=True)
recs = []
for n in [loader] + want:
    src = os.path.realpath(found[n])
    dst = os.path.join(boot, n)
    shutil.copyfile(src, dst)
    os.chmod(dst, 0o755)
    h = hashlib.sha256(open(dst, "rb").read()).hexdigest()
    recs.append({"name": n, "source": os.path.relpath(found[n], qt), "sha256": h})
print(json.dumps(recs, sort_keys=True))
PYEOF
)" || { echo "error: library copy failed" >&2; exit 1; }
  chmod 0755 "${ST}/rootfs/proc" "${ST}/rootfs/proc/boot"
  if [ "${LINK}" = dynamic-sdp ]; then
    mkdir -p "${ST}/rootfs/usr/lib"; chmod 0755 "${ST}/rootfs/usr" "${ST}/rootfs/usr/lib"
    ln -s "/proc/boot/$(basename "${INTERP}")" "${ST}/rootfs${INTERP}"
    echo "layout: SDP libraries in /proc/boot + symlink ${INTERP} -> /proc/boot/$(basename "${INTERP}")"
  else
    echo "layout: SDP libraries in /proc/boot, NO ${INTERP} symlink (negative control)"
  fi
  echo "sdp libraries: ${SDP_LIBS_JSON}"
fi
chmod 0755 "${ST}/rootfs"
EXTRAS_JSON="null"; NONROOT=()
if [ -n "${EXTRAS}" ]; then
  # A13 rootfs extras: create every entry with its mode (files copied from SOURCE after a SHA-256 check); entries
  # owned by root go into the normal tar; the others are excluded from it and appended (sorted, no recursion) with
  # their numeric owner, one tar --append per owner; every other tar option is the same (deterministic).
  EXTRAS_JSON="$(python3 - "${REPO}" "${EXTRAS}" "${ST}/rootfs" <<'PYEOF'
import hashlib, json, os, shutil, sys
repo, spec, root = sys.argv[1:4]
ents = []
for ln in open(os.path.join(repo, spec)):
    ln = ln.split("#", 1)[0].split()
    if not ln:
        continue
    kind, path, mode, own = ln[0], ln[1], ln[2], ln[3]
    assert kind in ("dir", "file") and path.startswith("/") and ".." not in path, ln
    uid, gid = (int(x) for x in own.split(":"))
    dst = root + path
    if kind == "dir":
        os.makedirs(dst, exist_ok=True)
    else:
        src, want = ln[4], ln[5]
        got = hashlib.sha256(open(os.path.join(repo, src), "rb").read()).hexdigest()
        assert got == want, f"{src}: sha256 {got} != {want}"
        shutil.copyfile(os.path.join(repo, src), dst)
    os.chmod(dst, int(mode, 8))
    ents.append({"kind": kind, "path": path, "mode": mode, "uid": uid, "gid": gid, **({"source": ln[4], "sha256": ln[5]} if kind == "file" else {})})
print(json.dumps({"spec": spec, "spec_sha256": hashlib.sha256(open(os.path.join(repo, spec), "rb").read()).hexdigest(), "entries": ents}))
PYEOF
)" || { echo "error: rootfs extras ${EXTRAS} failed" >&2; exit 1; }
  echo "rootfs extras: ${EXTRAS_JSON}"
  mapfile -t NONROOT < <(python3 -c 'import json,sys; [print(f"{e["uid"]}:{e["gid"]} .{e["path"]}") for e in json.loads(sys.argv[1])["entries"] if (e["uid"], e["gid"]) != (0, 0)]' "${EXTRAS_JSON}")
fi
EXCL=(); for e in "${NONROOT[@]}"; do EXCL+=("--exclude=${e#* }"); done
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --format=gnu "${EXCL[@]}" -C "${ST}/rootfs" -cf "${ST}/rootfs.tar" .
for own in $(printf '%s\n' "${NONROOT[@]}" | awk 'NF{print $1}' | sort -u); do
  mapfile -t P < <(printf '%s\n' "${NONROOT[@]}" | awk -v o="${own}" '$1 == o {print $2}' | sort)
  tar --sort=name --mtime=@0 --owner="${own%:*}" --group="${own#*:}" --numeric-owner --format=gnu --no-recursion -C "${ST}/rootfs" -rf "${ST}/rootfs.tar" "${P[@]}"
done
echo "rootfs tar:"; tar -tvf "${ST}/rootfs.tar" | sed 's/^/  /'

echo "+ docker import --platform linux/amd64 --change 'ENTRYPOINT [\"${ENTRY}\"]' rootfs.tar ${REF}"
docker import --platform linux/amd64 --change "ENTRYPOINT [\"${ENTRY}\"]" "${ST}/rootfs.tar" "${REF}"
echo "+ docker save ${REF} -o build/images/${ARCH}"
docker save "${REF}" -o "${OUT}/${ARCH}"

# Read the pinned values back out of the archive itself and cross-check them.
X="${ST}/extract"; mkdir -p "${X}"
tar -xf "${OUT}/${ARCH}" -C "${X}" manifest.json index.json
python3 - "${X}" "${OUT}/${ARCH}" "${ST}/rootfs.tar" "${REF}" > "${ST}/values.env" <<'EOF'
import hashlib, json, sys, tarfile
x, archive, rootfs, ref = sys.argv[1:5]
def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()
man = json.load(open(f"{x}/manifest.json"))
idx = json.load(open(f"{x}/index.json"))
assert len(man) == 1 and len(idx["manifests"]) == 1, "expected exactly one image in the archive"
cfg_path = man[0]["Config"]
with tarfile.open(archive) as t:
    cfg_bytes = t.extractfile(cfg_path).read()
cfg_digest = hashlib.sha256(cfg_bytes).hexdigest()
assert cfg_path == f"blobs/sha256/{cfg_digest}", "config blob name does not match its content"
cfg = json.loads(cfg_bytes)
diff_ids = cfg["rootfs"]["diff_ids"]
assert len(diff_ids) == 1, "expected exactly one layer"
rootfs_sha = sha(rootfs)
assert diff_ids[0] == f"sha256:{rootfs_sha}", f"diffID {diff_ids[0]} != rootfs tar sha256 {rootfs_sha}"
assert ref in man[0]["RepoTags"], f"{ref} not in RepoTags {man[0]['RepoTags']}"
print(f"ARCHIVE_SHA256={sha(archive)}")
print(f"ROOTFS_TAR_SHA256={rootfs_sha}")
print(f"IMAGE_ID=sha256:{cfg_digest}")
print(f"MANIFEST_DIGEST={idx['manifests'][0]['digest']}")
print(f"LAYER_DIFF_ID={diff_ids[0]}")
print(f"CREATED={cfg.get('created', '')}")
EOF
# shellcheck disable=SC1091
. "${ST}/values.env"
echo "archive checks: config blob name == its sha256; one layer; diffID == rootfs tar sha256; RepoTags has ${REF}: OK"

SRC_SHA="$(sha256sum < "${REPO}/${SRC}" | cut -c1-64)"
SRC_COMMIT="$(git -C "${REPO}" log -1 --format=%H -- "${DEPS[@]}")"
SRC_DEPS_JSON="$(python3 -c 'import json,sys; print(json.dumps(sys.argv[1:]))' "${DEPS[@]}")"
BIN_SHA="$(sha256sum < "${ST}/${BIN}" | cut -c1-64)"
[ -f "${LOCK}" ] || printf '{\n  "schema": 1,\n  "images": {}\n}\n' > "${LOCK}"
cp "${LOCK}" "${ST}/lock.before.json"
python3 - "${LOCK}" <<EOF
import json, sys
p = sys.argv[1]
lock = json.load(open(p))
lock.setdefault("schema", 1)
lock.setdefault("images", {})
lock["images"]["${NAME}"] = {
    "image_ref": "${REF}",
    "archive": "${ARCH}",
    "archive_sha256": "${ARCHIVE_SHA256}",
    "rootfs_tar_sha256": "${ROOTFS_TAR_SHA256}",
    "image_id": "${IMAGE_ID}",
    "manifest_digest": "${MANIFEST_DIGEST}",
    "layer_diff_id": "${LAYER_DIFF_ID}",
    "image_created": "${CREATED}",
    "source": "${SRC}",
    "source_sha256": "${SRC_SHA}",
    "source_commit": "${SRC_COMMIT}",
    "source_deps": json.loads('${SRC_DEPS_JSON}'),
    "binary": "${BIN}",
    "binary_sha256": "${BIN_SHA}",
    "entrypoint": "${ENTRY}",
    "compiler": "${QCC_VERSION}",
    "built_at": "$(date -Iseconds)",
    "docker_tag": "${REF}",
}
if "${LINK}" != "static":  # recorded only for non-default builds (older entries stay byte-identical)
    lock["images"]["${NAME}"]["link"] = "${LINK}"
    if "${LINK}".startswith("dynamic-sdp"):
        lock["images"]["${NAME}"]["sdp_libs"] = json.loads('''${SDP_LIBS_JSON}''')
        lock["images"]["${NAME}"]["interp_symlink"] = "${LINK}" == "dynamic-sdp"
    lock["images"]["${NAME}"]["interpreter"] = "${INTERP}"
    lock["images"]["${NAME}"]["needed"] = "${NEEDED}".split(",")
if "${LIBS}":
    lock["images"]["${NAME}"]["link_libs"] = "${LIBS}"
if json.loads('''${EXTRAS_JSON}''') is not None:  # A13 rootfs extras (absent for every other image)
    lock["images"]["${NAME}"]["rootfs_extras"] = json.loads('''${EXTRAS_JSON}''')
with open(p, "w") as f:
    json.dump(lock, f, indent=2, sort_keys=True)
    f.write("\n")
EOF
echo "lock diff (workloads/images.lock.json):"
lock_diff "${ST}/lock.before.json" "${LOCK}" "${REPO}"
echo "docker tag created/updated on the host: ${REF} ($(docker image inspect "${REF}" --format '{{.Id}}'))"
echo "BUILT ${NAME}: build/images/${ARCH} sha256 ${ARCHIVE_SHA256}; image_id ${IMAGE_ID}; log ${LOG#"${REPO}"/}"
