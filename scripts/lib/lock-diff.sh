# scripts/lib/lock-diff.sh: print the lock diff of scripts/build-container-image.sh with repo-relative labels
# (B1 Task 1.2: the A11 build logs carried the absolute repo path in the diff header). Source it; don't run it.
#   lock_diff BEFORE AFTER REPO   unified diff of BEFORE -> AFTER, each line indented by two spaces, labels are
#                                 the paths relative to REPO; both files must lie inside REPO (else exit 2 with a
#                                 message that names neither path); no output when the files are equal; exit 0
lock_diff() {
  local before="$1" after="$2" repo="${3%/}" f
  for f in "${before}" "${after}"; do
    case "${f}" in "${repo}"/*) ;; *) echo "error: lock_diff: a file lies outside the repo" >&2; return 2 ;; esac
  done
  diff -u --label "${before#"${repo}"/}" --label "${after#"${repo}"/}" "${before}" "${after}" | sed 's/^/  /' || true
}
