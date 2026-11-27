# Ballast: Feasibility Gate Report

**Project:** Ballast, a real-time-aware container rollout supervisor
**Event:** QNX Global Hackathon (Devpost), category Automotive & Mobility
**Author:** Athelesh Balachandran
**Gate date:** 27 November 2026
**Submission deadline:** 15 December 2026, 2:00 PM EST (that is 16 December, 00:30 IST)
**Target:** QNX Containers 1.0 on QNX SDP 8.0.5, QEMU x86_64, software-only

---

## 1. Verdict

**The feasibility gate is PASSED. M1, M2, M3, M4 and M5 all met their pass conditions on 27 November 2026.**

The central risk in the brief was that a container might not run beside a native real-time app on the QEMU target. That risk is now retired. Three things were demonstrated with measurements:

1. A container runs on the QNX target and a native real-time app runs beside it.
2. A container can degrade the critical app's deadline behaviour in a controlled, declared way (0 misses to 27% misses).
3. Stopping that container restores the critical app to 0 misses while a benign container keeps running. That is a rollback demonstrated by hand.

| Milestone | Pass condition (Brief §18) | Result | Status |
|---|---|---|---|
| M1 | Build host ready, QNX SDP and QEMU target boots | Done earlier, Ubuntu 24.04 native, KVM | PASS |
| M2 | Container runtime present on target | qrunc, qcmgr, qcmctl, jail, tar in `/system/bin`; daemons auto-start | PASS |
| M3 | A container image imports and runs | `local/hello-qnx:v0`, pod Ready, container Running, log visible | PASS |
| M4 | Native RT app runs beside a container, deadline-miss counter works | `crit` beside `work`: 0 misses pinned; measurable misses unpinned | PASS |
| M5 | Declared interference degrades the critical app; rollback restores it | 0 → 272/1000 (27%) → 0 | PASS |

Overall: **5 of 5 milestones passed, with no milestone waived and no pass condition redefined.**

---

## 2. Expected vs actual

| Area | What I expected | What happened | Verdict |
|---|---|---|---|
| Host | Possible VM/WSL2 trouble | Native Ubuntu 24.04 with KVM; QEMU runs with `--enable-kvm --cpu host` | Better than expected |
| Container runtime | May need building from source | All binaries ship in the SDP; only needed to add 5 binaries and 4 libs to the image | Better |
| Image build | Assumed `docker buildx` and a base-image script | buildx is absent, and the brief's claim that the SDP ships a base-image build script is wrong. Static binary plus `docker import` works with no base image | Different, and simpler |
| Data space | Default was enough | Default `/data` was 61 MB. Rebuilt with `--data-size=4096` (4.0 GB, 3.8 GB free) | Fixed |
| Timing quality | Expected some jitter | Unpinned QEMU vCPUs on the hybrid i5-12450H caused ~3% false deadline misses. Restricting all QEMU threads to P-core threads 0,2,4,6 (`taskset -a`, a process-wide mask, not per-vCPU pinning) gave **0 misses** with max response ~1.45 ms against a 5 ms deadline | Found and fixed a measurement artifact |
| Interference | Hoped to see a visible effect | 27% deadline misses and ~7.7 ms max response, which clearly crosses the 5 ms deadline | Better than hoped (clean demo signal) |
| Rollback | Expected to need extra work | Stopping the interferer restored 0 misses immediately | As expected |
| Shared primitive across container boundary | Hoped POSIX shm would be shared | `/dev/shmem` object from a native process is **not visible** inside the container (ENOENT) | Worse; handled by a declared alternative (section 7) |

**What improved during testing:** the false-miss rate went from 2.9% (87 of 3000) to 0 after CPU pinning and the performance power profile, which made the later 27% figure trustworthy rather than noise.

---

## 3. Environment (everything used)

