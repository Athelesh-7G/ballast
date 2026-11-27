# Platform facts

Measured platform behaviour for Ballast (CLAUDE.md §3, plan §0 rule 6). One row per fact. `[GATE]` measured in the feasibility gate (27 Nov 2026); `[MEASURED]` measured since then, with the raw log cited; `[VERIFY]` not yet measured. "Gate §n" refers to `docs/gate/Ballast_Feasibility_Gate_Report_2026-11-27.md`.

| fact | status | evidence (path or section) | date |
|---|---|---|---|
| G1: the container runtime needs 5 binaries (`qcmgr`, `qrunc`, `qcmctl`, `jail`, `tar`) and 4 libs added to the image; boot start order is `qrunc`, then bridge `qcmgrbr0`, then `qcmgr` | [GATE] | Gate §4 M2; `docs/gate/evidence/system_files.custom`, `docs/gate/evidence/post_start.custom` | 2026-11-27 |
| G2: `docker buildx` is absent, and no base image is needed: static QNX binary → `tar` → `docker import` → `docker save` → `scp` → `qcmctl image import` works | [GATE] | Gate §2 (Image build), §3 (Docker), §4 M3 | 2026-11-27 |
| G3: default `/data` was 61 MB; `--data-size=4096` fixed it | [GATE] | Gate §2 (Data space), §3 (Final target image); `docs/gate/evidence/options` (`OPT_DATA_SIZE='4096'`) | 2026-11-27 |
| G4: unpinned QEMU on the hybrid CPU gave ~3% false deadline misses (87/3000); restricting all QEMU threads to host CPUs 0,2,4,6 plus the performance profile gave 0 | [GATE] | Gate §2 (Timing quality), §4 M4 | 2026-11-27 |
| G5: the guest IP changes each boot (.187, then .189); resolve with `mkqnximage --getip` | [GATE] | Gate §6 (Per-session routine, step 5) | 2026-11-27 |
| G6: a root container can set `SCHED_FIFO` priority 60 and pin a CPU via `ThreadCtl(_NTO_TCTL_RUNMASK)` (`interf: prio=60 setsched_rc=0 runmask_cpu=1 rc=0`) | [GATE] | Gate §4 M5 | 2026-11-27 |
| G7: POSIX shm created by a native process is not visible inside a container (ENOENT) | [GATE] | Gate §2 (Shared primitive), §7 risk 1 | 2026-11-27 |
| G8: `qcmctl container logs` takes a container name; the pod ID comes from `qcmctl pod create -I` | [GATE] | Gate §6 (qcmctl cheat sheet) | 2026-11-27 |
| G9: containers whose image has no `USER` need `run_as_user`/`run_as_group` in the container config | [GATE] | Gate §6 (qcmctl cheat sheet, container JSON), §4 M5 | 2026-11-27 |
| G10: the interference effect is large and clean: 0/1000 → 272/1000 (27%) → 0/1000 | [GATE] | Gate §4 M5 | 2026-11-27 |
| Host CPU: 12th Gen Intel Core i5-12450H; kernel Linux 7.0.0-44-generic | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §0 | 2026-11-27 |
| Host P/E cores: `/sys/devices/cpu_core/cpus` = `0-7` (P-core), `/sys/devices/cpu_atom/cpus` = `8-11` (E-core); `topology/core_type` absent; max freq 4400000 kHz on 0-7 and 3300000 kHz on 8-11 (supporting evidence only) | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §5 | 2026-11-27 |
| Logical CPUs 0, 2, 4, 6 are on distinct physical cores: package:core_id = 0:0, 0:4, 0:8, 0:12; siblings 0-1, 2-3, 4-5, 6-7 | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §5 | 2026-11-27 |
| QNX SDP: `~/qnx805/qnxsdp-env.sh` present; `QNX_HOST=~/qnx805/host/linux/x86_64`, `QNX_TARGET=~/qnx805/target/qnx`; `qcc`, `mkqnximage` and `ntox86_64-objdump` resolve inside `~/qnx805` (the objdump resolves to `x86_64-pc-nto-qnx8.0.0-objdump-2.43.0`) | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §1 | 2026-11-27 |
| Docker 29.1.3 (`29.1.3-0ubuntu3~24.04.2`); `docker buildx` absent (`unknown command`), consistent with G2 | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §2 | 2026-11-27 |
| `/dev/kvm` present, `crw-rw---- root:kvm`, read-write for the build user; host QEMU 8.2.2 (Debian 1:8.2.2+ds-0ubuntu1.18) | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §3 | 2026-11-27 |
| HOST interface for mkqnximage QEMU is **`br0`**, *derived, not observed*: `OPT_NETWORK` is unset in `options`, so `qemu/runimage` defaults to `nat`, then picks `virbr0` if `brctl show` lists it, otherwise `br0`; no `virbr0` exists. QEMU was not running, so no live command line was read | [MEASURED] (derived) | `results/logs/env-check-2026-11-27.txt` §4 | 2026-11-27 |
| **`br0` does not exist on the host now** (`ip -br link show br0` → `Device "br0" does not exist.`); the only host bridge is `docker0` (DOWN). `/etc/qemu/bridge.conf` allows `virbr0` and `br0`. The gate recorded `br0` up (Gate §3), so the bridge does not appear to persist across host reboots `[VERIFY]` | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §4 | 2026-11-27 |
| Power profile: `powerprofilesctl` present; current profile `performance` (read only, not set by the check) | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §6 | 2026-11-27 |
| Disk: `/` 74G, 25G used, 46G available; `qnx-vm/output` 4.2G (at `ballast-feasibility-gate/qnx-vm/output`) | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §7 | 2026-11-27 |
| QEMU not running at check time (no `qemu.pid`; no `qemu-system` process), so the QEMU thread affinity was not checked | [MEASURED] | `results/logs/env-check-2026-11-27.txt` §8 | 2026-11-27 |
| The mkqnximage target directory is now `~/ballast/ballast-feasibility-gate/qnx-vm`, not `~/ballast/qnx-vm` (plan §17, CLAUDE.md §6); its generated metadata (`di.params`, `disk-qemu.vmdk`, `runimage` pidfile/disk args) uses relative `output/…` paths, so `mkqnximage --run` from the new directory is expected to work `[VERIFY]` | [MEASURED] (file inspection) | `ballast-feasibility-gate/qnx-vm/output/di.params`; `~/qnx805/host/common/mkqnximage/qemu/runimage` (`-pidfile output/qemu.pid`) | 2026-11-27 |
| Native process → container pod-IP TCP reachability (proxy; else the §5.5 fallback chain) | [VERIFY] | not yet measured (plan §13 A, §18) | — |
| Supervisor priority values above 63 and the privileges they need; a test process sets FIFO 70 with `PROCMGR_AID_PRIORITY` and fails without it | [VERIFY] | not yet measured (plan §5.2, §13 A, §18) | — |
| Whether a programmatic `qcmgr` API exists (the plan assumes the `qcmctl` CLI with timeouts) | [VERIFY] | not yet measured (plan §18) | — |
| `ham` is present in the image, and HAM restarts a killed test process | [VERIFY] | not yet measured (plan §13 A, §18) | — |
| Container network mode for proxy fallback 1 | [VERIFY] | not yet measured (plan §18) | — |
| Readability of container thread priorities from a native process (§5.2 cap check) | [VERIFY] | not yet measured (plan §13 A, §18) | — |
| Container mount options for cross-boundary shared objects (G7); not on the critical path | [VERIFY] | not yet measured (plan §18) | — |
| `/data` filesystem type, `fsync()` behaviour and cost, virtual-disk sync support; QEMU `-drive cache=` mode | [VERIFY] | not yet measured (plan §7.5, §13 A, §18) | — |
| Method to read another process's per-thread runmask, and the abilities it needs (else placement is declared + self-reported) | [VERIFY] | not yet measured (plan §5.2, §18) | — |
| `SchedSet` on another UID's threads (containment), and direct-kill abilities | [VERIFY] | not yet measured (plan §4A.7, §13 A containment probe, §18) | — |
| `actuator_gw` absolute-timer jitter, and its worst-case execution time | [VERIFY] | not yet measured (plan §5.2, §13 A, §18) | — |
| Container `cpu_affinity` field name in the container JSON | [VERIFY] | not yet measured (plan §5.2, §18) | — |
| Thread inspection via `DCMD_PROC_TIDSTATUS`/`SchedGet` with `PROCMGR_AID_SCHEDULE` on a non-root container | [VERIFY] | not yet measured (plan §5.2, §13 A, §18) | — |
| A non-root container can set FIFO ≤ 63 and its own runmask | [VERIFY] | not yet measured (plan §5.2, §13 A, §18) | — |
| A candidate cannot exceed priority 63 without `PROCMGR_AID_PRIORITY` (checked from inside a container) | [VERIFY] | not yet measured (plan §5.2, §13 A) | — |
| R0 effect of rc2 beside `mirror_ctl` (CPU 3), and beside `lka_steer` (CPU 1) | [VERIFY] | not yet measured (plan §4A.1, §5.2, §13 A, §18) | — |
| P0: wake-up latency of a FIFO 70 stub thread on CPU 2 while rc2 runs on CPU 2 and on CPU 1 | [VERIFY] | not yet measured (plan §5.2, §13 A) | — |
| `qcmgr`/`qrunc` default priority, and whether it can be raised | [VERIFY] | not yet measured (plan §5.2, §13 A, §18) | — |
| Containment probe: thread lowering via `SchedSet` and direct kill of a non-root rc2 worker; abilities required; latency over ≥ 30 trials; `lka_steer` late cycles before and after | [VERIFY] | not yet measured (plan §13 A) | — |
