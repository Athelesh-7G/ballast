# Reference-model event sequences (`ref-events 1`)

The step C comparison (`docs/REFMODEL.md`) feeds the **same** text file to the C trace driver (`tests/ref/refdrv.c`,
real `core_step`) and to the Python reference model (`tests/ref/refmodel.py`). No event format for whole sequences
existed (the SPEC defines the trace, §14.1, and the simulator builds events in memory), so this minimal
one-item-per-line format is defined here. The event lines **are** the SPEC §14.1 `EV` lines, so a simulator trace's
`EV` lines can be replayed unchanged.

## Lines

| line | meaning |
|---|---|
| `# …` or empty | comment, ignored, not echoed |
| `CFG k=v …` | the `core_config` (SPEC §3.4, names as there) plus `txid` and `init_now`; replaces the previous CFG; keys: `txid init_now policy(full|readiness_only) journal_timeout_ms check_timeout_ms import_timeout_ms stage_timeout_ms start_timeout_ms route_switch_timeout_ms remove_timeout_ms contain_timeout_ms route_restore_timeout_ms stop_grace_ms stop_forced_timeout_ms ready_max_age_ms ignored_note_cap act_cap mode_max_age_ms` (all required) |
| `PROFS` | clears the profile list |
| `PROF k=v …` | appends one profile (SPEC §3.2; function id = position): `cpu period_us deadline_us warn_us safety window_ms budget_samples max_misses has_warn_budget max_warnings max_age_ms unknown_reaction_ms allowed_cpu_mask` (all required) |
| `SEQ <name>` | starts a sequence: `core_init` at `init_now` with the current CFG and profiles; echoed, then the `INIT` trace line |
| `EV <n> <now> <TYPE> k=v …` | one event, SPEC §14.1 format (`n` is ignored: the step number is counted by the implementation). `TYPE` is `START CHECK CMP JD JF SMP MODE TICK CUNAV` or a decimal type number (T-67). `sig`, `kind` take the SPEC names or a decimal number; `fn=-` means 0. Missing keys are 0 |
| `EV <n> <now> RECOVER tx=<txid|-> last=<rec> aid=<aid> intents=<kinds|-> terminal=<0|1> recovery=<0|1> route_restore=<-|res:cause> stop_graceful=<-|res:cause> stop_forced=<-|res:cause>` | **(C-13; C-17 the last three keys, Q-57 (b))** the recovery entry `core_recover` (SPEC §12.8, the §14.1 RECOVER line): the J-28 facts of the journal prefix (`tx=-`: no transaction; `intents` forward kind names, comma-separated, §3.1 order; the rollback-kind DONE after the last DECISION rollback as `-` or `result:cause` with the §14.1 result and cause names; all keys required). Only as the first event of a sequence; the `txid` of the CFG line must equal `tx`. Echoed in the §14.1 form |
| `WORLD prev=<0|1> cand=<0|1> closed=<0|1> running=<0|1>` | the observed world from the next event on (SPEC §3.11); not echoed; enables the `B11` lines below for the rest of the sequence |
| `PUSH` / `POP` | save / restore the complete state (core state, step counter, world); echoed; used by the explorer to share prefixes |
| `END` | ends the sequence; echoed |

## Output

For every `SEQ`: the `SEQ` line, `EV 0 <init_now> INIT …`, then for each event its `EV`, `ST` and `AC` lines exactly as
SPEC §14.1; `PUSH`, `POP` and `END` are echoed in place. When a `WORLD` was given in the sequence, every step whose
state after is ROLLED_BACK or ATTENTION is followed by `B11 <step> <PASS|FAIL|PASS_WITH_UNKNOWN|NOT_EVALUABLE>
[<reason>]` (the BI-11 result of SPEC §13 on that world; a reason only when not PASS).