### Hardware and host
| Item | Value |
|---|---|
| Machine | MSI GF63 Thin 12VE |
| CPU | Intel i5-12450H. CPUs 0-7 are 4 P-cores x 2 threads at 4400 MHz; CPUs 8-11 are 4 E-cores at 3300 MHz |
| RAM | 15 GiB |
| Host OS | Ubuntu 24.04 (dual-boot), Ubuntu partition 74 GB, ~45 GB free before cleanup |
| Docker | 29.1.3, no buildx; root dir `/var/lib/docker` |
| Virtualisation | Native KVM (`/dev/kvm`), bridge `br0` up |

Native dual-boot was chosen over a VM or WSL2 because nested virtualisation distorts timing, and timing is the thing Ballast measures.

### QNX software
| Item | Value |
|---|---|
| QNX SDP | 8.0.5 in `~/qnx805` (clean install, the one in use) |
| QNX Containers | 1.0, installed in `~/qnx805` |
| QNX Software Center | `~/qnx` (never delete) |
| Old install | `~/qnx800` (unused, to be removed, see section 9) |
| Environment | `source ~/qnx805/qnxsdp-env.sh` in each terminal; never put it in `~/.bashrc` |
| Toolchain | `qcc -V gcc_ntox86_64` (static for container images) |
| Image builder | `mkqnximage --type=qemu --arch=x86_64` |

### Final target image
```
mkqnximage --type=qemu --arch=x86_64 --cpu=4 --ram=4G --data-size=4096 --clean --build
mkqnximage --run
```
Later snippet-only changes use `--build` without `--clean`.

### Project files (under `~/ballast`)
| Path | Purpose |
|---|---|
| `qnx-vm/local/snippets/system_files.custom` | Copies runtime binaries and libs into the target image |
| `qnx-vm/local/snippets/post_start.custom` | Starts qrunc, creates bridge, starts qcmgr at boot |
| `hello/hello.c` | Static test container (`local/hello-qnx:v0`, 463 kB) |
| `crit/crit.c` | Critical native app: 10 ms period, 5 ms deadline, SCHED_FIFO, miss counter |
| `work/work.c` | Benign container, ~10% CPU (`local/work-qnx:v1`) |
| `shm/shmtest.c` | Shared-memory visibility probe (`local/shm-qnx:v1`) |
| `interf/interf.c` | Declared interferer, priority 60 FIFO on CPU 1 (`local/interf-qnx:v2`) |

---

## 4. Evidence by milestone

### M1: Build host and QNX target boot
- Ubuntu 24.04 native with KVM. QEMU runs `--enable-kvm --cpu host`.
- Target boots to "Startup complete" with an auto-logged-in root shell (`#`).
- Note: there is no login step on the console. Default users are `root` and `qnxuser` (password equals username).

### M2: Container runtime on the target
Added to `system_files.custom`:
```
bin/qcmgr=usr/bin/qcmgr
bin/qrunc=usr/bin/qrunc
bin/qcmctl=usr/bin/qcmctl
bin/jail=usr/sbin/jail
bin/tar=bin/tar
lib/libcontainer.so.1=lib/libcontainer.so.1
[type=link] lib/libcontainer.so=libcontainer.so.1
lib/libqrunc.so.1=usr/lib/libqrunc.so.1
lib/libqcmgr.so.1=usr/lib/libqcmgr.so.1
```
Appended to `post_start.custom`:
```
mkdir -p /var/lib /var/run
/system/bin/qrunc -l "locations=slog2,slogpages=8,verbosity=info" &
sleep 1
ifconfig bridge create name qcmgrbr0
/system/bin/qcmgr -b qcmgrbr0 -l "locations=slog2,slogpages=8,verbosity=info" &
```
**Evidence:** `which` shows all five binaries in `/system/bin`; `qcmctl --help` works; `pidin` shows both daemons running; after reboot the daemons start automatically and `qcmctl image list` returns an empty list (runtime alive, nothing imported).

Bug found and fixed: `qcmctl` first failed with a missing `libqcmgr.so.1`. The needed libraries were found with an `objdump` NEEDED-libs loop, and only `libqrunc.so.1` and `libqcmgr.so.1` were missing.

