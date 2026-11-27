# scripts/lib/log.sh: shared logging setup for Ballast host scripts (A6). Source it; don't run it.
#
#   source "${REPO}/scripts/lib/log.sh"
#   ORIG_ARGS=("$@")                       # capture BEFORE argument parsing shifts them away
#   ... parse arguments ...
#   log_init "<logfile>" "$0" "${ORIG_ARGS[@]}"
#   log_on_signal                          # optional: print "interrupted by SIG…" then exit 130/143
#   cleanup() { log_protect_cleanup; ...; }  # first line of any EXIT/cleanup trap handler
#
# Why (A5 defect, results/logs/a5-tests-2026-11-27.txt): GNU `timeout` and other group signals
# hit every process in the process group, including the `tee` behind `exec > >(tee …)`. Once the
# tee was dead, the next echo in a cleanup handler died of SIGPIPE and cleanup stopped part-way.
# So the tee ignores INT/TERM (the disposition survives `exec tee`), and cleanup handlers ignore
# INT/TERM/PIPE while they run.

# log_init <logfile> <script> [args...]: tee all further stdout/stderr to <logfile> (append) and write
# a header line with the script name, its real arguments (shell-quoted) and a timestamp.
log_init() {
  local file="$1" script="$2"
  shift 2
  mkdir -p "$(dirname "${file}")"
  exec > >(trap "" INT TERM; exec tee -a "${file}") 2>&1
  local quoted=""
  [ "$#" -gt 0 ] && quoted="$(printf '%q ' "$@")"
  printf '# %s %s args=%s\n' "$(basename "${script}")" "$(date -Iseconds)" "${quoted% }"
}

# log_on_signal: on SIGINT/SIGTERM print one "interrupted" line and exit with 130/143 (128+signal).
# An EXIT trap, if the caller set one, still runs after this.
log_on_signal() {
  trap 'echo "interrupted by SIGINT"; exit 130' INT
  trap 'echo "interrupted by SIGTERM"; exit 143' TERM
}

# log_protect_cleanup: call first inside a cleanup/EXIT handler so a further signal or a dead log
# pipe cannot cut the cleanup short.
log_protect_cleanup() {
  trap '' INT TERM PIPE
}
