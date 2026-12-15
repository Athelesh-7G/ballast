# Contain a runaway process on QNX 8.0: procmgr abilities, SchedSet and a resource manager in three small steps

**What you will build:** a periodic real-time thread that measures its own lateness, a
"runaway" process that ruins it, a small root tool that contains the runaway by lowering
the priority of every one of its threads, and a resource manager that publishes the victim's
counters at `/dev/codelab/status`.
**Time needed:** about 30 minutes (build 1 minute, each step 1 to 2 minutes of target time).
**Platform:** QNX 8.0 (QNX SDP 8.0.5, `qcc` 12.2.0 for `gcc_ntox86_64`); target: QNX 8.0
running in QEMU x86_64 with KVM, 4 vCPUs, 4 GB, built with `mkqnximage`.
**Authored 15 Dec 2026.** Every command below was run on that target and every output is
pasted verbatim from the run logs. The target is an **emulated system: timing numbers are
indicative only** and will differ on your machine and on real hardware.

## Overview

On a real-time OS a higher-priority `SCHED_FIFO` thread that never blocks starves every
lower-priority thread on its CPU. Killing it is one answer; another is *containment*: leave
the process alive (for diagnosis, or because its owner must decide) but move all its
threads to the lowest priority so the important work runs again. On QNX that is three
kernel features working together:

1. **Runmasks and priorities** decide which thread runs where (`ThreadCtl`, `pthread_setschedparam`).
2. **Procmgr abilities** decide who may change another process's scheduling
   (`procmgr_ability`, `PROCMGR_AID_SCHEDULE`); `SchedSet` does the change.
3. A **resource manager** (`iofunc`/`dispatch`) turns internal state into a file any tool can `cat`.

| Program | Runs as | What it does |
|---|---|---|
| `victim` | root (Step 3 registers a path) | CPU 2, `SCHED_FIFO` 20, wakes every 2000 µs, prints its lateness every second; `-r` adds `/dev/codelab/status` |
| `spinner` | `qnxuser` | CPU 2, `SCHED_FIFO` 30, a worker thread spins 20 ms out of every 50 ms |
| `contain` | root | keeps `PROCMGR_AID_SCHEDULE`, lowers every thread of a pid to priority 1 with `SchedSet` |

## What you will learn

- How to pin a thread and its future children to one CPU with `_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT`, and why equal pinning makes interference real.
- How to measure lateness with absolute `clock_nanosleep` releases.
- How to keep (and lock) exactly the ability a privileged tool needs with `procmgr_ability`, and what happens without it.
- How to enumerate another process's threads through `/proc/<pid>/as` and `DCMD_PROC_TIDSTATUS`, and lower them with `SchedSet`.
- How to write a minimal read-only resource manager with `resmgr_attach`, `iofunc_func_init` and a custom `io_read`.

## Prerequisites

- **QNX SDP 8.0.5** on a Linux host (here Ubuntu 24.04), installed at `~/qnx805`.
- **A QNX 8.0 x86_64 target** you can reach with `ssh`/`scp` as `root` and as a normal user
  (`qnxuser` here). This codelab used a QEMU image built with `mkqnximage`
  (`mkqnximage --type=qemu --arch=x86_64 --cpu=4 --ram=4G --build`, then `mkqnximage --run`;
  `mkqnximage --getip` prints the guest IP). In the Ballast repository the same bring-up is
  wrapped by [`scripts/build-image.sh`](../../scripts/build-image.sh) (build the image),
  [`scripts/run-qemu.sh`](../../scripts/run-qemu.sh) (start QEMU) and
  [`scripts/target.sh`](../../scripts/target.sh) (key-based `ssh`/`scp` that looks up the IP on every call).
- The target needs **at least 3 CPUs**: the demo uses CPU 2 (`-c` changes it). Pick a CPU
  nothing important is pinned to (`pidin -F "%a %N %i"` shows runmasks).

All host commands run in the directory that holds this README. Define two helpers once per
shell. On any target:

```sh
TARGET=192.168.1.50   # your target's IP (mkqnximage --getip)
qssh() { ssh "$1@$TARGET" "$2"; }          # qssh <user> '<command>'
qput() { scp -q "$2" "$1@$TARGET:$3"; }    # qput <user> <local-file> <remote-path>
```