### M3: Container image imports and runs
Pipeline (no buildx needed):
```
qcc -V gcc_ntox86_64 -static -o hello hello.c
tar --numeric-owner -C rootfs -c . | docker import --platform linux/amd64 --change 'ENTRYPOINT ["/hello"]' - local/hello-qnx:v0
docker save local/hello-qnx:v0 -o hello.tar
scp hello.tar qnxuser@<guest-ip>:/data/home/qnxuser/
qcmctl image import hello.tar -n local/hello-qnx:v0
```
**Evidence:**
- `qcmctl image list` shows `local/hello-qnx v0 ea7a60130a9d 463.47kB`
- Pod `ballast-pod1` is Ready
- Container `hello1` Running, PID 720914
- Log: `Hello from a QNX container! tick=0`

### M4: Native RT app beside a container
`crit` runs at SCHED_FIFO on CPU 1 (`on -C 1 ./crit 30 60`): 10 ms period, 5 ms deadline, ~1 ms calibrated work.

| Condition | Cycles | Misses | Max response |
|---|---|---|---|
| Baseline, unpinned QEMU | 1000 | 0 | 3.4-4.3 ms |
| With `work1`, unpinned QEMU | 3000 | **87 (2.9%)** | up to 7.9 ms |
| After pinning QEMU to P-cores + performance profile, with `work2` | 3000 | **0** | ~1.45 ms |
| Pinned baseline on CPU 1 | 1000 | 0 | 1.5-1.9 ms |

The 87 misses were a **host-noise artifact**, not a container effect. Fix:
```
powerprofilesctl set performance
taskset -a -cp 0,2,4,6 $(cat ~/ballast/qnx-vm/output/qemu.pid)
```

### M5: Declared interference and rollback
`interf` runs as root inside the container (`run_as_user: 0`) at SCHED_FIFO priority 60, pinned to CPU 1, 6 ms busy / 4 ms sleep. Startup log: `interf: prio=60 setsched_rc=0 runmask_cpu=1 rc=0`, which proves a container can set real-time priority and CPU affinity.

| Phase | State | Cycles | Misses | Max response |
|---|---|---|---|---|
| P1 | `work3` only | 1000 | 0 | ~2.0 ms |
| P2 | `interf2` running | 1000 | **272 (27%)** | ~7.8 ms |
| P3 | `interf2` stopped (Exited, code 15, signaled), `work3` still Running | 1000 | **0** | ~2.0 ms |

Earlier 30 s run: `interf1` gave 816/3000 (27%), max ~7.7 ms, consistent with P2, so the effect is repeatable at least once.

This is the Ballast core loop in miniature: healthy, degrade, roll back, healthy, with a benign container surviving throughout.

---

## 5. How successful was the gate

- **Pass rate:** 5/5.
- **Signal quality:** the degraded state (27%) is separated from the healthy state (0%) by a wide margin, so a health gate with a simple threshold will work.
- **Measurement honesty:** the host-noise artifact was found and removed rather than hidden. This is a strength to show judges.
- **Biggest finding:** the whole pipeline needs no base image, no buildx, and no paid or hidden tooling.
- **Residual risks (section 7):** all are scoped and none block the build.

---

## 6. Facts you must know for the build

### Per-session routine (do this every time)
1. Terminal A (QNX console): `cd ~/ballast/qnx-vm && source ~/qnx805/qnxsdp-env.sh && mkqnximage --run`
2. Terminal B (Ubuntu): `source ~/qnx805/qnxsdp-env.sh`
3. Pin QEMU: `taskset -a -cp 0,2,4,6 $(cat ~/ballast/qnx-vm/output/qemu.pid)` (**must be repeated after every QEMU start**, not yet automated)
4. `powerprofilesctl set performance`
5. Get the guest IP: `mkqnximage --getip` (**the IP changes every boot**: it was .187, then .189; never reuse an old one)
6. Exit QEMU: Ctrl+A then x, or `mkqnximage --stop`

