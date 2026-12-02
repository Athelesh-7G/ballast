# scripts/lib/a7ctr.sh: pod/container lifecycle helpers with guaranteed cleanup (A7). Source it.
#
# Every object is named with the prefix ballast-a7- and recorded when created; a7_cleanup (call it
# from an EXIT trap, after log_protect_cleanup) stops each recorded container only while it is
# Running (stop on an Exited container fails, R-A5-3), removes it, removes each recorded pod and the
# staged JSON files, and then proves that no container or pod with the prefix is left on the target.
# Configs are rendered from workloads/templates by scripts/lib/render-config.py (never hand-written).
# Requires: REPO, T (scripts/target.sh) set by the caller.

A7_PREFIX="ballast-a7-"
A7_STAGE="/data/var/ballast_stage"
A7_CTRS=()
A7_PODS=()
A7_JSON=()
A7_LEFT=""
A7_ID=""
A7_STAGED=""

a7_q() { "${T}" ssh root "$@"; }

# a7_render <out-local-file> pod|container <render-config args...>
a7_render() {
  local out="$1"; shift
  python3 "${REPO}/scripts/lib/render-config.py" "$@" > "${out}"
}

# a7_stage <local-json> <remote-basename>  -> sets A7_STAGED (never call these in $(...): the
# created-object records must stay in this shell for a7_cleanup)
a7_stage() {
  local remote="${A7_STAGE}/$2"
  a7_q "mkdir -p ${A7_STAGE} && chmod 700 ${A7_STAGE}" || return 1
  "${T}" put root "$1" "${remote}" > /dev/null || return 1
  A7_JSON+=("${remote}")
  A7_STAGED="${remote}"
}

# a7_pod_create <name> <netns> <localdir>  -> sets A7_ID (pod id, 64 hex) or fails
a7_pod_create() {
  local name="$1" ns="$2" dir="$3" j id
  [[ "${name}" == ${A7_PREFIX}* ]] || { echo "a7: refusing pod name without prefix: ${name}" >&2; return 1; }
  a7_render "${dir}/${name}.json" pod --name "${name}" --hostname "${name:0:60}" --network-namespace "${ns}" || return 1
  echo "   config ${name}: $(cat "${dir}/${name}.json")" >&2
  a7_stage "${dir}/${name}.json" "${name}.json" || return 1; j="${A7_STAGED}"
  id="$(a7_q "qcmctl pod create -I ${j}")"
  local rc=$?
  [[ "${id}" =~ ^[0-9a-f]{64}$ ]] && A7_PODS+=("${name}")
  echo "   pod create ${name} exit=${rc} -> ${id}" >&2
  [[ "${id}" =~ ^[0-9a-f]{64}$ ]] || return 1
  A7_ID="${id}"
}

# a7_ctr_create <name> <localdir> <render-config container args (without --name)...> -> sets A7_ID
a7_ctr_create() {
  local name="$1" dir="$2"; shift 2
  [[ "${name}" == ${A7_PREFIX}* ]] || { echo "a7: refusing container name without prefix: ${name}" >&2; return 1; }
  a7_render "${dir}/${name}.json" container --name "${name}" "$@" || return 1
  echo "   config ${name}: $(cat "${dir}/${name}.json")" >&2
  local j id rc
  a7_stage "${dir}/${name}.json" "${name}.json" || return 1; j="${A7_STAGED}"
  id="$(a7_q "qcmctl container create -I ${j}" 2>&1)"; rc=$?
  [[ "${id}" =~ ^[0-9a-f]{64}$ ]] && A7_CTRS+=("${name}")
  echo "   container create ${name} exit=${rc} -> ${id}" >&2
  [[ "${id}" =~ ^[0-9a-f]{64}$ ]] || return 1
  A7_ID="${id}"
}

a7_state() { a7_q "qcmctl container status $1 | awk '\$1==\"State\"{print \$2}'"; }

# a7_ctr_json <name>: container status as JSON (one line)
a7_ctr_json() { a7_q "qcmctl container status -O json $1"; }
a7_pod_json() { a7_q "qcmctl pod status -O json $1"; }
# a7_ctr_pid <name>: host pid from annotations["com.qnx.containers.container.status.pid"] (A7 Task 1(c))
a7_ctr_pid() { a7_ctr_json "$1" | python3 -c 'import json,sys; print(json.load(sys.stdin)["status"]["annotations"]["com.qnx.containers.container.status.pid"])' 2>/dev/null || true; }
# a7_pod_ip <name>: status.network.ip (A7 Task 1(c))
a7_pod_ip() { a7_pod_json "$1" | python3 -c 'import json,sys; print(json.load(sys.stdin)["status"]["network"]["ip"])' 2>/dev/null || true; }

# a7_ctr_stop_if_running <name> [timeout_s]
a7_ctr_stop_if_running() {
  local s; s="$(a7_state "$1")"
  if [ "${s}" = "Running" ]; then a7_q "qcmctl container stop -T ${2:-5} $1"; echo "   stop $1 exit=$?" >&2
  else echo "   stop $1 skipped (state ${s:-unknown})" >&2; fi
}

# a7_ctr_remove <name>: stop if running, remove, forget
a7_ctr_remove() {
  a7_ctr_stop_if_running "$1"
  a7_q "qcmctl container remove $1"; echo "   container remove $1 exit=$?" >&2
  local keep=() c; for c in "${A7_CTRS[@]}"; do [ "${c}" = "$1" ] || keep+=("${c}"); done; A7_CTRS=("${keep[@]+"${keep[@]}"}")
}

a7_pod_remove() {
  a7_q "qcmctl pod remove $1"; echo "   pod remove $1 exit=$?" >&2
  local keep=() p; for p in "${A7_PODS[@]}"; do [ "${p}" = "$1" ] || keep+=("${p}"); done; A7_PODS=("${keep[@]+"${keep[@]}"}")
}

# a7_leftovers: names with the prefix still listed on the target (empty = none)
a7_leftovers() {
  a7_q "qcmctl container list | awk 'NR>1{print \$1}' | grep '^${A7_PREFIX}' ; qcmctl pod list | awk 'NR>1{print \$1}' | grep '^${A7_PREFIX}' ; ls ${A7_STAGE}/${A7_PREFIX}*.json 2>/dev/null" || true
}

a7_cleanup() {
  set +e
  echo "-- a7 cleanup: containers=(${A7_CTRS[*]-}) pods=(${A7_PODS[*]-}) staged=${#A7_JSON[@]}"
  local c p
  for c in "${A7_CTRS[@]+"${A7_CTRS[@]}"}"; do a7_ctr_remove "${c}"; done
  for p in "${A7_PODS[@]+"${A7_PODS[@]}"}"; do a7_pod_remove "${p}"; done
  [ "${#A7_JSON[@]}" -eq 0 ] || a7_q "rm -f ${A7_JSON[*]}"
  A7_JSON=()
  A7_LEFT="$(a7_leftovers)"
  echo "-- a7 leftovers (prefix ${A7_PREFIX}): '${A7_LEFT}'"
  a7_q 'qcmctl container list; qcmctl pod list' | sed 's/^/   /'
}