Inside the Ballast repository, use the repo helper instead (this is what produced the
outputs below):

```sh
BALLAST=../..
qssh() { "$BALLAST/scripts/target.sh" ssh "$1" "$2"; }
qput() { "$BALLAST/scripts/target.sh" put "$1" "$2" "$3"; }
```

## Step 0: build and copy

[`build.sh`](build.sh) compiles the three programs as static binaries with
`qcc -V gcc_ntox86_64 -Wall -Wextra -Werror -static` into `build/`. Sources:
[`src/codelab.h`](src/codelab.h) (placement helper), [`src/victim.c`](src/victim.c),
[`src/spinner.c`](src/spinner.c), [`src/contain.c`](src/contain.c), [`src/status_rm.c`](src/status_rm.c).

```sh
./build.sh
```

Output (verbatim from `results/logs/codelab-pass2.txt`; commands echoed as they ran):

```text
./build.sh
-rwxrwxr-x 1 athelesh-b athelesh-b 1143288 Dec 15 18:51 build/contain
-rwxrwxr-x 1 athelesh-b athelesh-b 1158792 Dec 15 18:51 build/spinner
-rwxrwxr-x 1 athelesh-b athelesh-b 2403192 Dec 15 18:51 build/victim
```

Create a run directory both users can write to (sticky, like `/tmp`) and copy the binaries:

```sh
qssh root 'mkdir -p /tmp/codelab && chmod 1777 /tmp/codelab'
for b in victim spinner contain; do qput root build/$b /tmp/codelab/$b; done
qssh root 'chmod 755 /tmp/codelab/victim /tmp/codelab/spinner /tmp/codelab/contain; ls -l /tmp/codelab'
```

Output (verbatim from `results/logs/codelab-pass2.txt`; commands echoed as they ran):

```text
qssh root 'mkdir -p /tmp/codelab && chmod 1777 /tmp/codelab'
for b in victim spinner contain; do qput root build/$b /tmp/codelab/$b; done
qssh root 'chmod 755 /tmp/codelab/victim /tmp/codelab/spinner /tmp/codelab/contain; ls -l /tmp/codelab'
total 9190
-rwxr-xr-x  1 root root 1143288 2026-12-15 13:21 contain
-rwxr-xr-x  1 root root 1158792 2026-12-15 13:21 spinner
-rwxr-xr-x  1 root root 2403192 2026-12-15 13:21 victim
```

## Step 1: a victim and a runaway

`victim` places itself with `place()` from `codelab.h`: one `ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT)`
sets the runmask *and* the inherit mask to CPU 2, then `pthread_setschedparam(SCHED_FIFO, 20)`;
both are read back and printed. Its loop advances an **absolute** release time by the period
and sleeps with `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, …)`; lateness is
`now - release`. A late wake-up therefore never shifts later releases, and every period that
woke more than 5000 µs late is counted.

`spinner` uses the same `place()` at priority 30, then creates a worker thread that inherits
CPU 2 and `FIFO 30` and burns 20 ms out of every 50 ms. Both programs are on the same CPU
and the spinner has the higher priority, so it wins every time it is runnable. Priorities up
to 63 and its own runmask need no ability, so a normal user can do this.

First the victim alone (5 s), then start the spinner as `qnxuser` (its pid goes to a file),
look at its threads, and run the victim again:

```sh
qssh root '/tmp/codelab/victim -d 5'
qssh qnxuser 'nohup /tmp/codelab/spinner > /tmp/codelab/spinner.log 2>&1 & echo $! > /tmp/codelab/spinner.pid'
sleep 1
qssh root 'cat /tmp/codelab/spinner.log; pidin -p $(cat /tmp/codelab/spinner.pid) -F "%a %b %N %p %J %U"'
qssh root '/tmp/codelab/victim -d 5'
```

Output (verbatim from `results/logs/codelab-pass2.txt`; commands echoed as they ran):