### qcmctl cheat sheet
```
qcmctl image import <tar> -n local/name:tag
qcmctl image list
POD=$(qcmctl pod create -I /tmp/pod-config.json)
qcmctl container create -I /tmp/c.json
qcmctl container start|stop|status|logs <name-or-id>
qcmctl container list
```
Logs take a container **name**, not a command substitution. Pod JSON:
```json
{"config":{"metadata":{"name":"ballast-pod1"},"qnx":{"network_namespace":0},"hostname":"ballast1"}}
```
Container JSON (use `run_as_user` 0 only where real-time priority is required):
```json
{"pod_sandbox_id":"$POD","config":{"metadata":{"name":"X"},"image":{"image":"local/x:v1"},"qnx":{"security_context":{"run_as_user":10,"run_as_group":10}}}}
```

### Rules that decide the design
- Run the supervisor at a priority **above** any injected interference, and prove it works while the critical loop is starved. This is not yet tested.
- Rules decide, AI narrates. No LLM in the promote or rollback path.
- No invented numbers: the AI may only cite values written in the journal.
- `cpu_affinity` is placement, not a quota. rlimits are per process. There is no aggregate container CPU enforcement. State this plainly in the README.
- Say "demonstrates safe rollout behaviour", never "certified" or "safe for production".
- Name the QNX version (8.0.5), target (QEMU x86_64) and toolchain in the build instructions.

---

## 7. Open risks and caveats (stated openly)

| # | Risk | Status | Plan |
|---|---|---|---|
| 1 | POSIX shared memory from a native process is invisible inside a container (ENOENT); priority inversion across the boundary through a shared mutex is **unproven** | Mount options unknown; the brief's "Appendix: Container Configuration" page was not found. [UNVERIFIED] whether a bind mount exposes it | Declared mechanism for the demo is same-priority contention (priority 60 FIFO, CPU 1). Investigating mount options is a plan extension |
| 2 | Interference result is from single runs | One 30 s run and one 3-phase run | Benchmark protocol in `PROJECT_PLAN.md` §10.2: 30 trials per condition, trial-level bootstrap intervals (step A) |
| 3 | QEMU CPU restriction is manual | Works but fragile; it is a process-wide mask, not per-vCPU pinning | Scripted in step A |
| 4 | Dynamic binaries need a base image | Deferred; static binaries are enough | Revisit only if a candidate app needs libc dynamically |
| 5 | Supervisor under starvation untested | Not part of the gate | P0 reaction probe in step A; R1–R4 with the real supervisor, proxy and HAM in step E, judged against the bounds in `PROJECT_PLAN.md` §4A.7 |
| 6 | Rollback so far is "stop the bad container" | The brief wants versioned rollout (v1 stop, v2 start, rollback restarts v1) | Step D (engine on QNX) |
| 7 | Emulated timing on QEMU is not hard real-time proof | Inherent | Say so in the README |

---

## 8. Build plan from here

The build order, exit gates and engineering standard now live in **`PROJECT_PLAN.md` (v13.2)**, which supersedes the phase table of the original brief. In short: QNX harness, vehicle twin and platform facts; portable core and simulator; explorer, reference model and mutants; engine on QNX; submittable skeleton; safety, recovery and resilience (R1–R4); verification campaign; presentation; submission. Extensions follow the core.

### Architecture sketch (as of `PROJECT_PLAN.md` v13.2)
```
update manifest ─▶ ballast-supervisor (native, FIFO 70, CPU 2; restarted by ham on CPU 0)
                     ├─ qcmctl ─▶ qcmgr/qrunc ─▶ telematics-agent 1.4.0 / 1.5.0-rcN (PARKED or DRIVE) / 2.0.0 migration (PARKED only); placement from manifest
                     ├─ health ◀─ lka_steer (FIFO 60, CPU 1) · mirror_ctl (FIFO 50, CPU 3)
                     ├─ route ──▶ ballast-proxy (native) ─▶ active version (one authoritative backend; CLOSED fail-safe at boot)
                     └─ journal (append-only, fsync, boot_id)
lka_steer ─▶ actuator_gw (check at release+5 ms, ACTIVE/DEGRADED/UNAVAILABLE) ─▶ vehicle_plant (lane-frame bicycle model)
telemetry ─▶ Ballast Cockpit (host: vehicle · ECU · update · driver HMI; replay, A/B, live)
```
Failure modes to design for before optimizing: supervisor crash mid-rollout (journal replay), qcmgr unresponsive (timeout and retry-safe commands), partial import (idempotent IMPORT), health source silent (fail closed: treat as unhealthy), stale PID or container state after a QEMU restart.

