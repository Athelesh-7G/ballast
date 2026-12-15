# Ballast codelab: from a QNX 8.0.5 VM to a live rollback in the Cockpit

This walks through Ballast in five steps: bring up the QNX target, build, prepare the previous version, run the R1
demo live, and open the Cockpit. Every command is a script in this repository. Commands that were **not run while
this page was written** are marked *(untested here)*; the others were run on the project's own machine (PROMPT 29,
2026-12-15). Results come from QNX 8.0.5 in QEMU x86_64 (emulated), not from vehicle hardware.

## 0. What you need

- Ubuntu 24.04 with KVM, QEMU x86_64, Docker (`docker import` / `docker save` only), gcc, Python 3.
- QNX SDP 8.0.5 at `~/qnx805` with QNX Containers and the HAM package
  `com.qnx.qnx800.target.os_services.ham` (the image build checks for it).
- In **every** terminal (never in `~/.bashrc`):

```bash
source ~/qnx805/qnxsdp-env.sh
cd ballast            # the repository root
```

## 1. Host checks (no QNX needed)

```bash
make verify-host      # builds the pure C11 core, parser, simulator, vehicle logic; runs every host test
```

This prints `# verify-host: PASS` at the end when every step passes.

## 2. Bring up the QNX target

```bash
scripts/build-image.sh          # mkqnximage QEMU x86_64 image, 4 vCPUs, 4 GB; wipes /data  (untested here)
scripts/run-qemu.sh             # start QEMU, in its own terminal                          (untested here)
scripts/pin-qemu.sh             # after EVERY QEMU start: host CPUs 0,2,4,6 + performance   (untested here)
scripts/pin-qemu.sh --verify    # must print VERDICT: TIMING-READY before any timing run
scripts/target.sh ssh root 'uname -a; qcmctl container list'
```

`scripts/target.sh` resolves the guest IP on every call and uses key-only ssh.

## 3. Build the workloads and import the container images

```bash
scripts/build-container-image.sh telematics-agent-140       # 1.4.0, pinned in workloads/images.lock.json  (untested here)
scripts/build-container-image.sh telematics-agent-150rc2    # 1.5.0-rc2, the bad update                   (untested here)
scripts/import-images.sh --all                               # scp + qcmctl image import, idempotent       (untested here)
scripts/import-images.sh --all --verify-only                 # must exit 0                                 (untested here)
scripts/build-qnx.sh                                         # native harness: lka_steer, actuator_gw, vehicle_plant (untested here)
scripts/build-ballastd.sh                                    # the supervisor + ham_launch into build/dlive/
```

## 4. Start the previous version 1.4.0 (once per boot)

`scripts/dlive-run.sh setup` copies and verifies the binaries and **stops** if the previous version is not running.
On a fresh boot, create it first with the sourced helpers of `scripts/lib/a7ctr.sh`, as recorded in
`results/logs/dlive-handoff.md` (pod `ballast-dl-pod-prev`, container `ballast-dl-prev140`, CPU 3 mask `0x8`)
*(untested here: the container was already running)*:

```bash
REPO="$PWD"; T=scripts/target.sh; D="$(mktemp -d)"
source scripts/lib/a7ctr.sh; A7_PREFIX="ballast-dl-"       # do NOT set an a7_cleanup trap: 1.4.0 must stay
a7_pod_create ballast-dl-pod-prev 0 "$D"                     # sets A7_ID to the pod id
mapfile -t A < <(python3 scripts/lib/candidate-configs.py --args 140 0x8 "${A7_ID}")
R=(); i=0; while [ $i -lt ${#A[@]} ]; do [ "${A[$i]}" = --name ] && { i=$((i+2)); continue; }; R+=("${A[$i]}"); i=$((i+1)); done
a7_ctr_create ballast-dl-prev140 "$D" "${R[@]}"
scripts/target.sh ssh root 'qcmctl container start ballast-dl-prev140'
```

Then:

```bash
scripts/dlive-run.sh setup      # prints "target copies verified (sha256)" and the 1.4.0 state and id
```

## 5. Run the R1 demo live

One arm per command; each takes about a minute and refuses to start unless the host is on AC, in the performance
profile, with turbo off, and the VM is TIMING-READY.

```bash
scripts/proof-card.sh                    # one screen of QNX evidence (uname, qcmctl, pidin, abilities, journal)
scripts/demo-live.sh readiness-only      # the baseline: promotes the bad update, lka_steer misses deadlines  (untested here)
scripts/demo-live.sh ballast             # Ballast: rollback ~0.1 s after start, containment, 1.4.0 unchanged
```

`demo-live.sh ballast` prints only the rollout events (CHECK, START, first warning, DECISION, CONTAIN, STOP, the
terminal state) and one summary line, for example (from `results/logs/demo-live-smoke-ballast.txt`):

```
  0.295  START     ballast-dl-cand on cpu_affinity=1
  0.374  DECISION  rollback reason=evidence_fail
  0.374  CONTAIN   pid 131772462, 2 threads -> priority 1 (SchedSet_prio1, 77 us)
```

The full scenario runner is `scripts/dlive-run.sh run --scenario R1|R2|R3|R4|R5 ...`; the README lists the exact
command of every recorded scenario.

## 6. Build the replay and open the Cockpit

```bash
python3 -I scripts/dlive-replay.py results/raw/dlive/<run_id> replay/runs/<run_id>.json   # raw files -> replay JSON
python3 -I scripts/dlive-summary.py                                                       # -> results/qnx/dlive-summary.md
nice -n 19 python3 -I cockpit/build.py                                                    # -> cockpit/dist/
```

Do not rebuild while a live run is active. Then open `cockpit/dist/index.html` in a browser (the replay bundle is a
classic script, so `file://` works) and pick a run; `site/index.html` is the project page with the generated run
table. The smoke page is `cockpit/dist/test/smoke.html`. It was checked here through a local web server
(`python3 -m http.server`, opened from the repository root).

## 7. What to read next

- `results/qnx/dlive-summary.md`: every live run, its decision, timings and counts (generated).
- `docs/CLAIMS.md`: each claim with its evidence file, command, class and limits.
- `docs/ARCHITECTURE.md`, `docs/REPLAY_SCHEMA.md`, `docs/PLATFORM_FACTS.md`.