```text
qssh root '/tmp/codelab/victim -d 5'
victim: pid=13971481 runmask=0x4 inherit=0x4 policy=FIFO prio=20
t=  1s cycles=500 late>5000us: 0 this second, 0 total; worst this second 616 us
t=  2s cycles=1000 late>5000us: 0 this second, 0 total; worst this second 429 us
t=  3s cycles=1500 late>5000us: 0 this second, 0 total; worst this second 1295 us
t=  4s cycles=2000 late>5000us: 0 this second, 0 total; worst this second 913 us
t=  5s cycles=2500 late>5000us: 0 this second, 0 total; worst this second 2500 us
victim: done, cycles=2500 late=0 worst=2500 us
qssh qnxuser 'nohup /tmp/codelab/spinner > /tmp/codelab/spinner.log 2>&1 & echo $! > /tmp/codelab/spinner.pid'
sleep 1
qssh root 'cat /tmp/codelab/spinner.log; pidin -p $(cat /tmp/codelab/spinner.pid) -F "%a %b %N %p %J %U"'
spinner: pid=14004249 runmask=0x4 inherit=0x4 policy=FIFO prio=30
spinner: busy 20 ms every 50 ms
spinner: worker tid=2 policy=FIFO prio=30
     pid tid name               prio STATE                 uid
14004249   1 spinner             30f JOIN                 1000
14004249   2 spinner             30f NANOSLEEP            1000
qssh root '/tmp/codelab/victim -d 5'
victim: pid=14086171 runmask=0x4 inherit=0x4 policy=FIFO prio=20
t=  1s cycles=500 late>5000us: 158 this second, 158 total; worst this second 20589 us
t=  2s cycles=1000 late>5000us: 154 this second, 312 total; worst this second 20589 us
t=  3s cycles=1500 late>5000us: 160 this second, 472 total; worst this second 20665 us
t=  4s cycles=2000 late>5000us: 153 this second, 625 total; worst this second 20648 us
t=  5s cycles=2500 late>5000us: 159 this second, 784 total; worst this second 20669 us
victim: done, cycles=2500 late=784 worst=20669 us
```

Alone, the victim's worst lateness in this run was 2500 µs (timer tick plus emulator).
With the spinner it is 20669 µs, about the spinner's 20 ms busy time, and 784 of 2500
periods woke more than 5 ms late.

## Step 2: contain the runaway with SchedSet

`contain PID` does three things ([`src/contain.c`](src/contain.c)):

1. **Abilities.** One call, checked:
   `procmgr_ability(0, PROCMGR_ADN_ROOT|PROCMGR_AOP_ALLOW|PROCMGR_AOP_LOCK|PROCMGR_AID_SCHEDULE, PROCMGR_AID_EOL)`.
   `PROCMGR_AID_SCHEDULE` is what lets a process change the scheduling of a process with a
   *different user ID*; `AOP_LOCK` freezes it so it cannot be removed later. With `--drop`
   the tool instead denies it (`ADN_ROOT|ADN_NONROOT|AOP_DENY|AOP_LOCK`) to show the failure.
2. **Threads.** `open("/proc/PID/as")`, then `devctl(DCMD_PROC_TIDSTATUS)` with `st.tid = 1, 2, …`
   (each call returns the first thread with a tid ≥ the one asked for, so the loop also skips gaps).
3. **SchedSet.** `SchedSet(pid, tid, SCHED_NOCHANGE, {prio 1})` on each thread, read back with `SchedGet`.

Start a 12 s victim in the background, then try containment three ways: as `qnxuser`, as
root without the ability, and as root with it. Finally read the victim's log:

```sh
qssh root 'nohup /tmp/codelab/victim -d 12 > /tmp/codelab/victim.log 2>&1 &'
sleep 3
qssh qnxuser '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid)'
qssh root '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid) --drop'
sleep 2
qssh root '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid)'
qssh root 'pidin -p $(cat /tmp/codelab/spinner.pid) -F "%a %b %N %p %J %U"'
sleep 8
qssh root 'cat /tmp/codelab/victim.log'
qssh qnxuser 'kill $(cat /tmp/codelab/spinner.pid)'
```

Output (verbatim from `results/logs/codelab-pass2.txt`; commands echoed as they ran):