---

## 9. Disk cleanup: removing the unused `~/qnx800`

**Do not `rm -rf ~/qnx800` by hand.** QNX Software Center keeps a record of each installation, and a manual delete leaves a stale entry.

Official procedure, per the QNX Software Center User's Guide ("Add, choose, or remove installations"):
1. Open QNX Software Center (installed in `~/qnx`).
2. In the **installation selector** (top-right dropdown by the gear icon), choose the **qnx800** installation. Confirm it is not `qnx805`.
3. Go to the **Advanced** tab.
4. Click **Remove Installation** (bottom right), then **OK** at the confirmation.
5. Wait for it to finish (the docs say it can take a couple of minutes). **Do not close Software Center until it completes.** An earlier release note records that exiting early could leave content on disk.

Do **not** use the command-line `-cleanInstall`: it deletes all files in the *active* installation. Do not touch `~/qnx`.

Verify afterward:
```
du -sh ~/qnx800 2>/dev/null; ls -d ~/qnx800 2>/dev/null
df -h /
source ~/qnx805/qnxsdp-env.sh && echo $QNX_HOST
```
Expected: about 3.6 GB freed and `qnx805` still working. [UNVERIFIED] whether Software Center deletes the empty `~/qnx800` folder itself. If an empty folder is left, confirm with `ls -A ~/qnx800` that it is empty, then `rmdir ~/qnx800`.

---

## 10. Additional modules to add after the core works

| Module | Value | Cost | Priority |
|---|---|---|---|
| Manifest schema and policy format (documented) | Turns the demo into a **framework**, which the brief calls the cheapest ceiling lift | Low, mostly docs | High |
| Codelab: "Safe container rollout on QNX" | Targets the Best Codelab bonus ($3,500); doubles as the README tutorial | Low | High |
| QNX-specific depth (qcmgr/qcmctl/qrunc, SCHED_FIFO, affinity, slog2) | Targets Best use of QNX-specific Technologies ($3,500). [VERIFY they stack with a category win] | Low if tracked as you build | High |
| Hold-down timer and rollout journal | Needed by the engine anyway | Medium | Core |
| Repeated-trial benchmark harness | Gives mean and spread for every claim | Low | High |
| Console failure-explanation panel | Legible rollback story for judges | Medium | Core |
| AI incident brief + manifest diff (journal-only, rules decide) | Adds roughly half a point per the brief | Medium | Extension (after core) |
| `/dev/ballast` and `libballast_probe.h` | Clean integration contract for any critical app | Medium | Extension (after core) |
| Multi-variant manifests | Fits the QNX CES 2027 / Alloy Kore roadmap narrative (19 Nov announcement) | Medium | Extension |
| Shared-primitive priority-inversion demo | Strongest RT story, but unproven | High, uncertain | Extension (needs a working mechanism) |

---

## 11. Immediate next actions

1. Remove `qnx800` (section 9) and report `df -h /` before and after.
2. Put `~/ballast` under git, commit the evidence (sources, snippets, this report), and choose a licence now (public, licensed repo is a submission requirement).
3. Done: `PROJECT_PLAN.md` is frozen at v13.2 (vehicle realism added in v10, corrected in v11–v13.2). Further changes come only from measured platform facts or test defects.
4. Say "go". Then install Claude Code on Ubuntu (the install command will be verified against current docs first) and start step A of `PROJECT_PLAN.md`.

---

*Evidence in this report comes from terminal output captured on 27 November 2026. Items marked [UNVERIFIED] or [ASSUMPTION] were not confirmed in that session.*