```text
qssh root 'nohup /tmp/codelab/victim -d 12 > /tmp/codelab/victim.log 2>&1 &'
sleep 3
qssh qnxuser '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid)'
contain: euid=1000 procmgr_ability(SCHEDULE ALLOW|LOCK) -> Operation not permitted
qssh root '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid) --drop'
contain: euid=0 procmgr_ability(SCHEDULE DENY|LOCK) -> EOK
contain: pid=14004249 tid=1 before=FIFO 30  SchedSet(prio 1) -> Operation not permitted  after=SchedGet failed: Operation not permitted
contain: pid=14004249 tid=2 before=FIFO 30  SchedSet(prio 1) -> Operation not permitted  after=SchedGet failed: Operation not permitted
contain: 2 thread(s), result FAILED
sleep 2
qssh root '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid)'
contain: euid=0 procmgr_ability(SCHEDULE ALLOW|LOCK) -> EOK
contain: pid=14004249 tid=1 before=FIFO 30  SchedSet(prio 1) -> EOK  after=FIFO 1
contain: pid=14004249 tid=2 before=FIFO 30  SchedSet(prio 1) -> EOK  after=FIFO 1
contain: 2 thread(s), result CONTAINED
qssh root 'pidin -p $(cat /tmp/codelab/spinner.pid) -F "%a %b %N %p %J %U"'
     pid tid name               prio STATE                 uid
14004249   1 spinner              1f JOIN                 1000
14004249   2 spinner              1f RUNNING              1000
sleep 8
qssh root 'cat /tmp/codelab/victim.log'
victim: pid=14118939 runmask=0x4 inherit=0x4 policy=FIFO prio=20
t=  1s cycles=500 late>5000us: 160 this second, 160 total; worst this second 20618 us
t=  2s cycles=1000 late>5000us: 152 this second, 312 total; worst this second 20566 us
t=  3s cycles=1500 late>5000us: 160 this second, 472 total; worst this second 20571 us
t=  4s cycles=2000 late>5000us: 155 this second, 627 total; worst this second 20582 us
t=  5s cycles=2500 late>5000us: 157 this second, 784 total; worst this second 20619 us
t=  6s cycles=3000 late>5000us: 96 this second, 880 total; worst this second 20572 us
t=  7s cycles=3500 late>5000us: 0 this second, 880 total; worst this second 763 us
t=  8s cycles=4000 late>5000us: 0 this second, 880 total; worst this second 923 us
t=  9s cycles=4500 late>5000us: 0 this second, 880 total; worst this second 1541 us
t= 10s cycles=5000 late>5000us: 0 this second, 880 total; worst this second 2018 us
t= 11s cycles=5500 late>5000us: 0 this second, 880 total; worst this second 606 us
t= 12s cycles=6000 late>5000us: 0 this second, 880 total; worst this second 726 us
victim: done, cycles=6000 late=880 worst=20619 us
qssh qnxuser 'kill $(cat /tmp/codelab/spinner.pid)'
```

What happened:

- As `qnxuser` the tool fails at its **first** call: a non-root process may not *allow*
  itself a privileged ability, so `procmgr_ability` returns `Operation not permitted`.
- As root **after denying** `PROCMGR_AID_SCHEDULE`, opening `/proc/<pid>/as` and walking the
  threads still works, but `SchedSet` and even `SchedGet` on the other user's threads return
  `Operation not permitted`. The ability, not the root user ID, is what grants the change.
- As root **keeping** the ability, both threads go from `FIFO 30` to `FIFO 1`, `pidin` agrees,
  and from the next full second on the victim has no late period again (`t=  7s` to
  `t= 12s`: 0 late, worst 2018 µs; the `t=  6s` second straddles the containment). The spinner still runs
  (it still burns CPU, now only when nothing more important wants CPU 2).

## Step 3: publish the victim's counters with a resource manager

[`src/status_rm.c`](src/status_rm.c) is a minimal read-only resource manager inside the
victim process (`victim -r`):

- `dispatch_create()`, `iofunc_func_init()` for default handlers, then only `io_read` replaced.
- `iofunc_attr_init(&ATTR, S_IFREG | 0444, …)`: one read-only regular file.
- `resmgr_attach(dpp, &ra, "/dev/codelab/status", _FTYPE_ANY, 0, …)` registers the path
  (registering a path needs root, `PROCMGR_AID_PATHSPACE`).
- `io_read` takes a mutex-protected snapshot of the counters, formats one line into a
  static buffer (the reply is sent after the handler returns, so it must not be on the
  stack), honours the client's offset (EOF when it reaches the end) and returns `_RESMGR_PTR`.
- The server thread is created **before** `place()` with `SCHED_OTHER` 10 and the default
  runmask, so serving a `cat` never competes with the 2 ms loop on CPU 2.

Run a 15 s victim with `-r`, read the file as `qnxuser` before the spinner, during it, and
after containment; at the end the path is gone with the process:

```sh
qssh root 'nohup /tmp/codelab/victim -r -d 15 > /tmp/codelab/victim.log 2>&1 &'
sleep 3
qssh qnxuser 'ls -l /dev/codelab; cat /dev/codelab/status'
qssh qnxuser 'nohup /tmp/codelab/spinner > /tmp/codelab/spinner.log 2>&1 & echo $! > /tmp/codelab/spinner.pid'
sleep 3
qssh qnxuser 'cat /dev/codelab/status'
qssh root '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid)'
sleep 3
qssh qnxuser 'cat /dev/codelab/status'
sleep 8
qssh root 'cat /tmp/codelab/victim.log; ls /dev/codelab'
```

Output (verbatim from `results/logs/codelab-pass2.txt`; commands echoed as they ran):

```text
qssh root 'nohup /tmp/codelab/victim -r -d 15 > /tmp/codelab/victim.log 2>&1 &'
sleep 3
qssh qnxuser 'ls -l /dev/codelab; cat /dev/codelab/status'
total 0
-r--r--r--  1 root root 0 2026-12-15 13:22 status
pid=14389273 cpu=2 prio=20 period_us=2000 cycles=1500 late_over_5000us=0 worst_late_us=2859 last_second_worst_us=1511
qssh qnxuser 'nohup /tmp/codelab/spinner > /tmp/codelab/spinner.log 2>&1 & echo $! > /tmp/codelab/spinner.pid'
sleep 3
qssh qnxuser 'cat /dev/codelab/status'
pid=14389273 cpu=2 prio=20 period_us=2000 cycles=3000 late_over_5000us=431 worst_late_us=21176 last_second_worst_us=21153
qssh root '/tmp/codelab/contain $(cat /tmp/codelab/spinner.pid)'
contain: euid=0 procmgr_ability(SCHEDULE ALLOW|LOCK) -> EOK
contain: pid=14463003 tid=1 before=FIFO 30  SchedSet(prio 1) -> EOK  after=FIFO 1
contain: pid=14463003 tid=2 before=FIFO 30  SchedSet(prio 1) -> EOK  after=FIFO 1
contain: 2 thread(s), result CONTAINED
sleep 3
qssh qnxuser 'cat /dev/codelab/status'
pid=14389273 cpu=2 prio=20 period_us=2000 cycles=5000 late_over_5000us=563 worst_late_us=21176 last_second_worst_us=2230
sleep 8
qssh root 'cat /tmp/codelab/victim.log; ls /dev/codelab'
victim: serving /dev/codelab/status
victim: pid=14389273 runmask=0x4 inherit=0x4 policy=FIFO prio=20
t=  1s cycles=500 late>5000us: 0 this second, 0 total; worst this second 1198 us
t=  2s cycles=1000 late>5000us: 0 this second, 0 total; worst this second 2859 us
t=  3s cycles=1500 late>5000us: 0 this second, 0 total; worst this second 1511 us
t=  4s cycles=2000 late>5000us: 101 this second, 101 total; worst this second 21153 us
t=  5s cycles=2500 late>5000us: 168 this second, 269 total; worst this second 21176 us
t=  6s cycles=3000 late>5000us: 162 this second, 431 total; worst this second 21153 us
t=  7s cycles=3500 late>5000us: 132 this second, 563 total; worst this second 21122 us
t=  8s cycles=4000 late>5000us: 0 this second, 563 total; worst this second 1232 us
t=  9s cycles=4500 late>5000us: 0 this second, 563 total; worst this second 1249 us
t= 10s cycles=5000 late>5000us: 0 this second, 563 total; worst this second 2230 us
t= 11s cycles=5500 late>5000us: 0 this second, 563 total; worst this second 1186 us
t= 12s cycles=6000 late>5000us: 0 this second, 563 total; worst this second 2707 us
t= 13s cycles=6500 late>5000us: 0 this second, 563 total; worst this second 1311 us
t= 14s cycles=7000 late>5000us: 0 this second, 563 total; worst this second 1256 us
t= 15s cycles=7500 late>5000us: 0 this second, 563 total; worst this second 1266 us
victim: done, cycles=7500 late=563 worst=21176 us
ls: /dev/codelab: No such file or directory
```

`late_over_5000us` grows while the spinner runs (0, then 431) and stops growing once it is
contained (563 afterwards, the same total the victim prints at the end);
`last_second_worst_us` goes from 1511 to 21153 and back to 2230 µs.

## Clean up

Stop the spinner, check that no codelab process and no `/dev/codelab` remain, and remove
the run directory:

```sh
qssh qnxuser 'kill $(cat /tmp/codelab/spinner.pid)'
sleep 1
qssh root 'pidin -p victim -p spinner -p contain; ls /dev/codelab'
qssh root 'rm -f /tmp/codelab/victim /tmp/codelab/spinner /tmp/codelab/contain /tmp/codelab/*.log /tmp/codelab/*.pid; rmdir /tmp/codelab; ls -d /tmp/codelab'
```

Output (verbatim from `results/logs/codelab-pass2.txt`; commands echoed as they ran):

```text
qssh qnxuser 'kill $(cat /tmp/codelab/spinner.pid)'
sleep 1
qssh root 'pidin -p victim -p spinner -p contain; ls /dev/codelab'
     pid tid name                         prio STATE          Blocked                     
ls: /dev/codelab: No such file or directory
qssh root 'rm -f /tmp/codelab/victim /tmp/codelab/spinner /tmp/codelab/contain /tmp/codelab/*.log /tmp/codelab/*.pid; rmdir /tmp/codelab; ls -d /tmp/codelab'
ls: /tmp/codelab: No such file or directory
```

`pidin` printing only its header means no codelab process is left.

## Troubleshooting

Only problems actually hit while writing this codelab:

- **`sh: cannot create /tmp/codelab/spinner.log: Permission denied`** when the spinner is
  started as `qnxuser`: the run directory was created by root with mode 755. Create it with
  `chmod 1777` as in Step 0.
- **`slay spinner` as `qnxuser` prints `slay: Unable to find process 'spinner'`**, and
  `pidin -p spinner` as root can list an *older* spinner first: this image runs procnto with a
  secure `/proc` (in this setup a normal user could not open `/proc/<pid>/as` even for its own
  processes, which is the likely reason `slay` cannot find it), and picking a pid by name is
  fragile anyway. Record the pid with `echo $! > /tmp/codelab/spinner.pid` and use
  `kill $(cat …)`, as above; `kill` by pid works for the owner.
- **Lateness above 1 ms with no spinner at all** (worst 3242 µs in a 5 s run here): the
  timer tick and the emulator. That is why the "late" threshold is 5000 µs; on hardware with
  a finer clock period you can lower `LATE_US` in `codelab.h`.
- **`incompatible-pointer-types` for `IOF.read = io_read`**: the resmgr headers declare
  handlers with a `void *` OCB unless you tell them the OCB type. `status_rm.c` defines
  `RESMGR_OCB_T` as `struct _iofunc_ocb` before including `<sys/dispatch.h>`.

## Summary

You pinned two `SCHED_FIFO` processes to one CPU and watched the higher-priority one ruin
the other's deadlines; you contained it from outside by keeping exactly one locked ability,
`PROCMGR_AID_SCHEDULE`, and lowering each of its threads with `SchedSet`; you saw that
without the ability the same root process gets `Operation not permitted`, and a normal user
cannot even grant itself the ability; and you published live counters through an 81-line
resource manager that any tool can read with `cat`.

## Next steps

- Make `contain` also `kill()` the process when lowering is not enough: that needs
  `PROCMGR_AID_SIGNAL` for another user's process.
- Drop every ability `contain` does not need (deny-and-lock the rest) and run it as a
  non-root user that was granted only `PROCMGR_AID_SCHEDULE` (it will also need access to `/proc/<pid>/as`).
- Add `io_write` to the resource manager to accept commands, or a blocking read for events.
- See these mechanisms in a larger system: [Ballast](../../README.md), a QNX container
  rollout supervisor that watches a steering loop and contains a misbehaving candidate
  container with `SchedSet`, then stops it and journals the decision.

Raw logs of the runs behind this page: `results/logs/codelab-pass1.txt` (first run while
writing it) and `results/logs/codelab-pass2.txt` (a second run that followed this page from
a fresh shell) in the Ballast repository.
