#!/usr/bin/env python3
"""tests/ref/refmodel.py: the step C (L3b) reference model of the Ballast core, written from docs/SPEC.md (B2 text)
and the decisions in docs/SPEC_QUESTIONS.md ONLY (PROMPT 23 C4 reading rule; docs/REFMODEL.md lists what was read).

  refmodel.py EVENTS [--out FILE]     run every sequence of EVENTS (tests/ref/EVENTS.md) and print the trace

C-13: the recovery entry (§12.8 RV-1 ... RV-9, the RECOVER event of EVENTS.md) is modelled in Model.recover;
C-17: RV-10, a recovery in progress (Q-57 (b)), in Model.resume.

Python 3 standard library only. Every rule is cited by its SPEC id (T-nn, §x.y). Behaviour on the PENDING-DECISION
list of docs/REFMODEL_SCOPE.md is not modelled. Interpretations of SPEC text that the SPEC does not settle are marked
"READING:" and listed in docs/REFMODEL.md."""
import sys

NOW_MAX = 1 << 62                                                     # §2
OTHER_MAX_AGE_MS = 1000                                               # §3.3
STATE_NAMES = ("IDLE", "CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH", "COMMITTED", "REJECTED",
               "ROLLBACK", "ROLLED_BACK", "ATTENTION")
TERMINAL = ("COMMITTED", "REJECTED", "ROLLED_BACK", "ATTENTION")      # §3.1
FORWARD = ("IMPORT", "STAGE", "START", "PROMOTE")                     # §6 notation F
IMPORT_TO_WATCH = ("IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH")
PARKED, DRIVE = 1, 2                                                  # §3.1
BE_NONE, BE_PREV, BE_CAND = 0, 1, 2
READY, ALIVE, PRIO, ROUTE, FN, VMODE = 0, 1, 2, 3, 4, 5               # §3.1 signal ids
SIG_NAME = {READY: "candidate_ready", ALIVE: "candidate_alive", PRIO: "candidate_priority", ROUTE: "route_confirmed",
            FN: "fn", VMODE: "vehicle_mode"}
SIG_BY_NAME = {v: k for k, v in SIG_NAME.items() if k != VMODE}
KINDS = ("import", "stage", "start", "route_switch", "remove_previous", "contain", "route_restore", "stop_graceful",
         "stop_forced")                                               # §3.1, §7.3 class order
KIND_ORDER = {k: i for i, k in enumerate(KINDS)}
FWD_KINDS = ("import", "stage", "start", "route_switch", "remove_previous")
EV_TYPES = ("START", "CHECK", "CMP", "JD", "JF", "SMP", "MODE", "TICK", "CUNAV")   # types 1 ... 9 (T-67)
EV_KEYS = {"START": ("update", "from", "to", "running", "modes", "cpu", "cap", "recheck", "window_ms", "pre_s", "hold_s",
                     "rbw_s", "ev_s", "wev_s", "probe_ms", "ready_s"),
           "CHECK": ("target", "version", "digest", "mode", "seq", "ts"),
           "CMP": ("tx", "aid", "kind", "out", "backend", "running", "mode", "seq"),
           "JD": ("rec",), "JF": ("rec",), "SMP": ("sig", "fn", "ts", "a", "b", "c"), "MODE": ("mode", "seq", "ts"),
           "TICK": (), "CUNAV": ()}
# §7.4 rollback-cause priority (Q-25, Q-34)
PRIORITY = ("journal_failed", "journal_timeout", "action_timeout", "evidence_fail", "protected_evidence_unknown",
            "mode_left_allowed", "offcpu_protected_unknown", "readiness_timeout", "evidence_unavailable",
            "watch_evidence_unavailable", "mode_unavailable", "precondition_timeout")
PRIO_RANK = {r: i for i, r in enumerate(PRIORITY)}
RECHECK_START, RECHECK_PROMOTE = 1, 2                                 # §3.1
CFG_KEYS = ("txid", "init_now", "policy", "journal_timeout_ms", "check_timeout_ms", "import_timeout_ms",
            "stage_timeout_ms", "start_timeout_ms", "route_switch_timeout_ms", "remove_timeout_ms", "contain_timeout_ms",
            "route_restore_timeout_ms", "stop_grace_ms", "stop_forced_timeout_ms", "ready_max_age_ms", "ignored_note_cap",
            "act_cap", "mode_max_age_ms")
PROF_KEYS = ("cpu", "period_us", "deadline_us", "warn_us", "safety", "window_ms", "budget_samples", "max_misses",
             "has_warn_budget", "max_warnings", "max_age_ms", "unknown_reaction_ms", "allowed_cpu_mask")
TIMEOUT_KEY = {"import": "import_timeout_ms", "stage": "stage_timeout_ms", "start": "start_timeout_ms",
               "route_switch": "route_switch_timeout_ms", "remove_previous": "remove_timeout_ms",
               "contain": "contain_timeout_ms", "route_restore": "route_restore_timeout_ms",
               "stop_graceful": "stop_grace_ms", "stop_forced": "stop_forced_timeout_ms"}


# ------------------------------------------------------------------------------------------------ events (§4, §14.1)
def _int(v):
    return 0 if v == "-" else int(v)


REC_KEYS = ("tx", "last", "aid", "intents", "terminal", "recovery",   # §14.1 RECOVER line (§12.8 RV-1)
            "route_restore", "stop_graceful", "stop_forced")          # C-16: last DONE after the last DECISION rollback
RB_DONE_KEYS = ("route_restore", "stop_graceful", "stop_forced")
DONE_RESULTS = ("ok", "failed", "timeout"); DONE_CAUSES = ("-", "error", "mismatch", "timeout")   # §12.8 RV-8


def parse_recover(t, ev):
    """EV n now RECOVER tx=<txid|-> last= aid= intents=<kinds|-> terminal= recovery= (EVENTS.md)."""
    d = dict(kv.split("=", 1) for kv in t[4:])
    if sorted(d) != sorted(REC_KEYS):
        raise ValueError(f"RECOVER: keys {sorted(d)}")
    ev["type"] = "RECOVER"
    ev["tx"] = None if d["tx"] == "-" else int(d["tx"])               # tx=- : no transaction (has_tx = 0)
    ev["last"] = int(d["last"]); ev["aid"] = int(d["aid"])
    ev["intents"] = () if d["intents"] == "-" else tuple(d["intents"].split(","))
    for k in ev["intents"]:
        if k not in FWD_KINDS:
            raise ValueError(f"RECOVER: intent {k}")
    ev["terminal"] = int(d["terminal"]); ev["recovery"] = int(d["recovery"])
    for k in RB_DONE_KEYS:                                             # "-" or "<result>:<cause>" (§14.1, C-16)
        if d[k] == "-":
            ev[k] = None
        else:
            res, _, cause = d[k].partition(":")
            if res not in DONE_RESULTS or cause not in DONE_CAUSES:
                raise ValueError(f"RECOVER: {k}={d[k]} (RV-8)")
            ev[k] = (res, cause)
    return ev


def parse_ev(line):
    t = line.split()
    ev = {"now": int(t[2])}
    typ = t[3]
    if typ == "RECOVER":
        return parse_recover(t, ev)
    if typ.isdigit() or (typ.startswith("-") and typ[1:].isdigit()):
        typ = int(typ)
        if 1 <= typ <= 9:
            typ = EV_TYPES[typ - 1]
    ev["type"] = typ
    for kv in t[4:]:
        k, v = kv.split("=", 1)
        if k == "sig":
            ev[k] = SIG_BY_NAME[v] if v in SIG_BY_NAME else int(v)
        elif k == "kind":
            ev[k] = v if v in KIND_ORDER else int(v)
        else:
            ev[k] = _int(v)
    if isinstance(typ, str):
        for k in EV_KEYS[typ]:
            ev.setdefault(k, 0)
    return ev


def render_ev(n, ev):
    typ = ev["type"]
    if typ == "RECOVER":                                               # §14.1: tx=- and zeros without a transaction
        tx = ev["tx"] is not None
        ks = [k for k in FWD_KINDS if k in ev["intents"]] if tx else []   # §3.1 order
        return (f"EV {n} {ev['now']} RECOVER tx={ev['tx'] if tx else '-'} last={ev['last'] if tx else 0} "
                f"aid={ev['aid'] if tx else 0} intents={','.join(ks) or '-'} terminal={ev['terminal'] if tx else 0} "
                f"recovery={ev['recovery'] if tx else 0}" +
                "".join(f" {k}={':'.join(ev[k]) if tx and ev[k] else '-'}" for k in RB_DONE_KEYS))
    if not isinstance(typ, str):
        return f"EV {n} {ev['now']} {typ}"                               # T-67
    parts = [f"EV {n} {ev['now']} {typ}"]
    for k in EV_KEYS[typ]:
        v = ev[k]
        if k == "sig":
            v = SIG_NAME[v] if v in SIG_NAME and v != VMODE else v      # §3.1: sig=5 prints as 5
        elif k == "fn":
            v = v if ev["sig"] == FN else "-"
        parts.append(f"{k}={v}")
    return " ".join(parts)


# ------------------------------------------------------------------------------------------------ the model state
class Sig:
    """§3.5 evidence signal record."""
    __slots__ = ("subscribed", "t_sub", "has_fresh", "last_fresh", "value", "m1", "m2", "m3", "unk_obs", "unk_reason",
                 "stale_seen")

    def __init__(self):
        self.subscribed = False; self.t_sub = 0; self.has_fresh = False; self.last_fresh = 0; self.value = None
        self.m1 = self.m2 = self.m3 = 0; self.unk_obs = False; self.unk_reason = None; self.stale_seen = False

    def subscribe(self, now):                                          # §9.2: t_sub := now, all flags cleared
        self.__init__(); self.subscribed = True; self.t_sub = now

    def copy(self):
        c = Sig.__new__(Sig)
        for k in Sig.__slots__:
            setattr(c, k, getattr(self, k))
        return c


class Action:
    """§3.7 outstanding-action table entry."""
    __slots__ = ("aid", "kind", "deadline", "status", "resolution", "vals")

    def __init__(self, aid, kind, deadline):
        self.aid = aid; self.kind = kind; self.deadline = deadline
        self.status = "outstanding"; self.resolution = None; self.vals = None

    def copy(self):
        c = Action.__new__(Action)
        for k in Action.__slots__:
            setattr(c, k, getattr(self, k))
        return c


class Model:
    def __init__(self, cfg, profs):
        self.cfg = cfg; self.profs = profs; self.nfn = len(profs)
        self.txid = cfg["txid"]; self.policy_ro = cfg["policy"] == "readiness_only"
        self.state = "IDLE"; self.phase = None; self.check_sub = None
        self.step_no = 0; self.last_now = cfg["init_now"]
        self.next_aid = 1; self.next_rec = 1; self.durable_upto = 0
        self.journal_broken = False; self.failed_rec = 0
        self.m = None                                                  # the manifest (§3.3)
        self.t_check = 0
        self.fwd_kind = None; self.fwd_aid = 0; self.intent_rec = 0; self.done_rec = 0
        self.awaited_rec = 0; self.awaited_deadline = 0                # 0 = none
        self.actions = {}
        # signals: candidate 0..3, functions 4 + id
        self.sigs = [Sig() for _ in range(4 + self.nfn)]
        for i in range(self.nfn):
            self.sigs[4 + i].subscribe(cfg["init_now"])               # INIT: protected functions, t_sub = now (Q-3)
        self.mode_known = False; self.mode = 0; self.mode_seq = 0; self.mode_ts = 0
        self.hist = {"import": False, "stage": False, "start": False, "route_switch": False}   # §3.9
        self.rb = None                                                 # §3.8: dict item -> [status, aid, cause]
        self.hold_since = None; self.promote_hold_since = None
        self.pre_hold_active = False; self.pre_hold_since = 0
        self.last_hold = None; self.t_watch = 0; self.cpass_since = None
        self.offcpu_noted = 0; self.offcpu_mask = 0; self.seq_pre = 0
        self.cunav = False
        self.terminal_rec = 0; self.terminal_time = 0; self.reported = False; self.report_blocked_noted = False
        self.remove_aid = 0; self.remove_intent_rec = 0; self.remove_issued = False
        self.ignored_events = 0; self.ignored_notes = 0; self.ignored_suppressed = 0
        self.world = None
        self.pending = ()                                              # PENDING readings exercised on this branch
        self.o_j = []; self.o_eff = []; self.o_ign = None; self.o_rep = []; self.o_trans = []

    def clone(self):
        c = Model.__new__(Model)
        c.__dict__.update(self.__dict__)
        c.sigs = [s.copy() for s in self.sigs]
        c.actions = {k: a.copy() for k, a in self.actions.items()}
        c.hist = dict(self.hist)
        c.rb = {k: list(v) for k, v in self.rb.items()} if self.rb is not None else None
        c.o_j = []; c.o_eff = []; c.o_ign = None; c.o_rep = []; c.o_trans = []
        return c

    # ----------------------------------------------------------------------------------------------- output (§5, §7.3)
    def j(self, typ, name, fields):
        rec = self.next_rec; self.next_rec += 1
        self.o_j.append((rec, typ, name, fields))
        return rec

    def pend(self, tag):                                               # docs/REFMODEL_SCOPE.md PENDING list
        if tag not in self.pending:
            self.pending += (tag,)

    def note(self, name, ref):
        return self.j("NOTE", name, f"ref={ref}")

    def ignore(self, name, ref):                                       # §12.4
        self.ignored_events += 1
        if self.ignored_notes < self.cfg["ignored_note_cap"]:
            self.ignored_notes += 1
            self.o_ign = (name, ref)
        else:
            self.ignored_suppressed += 1

    def eff(self, kind, aid, deadline, arg=0):
        self.o_eff.append((kind, aid, deadline, arg))

    def goto(self, to):
        self.o_trans.append((self.state, to)); self.state = to

    def init_line(self):
        s = f"EV 0 {self.cfg['init_now']} INIT tx={self.txid} nfn={self.nfn}"
        return s + (" policy=readiness_only" if self.policy_ro else "")       # T-80

    # ----------------------------------------------------------------------------------------------- the step (§7.1)
    def step(self, ev):
        self.step_no += 1
        n = self.step_no; now = ev["now"]
        self.o_j = []; self.o_eff = []; self.o_ign = None; self.o_rep = []; self.o_trans = []
        if ev["type"] == "RECOVER":                                    # §12.8: the recovery entry
            self.recover(ev, now)
        elif now > NOW_MAX:                                            # T-59
            self.ignore("now_out_of_range", 0)
        elif now < self.last_now:
            self.ignore("out_of_order_time", 0)
        else:
            self.last_now = now
            self.precheck(now)                                         # T-29
            self.dispatch(ev, now)
            self.precheck(now)
        lines = [render_ev(n, ev)]
        lines += [f"ST {n} {a} {b}" for a, b in self.o_trans]
        i = 0
        for rec, typ, name, fields in self.o_j:
            lines.append(f"AC {n} {i} J rec={rec} tx={self.txid} type={typ} name={name}" + (f" {fields}" if fields else ""))
            i += 1
        for kind, aid, dl, arg in sorted(self.o_eff, key=lambda e: KIND_ORDER[e[0]]):
            lines.append(f"AC {n} {i} EFF kind={kind} tx={self.txid} aid={aid} deadline={dl} arg={arg}"); i += 1
        if self.o_ign:
            rec = self.next_rec; self.next_rec += 1
            lines.append(f"AC {n} {i} J rec={rec} tx={self.txid} type=NOTE name={self.o_ign[0]} ref={self.o_ign[1]}"); i += 1
        for what, rec in self.o_rep:
            lines.append(f"AC {n} {i} REPORT tx={self.txid} what={what} rec={rec}"); i += 1
        if self.world is not None and self.state in ("ROLLED_BACK", "ATTENTION"):
            v, r, _ = self.bi11(self.world)
            lines.append(f"B11 {n} {v}" + (f" {r}" if r else ""))
        return lines

    def dispatch(self, ev, now):
        t = ev["type"]
        if t == "START":
            if self.state != "IDLE":
                self.ignore("busy", 0)                                 # T-63
            else:
                self.start_cmd(ev, now)
        elif t == "CHECK":
            if self.state == "CHECK" and self.check_sub == "await":
                self.check_results(ev, now)
            else:
                self.ignore("unexpected_event", 0)                     # T-63 READING: CHECK outside awaiting
        elif t == "CMP":
            self.completion(ev, now)
        elif t == "JD":
            self.jd(ev["rec"], now)
        elif t == "JF":
            self.jf(ev["rec"], now)
        elif t == "SMP":
            self.sample(ev, now)
        elif t == "MODE":
            self.mode_sample(ev, now)
        elif t == "TICK":
            self.tick(now)
        elif t == "CUNAV":
            if self.state in TERMINAL:                                 # T-63 name map, the terminal case first (Q-54)
                self.ignore("unexpected_event", 0)                     # T-63
            elif self.cunav:
                self.ignore("duplicate_event", 0)                      # T-63
            else:
                self.note("containment_unavailable", 0); self.cunav = True   # T-64
        else:
            self.ignore("unexpected_event", 0)                         # T-67

    # ----------------------------------------------------------------------------------------------- manifest (§3.3)
    def restricted(self):
        return self.m is not None and self.m["modes"] != 6

    def manifest_valid(self, m):
        c = self.cfg
        for k in ("pre_s", "ev_s", "wev_s", "ready_s"):
            if not 1 <= m[k] <= 1000000:
                return False
        for k in ("hold_s", "rbw_s"):
            if not 0 <= m[k] <= 1000000:
                return False
        for k in ("window_ms", "probe_ms"):
            if not 1 <= m[k] <= 1000000000:
                return False
        for k in ("update", "from", "to", "running", "cpu", "modes", "cap", "recheck"):
            if not 0 <= m[k] <= 0xFFFFFFFF:
                return False
        if m["modes"] == 0 or m["modes"] & ~6:
            return False
        if m["recheck"] & ~3:
            return False
        if not 1 <= m["cap"] <= 255:
            return False
        for p in self.profs:
            if m["cpu"] >= 32 or not (p["allowed_cpu_mask"] >> m["cpu"]) & 1:
                return False
            if m["window_ms"] != p["window_ms"]:
                return False
            if not p["max_age_ms"] < m["ev_s"] * 1000:
                return False
        if not (OTHER_MAX_AGE_MS < m["wev_s"] * 1000 and OTHER_MAX_AGE_MS < m["ev_s"] * 1000):
            return False
        if not c["ready_max_age_ms"] < m["ready_s"] * 1000:
            return False
        if m["modes"] != 6 and not (c["mode_max_age_ms"] < m["ev_s"] * 1000 and c["mode_max_age_ms"] < m["wev_s"] * 1000):
            return False                                               # T-76
        return True

    def start_cmd(self, ev, now):
        m = {k: ev[k] for k in EV_KEYS["START"]}
        if not self.manifest_valid(m):
            self.note("invalid_manifest", 0)                           # T-02 / T-76
            return
        self.m = m                                                     # T-01
        self.j("DECISION", "update_request", f"update={m['update']} from={m['from']} to={m['to']}")
        self.goto("CHECK"); self.check_sub = "await"; self.t_check = now

    # ----------------------------------------------------------------------------------------------- mode (§3.6, §9.3)
    def apply_mode(self, mode, seq, ts):
        """returns True if the sample was newer and applied."""
        if mode not in (PARKED, DRIVE):
            return False
        if self.mode_known and seq <= self.mode_seq:
            return False
        self.mode_known = True; self.mode = mode; self.mode_seq = seq; self.mode_ts = ts
        return True

    def mode_stale(self, now):
        return self.restricted() and self.mode_known and now - self.mode_ts >= self.cfg["mode_max_age_ms"] * 1000

    def mode_allowed(self):
        return self.mode_known and (self.m["modes"] >> self.mode) & 1 == 1

    def U(self, now):
        return self.mode_allowed() and not self.mode_stale(now)

    def hold_reason(self, now):
        return "mode_not_allowed" if not self.mode_allowed() else "mode_unavailable"   # §3.6

    def mode_sample(self, ev, now):
        if self.state == "ROLLBACK" or self.state in TERMINAL:
            self.ignored_events += 1                                   # §9.3, §12.4: counted, no NOTE
            return
        if ev["ts"] > now:
            self.ignore("future_timestamp", ev["seq"])
        elif ev["mode"] not in (PARKED, DRIVE):
            self.ignore("invalid_sample", ev["seq"])
        elif self.mode_known and ev["seq"] <= self.mode_seq:
            self.ignore("mode_stale", ev["seq"])
        else:
            self.apply_mode(ev["mode"], ev["seq"], ev["ts"])

    # ----------------------------------------------------------------------------------------------- CHECK (T-03 ... T-08)
    def check_results(self, ev, now):
        # §3.6 (Q-51): the CHECK event's mode is a mode sample under §9.3's rules, without an ignored-event NOTE: an
        # invalid, not newer or future-dated mode is not applied and the check is decided on the current mode.
        if ev["ts"] <= now:
            self.apply_mode(ev["mode"], ev["seq"], ev["ts"])
        for key, reason in (("target", "target_mismatch"), ("version", "running_version_mismatch"),
                            ("digest", "digest_mismatch")):
            if ev[key] != 1:
                self.reject(reason)                                    # T-04
                return
        if self.U(now):
            self.check_passed()                                        # T-03
        else:
            self.j("HOLD", "precondition", f"what=- fn=- reason={self.hold_reason(now)}")   # T-05
            self.check_sub = "hold"; self.pre_hold_active = True; self.pre_hold_since = now

    def check_passed(self):
        self.j("DECISION", "check_passed", f"mode={self.mode} seq={self.mode_seq}")
        self.pre_hold_active = False
        self.goto("IMPORT"); self.check_sub = None
        self.intent("import")

    def reject(self, reason):
        self.terminal_rec = self.j("DECISION", "reject",
                                   f"reason={reason} ignored={self.ignored_events} suppressed={self.ignored_suppressed}")
        self.terminal_time = self.last_now
        self.goto("REJECTED"); self.check_sub = None

    # ----------------------------------------------------------------------------------------------- forward (§12.2)
    def intent(self, kind):
        aid = self.next_aid; self.next_aid += 1
        rec = self.j("INTENT", kind, f"aid={aid}")
        self.fwd_kind = kind; self.fwd_aid = aid; self.intent_rec = rec; self.phase = "INTENT_WAIT"
        self.await_rec(rec)
        return rec

    def await_rec(self, rec):
        self.awaited_rec = rec; self.awaited_deadline = self.last_now + self.cfg["journal_timeout_ms"] * 1000

    def emit_forward(self, now):                                       # T-10 / T-12
        kind = self.fwd_kind; aid = self.fwd_aid
        a = Action(aid, kind, now + self.cfg[TIMEOUT_KEY[kind]] * 1000)
        self.actions[aid] = a
        self.hist[kind] = True
        arg = 0
        if kind == "route_switch":
            self.seq_pre = self.mode_seq; arg = self.seq_pre
            self.sigs[ROUTE].subscribe(now)                            # §9.2, Q-17
        self.eff(kind, aid, a.deadline, arg)
        self.phase = "EFFECT_WAIT"

    def stage_bit(self):
        return RECHECK_START if self.state == "START" else RECHECK_PROMOTE

    # ----------------------------------------------------------------------------------------------- journal (§12.5)
    def jd(self, rec, now):
        if rec > self.next_rec - 1:
            self.ignore("unknown_record", rec); return
        if rec <= self.durable_upto:
            self.ignore("duplicate_durable", rec); return
        if self.journal_broken and rec >= self.failed_rec:
            self.ignore("conflicting_journal", rec); return
        self.durable_upto = rec
        if self.awaited_rec and self.awaited_rec <= rec:
            self.awaited_rec = 0; self.awaited_deadline = 0
        s = self.state
        if s in FORWARD and self.phase == "INTENT_WAIT" and rec >= self.intent_rec:
            if s in ("START", "PROMOTE") and self.m["recheck"] & self.stage_bit() and not self.U(now):
                self.j("HOLD", "precondition_changed", f"what=- fn=- reason={self.hold_reason(now)}")   # T-11
                self.phase = "PRE_HOLD"; self.pre_hold_active = True; self.pre_hold_since = now
            else:
                self.emit_forward(now)                                 # T-10
        elif s in FORWARD and self.phase == "DONE_WAIT" and rec >= self.done_rec:
            if s == "IMPORT":                                          # T-15
                self.goto("STAGE"); self.intent("stage")
            elif s == "STAGE":                                         # T-16
                self.goto("START"); self.intent("start")
                self.sigs[ALIVE].subscribe(now)
            elif s == "START":                                         # T-17: the candidate evidence epoch (Q-42)
                self.goto("VALIDATE"); self.phase = None
                for sg in (READY, ALIVE, PRIO, ROUTE):
                    self.sigs[sg].subscribe(now)
                self.hold_since = None; self.last_hold = None; self.pre_hold_active = False
            elif s == "PROMOTE":                                       # T-35
                self.o_rep.append(("promotion_successful", self.done_rec))
                self.goto("WATCH"); self.phase = None
                self.t_watch = now; self.cpass_since = None
        elif s == "COMMITTED":
            if not self.remove_issued and rec >= self.remove_intent_rec:   # T-47
                a = Action(self.remove_aid, "remove_previous", now + self.cfg["remove_timeout_ms"] * 1000)
                self.actions[a.aid] = a; self.remove_issued = True
                self.eff("remove_previous", a.aid, a.deadline)
        if s in TERMINAL:
            self.report_check()                                        # T-57

    def report_check(self):
        if self.state in TERMINAL and not self.reported and not self.journal_broken and self.durable_upto >= self.terminal_rec:
            what = {"REJECTED": "rejected", "ROLLED_BACK": "rolled_back", "ATTENTION": "attention",
                    "COMMITTED": "committed"}[self.state]
            self.o_rep.append((what, self.terminal_rec)); self.reported = True

    def jf(self, rec, now):
        if rec > self.next_rec - 1:
            self.ignore("unknown_record", rec); return
        if rec <= self.durable_upto:
            self.ignore("conflicting_journal", rec); return
        if self.journal_broken:
            self.ignore("duplicate_event", rec); return
        if self.state == "IDLE":
            self.ignore("unknown_record", rec); return                 # §12.5 "(in IDLE: unknown_record)"
        self.journal_broken = True; self.failed_rec = rec
        if self.state == "CHECK":
            self.reject("journal_failed")                              # T-09
        elif self.state in IMPORT_TO_WATCH:
            self.rollback("journal_failed", m1=rec)                    # T-20
        else:
            self.note("journal_failed", rec)                           # T-65

    # ----------------------------------------------------------------------------------------------- evidence (§9, §10)
    def max_age_us(self, idx):
        if idx >= 4:
            return self.profs[idx - 4]["max_age_ms"] * 1000
        if idx == READY:
            return self.cfg["ready_max_age_ms"] * 1000
        return OTHER_MAX_AGE_MS * 1000

    def status(self, key, now):
        """§9.1 -> (value, reason). key = signal index (0..3, 4+fn) or VMODE_KEY."""
        if key == VMODE_KEY:
            if self.mode_known and not self.mode_stale(now):
                return "PASS", None
            return "UNKNOWN", "mode_unavailable"                       # §10 vehicle_mode member
        s = self.sigs[key]; ma = self.max_age_us(key)
        if s.unk_obs:
            return "UNKNOWN", s.unk_reason
        if s.has_fresh and now - s.last_fresh < ma:
            return s.value, None
        if s.has_fresh:
            return "UNKNOWN", "stale_sample" if s.stale_seen else "missing_heartbeat"
        if now - s.t_sub < ma:
            return "UNKNOWN", "awaiting_first_sample"
        return "UNKNOWN", "stale_sample" if s.stale_seen else "never_published"

    def el(self, key, now):
        if key == VMODE_KEY:
            return now - self.mode_ts
        s = self.sigs[key]
        return now - (s.last_fresh if s.has_fresh else s.t_sub)

    def colocated(self, f):
        return self.profs[f]["cpu"] == self.m["cpu"]

    def pset(self):
        """§10: P (VALIDATE/PROMOTE) or P_R, canonical order; VMODE_KEY last for a restricted manifest."""
        ks = [READY, ALIVE, ROUTE] if self.policy_ro else [READY, ALIVE, PRIO, ROUTE] + [4 + f for f in range(self.nfn)]
        return ks + ([VMODE_KEY] if self.restricted() else [])

    def cset(self):
        ks = [READY, ALIVE, ROUTE] if self.policy_ro else \
            [READY, ALIVE, PRIO, ROUTE] + [4 + f for f in range(self.nfn) if self.colocated(f)]
        return ks + ([VMODE_KEY] if self.restricted() else [])

    def all_pass(self, keys, now):
        return all(self.status(k, now)[0] == "PASS" for k in keys)

    def precheck(self, now):                                           # T-29 (with T-71, T-72)
        if self.state == "VALIDATE" and not self.all_pass(self.pset(), now):
            self.hold_since = None
        elif self.state == "WATCH" and not self.all_pass(self.cset(), now):
            self.cpass_since = None

    def expected_backend(self):                                        # §9.3 route_confirmed (Q-17)
        if self.state == "VALIDATE":
            return BE_PREV
        if self.state == "PROMOTE":
            return {"INTENT_WAIT": BE_PREV, "PRE_HOLD": BE_PREV, "EFFECT_WAIT": None, "DONE_WAIT": BE_CAND}[self.phase]
        if self.state == "WATCH":
            return BE_CAND
        return BE_PREV                                                 # not reached: route is subscribed only from VALIDATE

    def sample(self, ev, now):                                         # §9.3
        if self.state == "ROLLBACK" or self.state in TERMINAL:
            self.ignored_events += 1
            return
        sig = ev["sig"]; fn = ev["fn"]; a, b, c = ev["a"], ev["b"], ev["c"]
        ref = 4 + fn if sig == FN else sig
        if ev["ts"] > now:
            self.ignore("future_timestamp", ref); return
        if not self.well_formed(sig, fn, a, b, c):
            self.ignore("invalid_sample", ref); return
        idx = 4 + fn if sig == FN else sig
        s = self.sigs[idx]
        if not s.subscribed:
            self.ignore("not_subscribed", ref); return
        ts = ev["ts"]
        if (s.has_fresh and ts <= s.last_fresh) or (not s.has_fresh and ts < s.t_sub):
            s.stale_seen = True                                        # T-81 for the epoch's candidate signals
            self.ignore("stale_sample", ref); return
        value, reason, m = self.sample_value(sig, fn, a, b, c)
        if value in ("PASS", "FAIL"):
            if now - ts >= self.max_age_us(idx):
                s.stale_seen = True
                self.ignore("stale_sample", ref); return
            s.has_fresh = True; s.last_fresh = ts; s.value = value; s.m1, s.m2, s.m3 = m
            s.unk_obs = False; s.unk_reason = None; s.stale_seen = False
        else:
            s.unk_obs = True; s.unk_reason = reason

    def well_formed(self, sig, fn, a, b, c):
        if sig in (READY, ALIVE):
            return a in (1, 2, 3)
        if sig in (PRIO, ROUTE):
            return a in (1, 3)
        if sig == FN:
            if not 0 <= fn < self.nfn:
                return False
            p = self.profs[fn]
            return a <= p["budget_samples"] and b <= a and c <= a
        return False                                                   # unknown signal, including 5 (§3.1)

    def sample_value(self, sig, fn, a, b, c):
        if sig == READY:
            return {1: ("PASS", None, (0, 0, 0)), 2: ("UNKNOWN", "not_ready", None),
                    3: ("UNKNOWN", "probe_timeout", None)}[a]
        if sig == ALIVE:
            return {1: ("PASS", None, (0, 0, 0)), 2: ("FAIL", None, (2, 0, 0)), 3: ("UNKNOWN", "unavailable", None)}[a]
        if sig == PRIO:
            if a == 3:
                return "UNKNOWN", "unavailable", None
            cap = self.m["cap"]
            return ("FAIL", None, (b, cap, 0)) if b > cap else ("PASS", None, (0, 0, 0))
        if sig == ROUTE:
            exp = self.expected_backend()
            if a == 3:
                return "UNKNOWN", "unavailable", None                 # §9.3 Q-53: also in EFFECT_WAIT (value before phase)
            if exp is None:
                return "UNKNOWN", "route_in_transition", None
            return ("PASS", None, (0, 0, 0)) if b == exp else ("FAIL", None, (b, exp, 0))
        p = self.profs[fn]
        if b > p["max_misses"] or (p["has_warn_budget"] and c > p["max_warnings"]):
            return "FAIL", None, (b, c, a)                             # Q-5
        if a < p["budget_samples"]:
            return "UNKNOWN", "incomplete", None
        return "PASS", None, (b, c, a)

    # ----------------------------------------------------------------------------------------------- completions (§12.3)
    @staticmethod
    def out_defined(kind, out, running):                               # §5.3
        if kind == "contain":
            return out in (1, 2, 3, 4)
        if out not in (1, 2):
            return False
        if kind in ("start", "stop_graceful", "stop_forced") and out == 1:
            return running in (0, 1)
        return True

    def completion(self, ev, now):
        aid = ev["aid"]; kind = ev["kind"]
        vals = (ev["out"], ev["backend"], ev["running"], ev["mode"], ev["seq"])
        a = self.actions.get(aid)
        if ev["tx"] != self.txid:
            self.ignore("unknown_completion", aid); return             # row 1
        if a is None or a.kind != kind:
            self.ignore("unknown_completion", aid); return             # row 2
        if not self.out_defined(kind, ev["out"], ev["running"]):
            self.ignore("invalid_completion", aid); return             # row 3
        if self.state in TERMINAL and not (kind == "remove_previous" and a.status == "outstanding"):
            self.ignore("late_completion", aid); return                # row 4
        if a.status == "abandoned":
            self.ignore("obsolete_completion", aid); return            # row 5
        if a.status == "resolved" and a.resolution == "timeout":
            self.ignore("obsolete_completion", aid); return            # row 6
        if a.status == "resolved":
            self.ignore("duplicate_completion" if a.vals == vals else "conflicting_completion", aid); return   # rows 7, 8
        a.status = "resolved"; a.resolution = "completion"; a.vals = vals                                      # row 9
        out, backend, running, mode, seq = vals
        if kind in ("import", "stage", "start"):
            if kind == "start" and out == 1 and running == 0:
                self.fwd_failed(kind, aid, "candidate_crash", "candidate_crash")          # T-18 (F-03)
            elif out == 1:
                self.fwd_ok(kind, aid)                                                    # T-14
            else:
                self.fwd_failed(kind, aid, "error", kind + "_failed")                     # T-18
        elif kind == "route_switch":
            if out == 1 and backend == BE_CAND:
                changed = seq != self.seq_pre
                allowed = mode in (PARKED, DRIVE) and (self.m["modes"] >> mode) & 1 == 1
                self.apply_mode(mode, seq, now)                                           # §3.6 re-read, mode_ts := now
                if changed and not allowed:                                               # T-36
                    self.j("DONE", "route_switch", f"aid={aid} result=ok cause=-")
                    self.rollback("mode_changed_at_switch", m1=mode, m2=seq)
                else:                                                                     # T-34
                    self.done_rec = self.j("DONE", "route_switch", f"aid={aid} result=ok cause=-")
                    self.await_rec(self.done_rec); self.phase = "DONE_WAIT"
            else:                                                                         # T-37
                cause = "mismatch" if out == 1 else "error"
                self.j("DONE", "route_switch", f"aid={aid} result=failed cause={cause}")
                self.j("HOLD", "route_switch_failed", f"what=- fn=- reason={cause}")
                self.rollback("route_switch_failed", what="route_switch", m1=aid)
        elif kind == "remove_previous":                                                   # T-48
            if out == 1:
                self.j("DONE", kind, f"aid={aid} result=ok cause=-")
            else:
                self.j("DONE", kind, f"aid={aid} result=failed cause=error")
                self.note("remove_previous_failed", aid)
        else:
            self.rollback_completion(a, vals)
            self.terminal_check(now)

    def fwd_ok(self, kind, aid):
        self.done_rec = self.j("DONE", kind, f"aid={aid} result=ok cause=-")
        self.await_rec(self.done_rec); self.phase = "DONE_WAIT"

    def fwd_failed(self, kind, aid, cause, reason):
        self.j("DONE", kind, f"aid={aid} result=failed cause={cause}")
        self.rollback(reason, what=kind, m1=aid)

    # ----------------------------------------------------------------------------------------------- rollback (§8)
    def rollback(self, reason, what="-", fn=None, m1=0, m2=0, m3=0):  # T-49
        now = self.last_now
        for a in self.actions.values():
            if a.kind in FWD_KINDS and a.status == "outstanding":
                a.status = "abandoned"
        self.awaited_rec = 0; self.awaited_deadline = 0
        started = self.hist["start"]
        contain = ("unavailable" if self.cunav else "pending") if started else "not_needed"
        route = "pending" if self.hist["route_switch"] else "not_needed"
        stop = "pending" if started else "not_needed"
        self.j("DECISION", "rollback", f"reason={reason} what={what} fn={'-' if fn is None else fn} m1={m1} m2={m2} "
                                       f"m3={m3} contain={contain} route={route} stop={stop}")
        self.rb = {"contain": [contain, 0, None], "route": [route, 0, None], "stop": [stop, 0, None]}
        self.goto("ROLLBACK"); self.phase = None
        for item, kind in (("contain", "contain"), ("route", "route_restore"), ("stop", "stop_graceful")):
            if self.rb[item][0] == "pending":
                aid = self.next_aid; self.next_aid += 1
                a = Action(aid, kind, now + self.cfg[TIMEOUT_KEY[kind]] * 1000)
                self.actions[aid] = a; self.rb[item][1] = aid
                self.eff(kind, aid, a.deadline)
        self.terminal_check(now)

    def rollback_completion(self, a, vals):
        out, backend, running, mode, seq = vals
        k = a.kind
        if k == "contain":                                             # T-50, §8.2
            st, res, cause = {1: ("done", "ok", "-"), 3: ("unavailable", "unavailable", "-"),
                              2: ("failed", "failed", "error"), 4: ("failed", "failed", "mismatch")}[out]
            self.j("DONE", k, f"aid={a.aid} result={res} cause={cause}")
            self.rb["contain"] = [st, a.aid, cause]
        elif k == "route_restore":                                     # T-51
            if out == 1 and backend == BE_PREV:
                self.j("DONE", k, f"aid={a.aid} result=ok cause=-"); self.rb["route"] = ["restored", a.aid, None]
            else:
                cause = "mismatch" if out == 1 else "error"
                self.j("DONE", k, f"aid={a.aid} result=failed cause={cause}"); self.rb["route"] = ["failed", a.aid, cause]
        elif k == "stop_graceful":
            if out == 1 and running == 0:                              # T-52
                self.j("DONE", k, f"aid={a.aid} result=ok cause=-"); self.rb["stop"] = ["graceful_done", a.aid, None]
            else:                                                      # T-53
                cause = "mismatch" if out == 1 else "error"
                self.j("DONE", k, f"aid={a.aid} result=failed cause={cause}")
                self.forced_stop()
        elif k == "stop_forced":                                       # T-54
            if out == 1 and running == 0:
                self.j("DONE", k, f"aid={a.aid} result=ok cause=-"); self.rb["stop"] = ["done", a.aid, None]
            else:
                cause = "mismatch" if out == 1 else "error"
                self.j("DONE", k, f"aid={a.aid} result=failed cause={cause}"); self.rb["stop"] = ["failed", a.aid, cause]

    def forced_stop(self):
        aid = self.next_aid; self.next_aid += 1
        a = Action(aid, "stop_forced", self.last_now + self.cfg["stop_forced_timeout_ms"] * 1000)
        self.actions[aid] = a
        self.eff("stop_forced", aid, a.deadline)
        self.rb["stop"] = ["forced_pending", aid, None]

    def rollback_timeout(self, a):
        k = a.kind
        a.status = "resolved"; a.resolution = "timeout"
        self.j("DONE", k, f"aid={a.aid} result=timeout cause=timeout")
        if k == "contain":
            self.rb["contain"] = ["timeout", a.aid, "timeout"]
        elif k == "route_restore":
            self.rb["route"] = ["timeout", a.aid, "timeout"]
        elif k == "stop_graceful":
            self.forced_stop()                                         # T-53
        else:
            self.rb["stop"] = ["timeout", a.aid, "timeout"]

    def terminal_check(self, now):                                     # T-55 / T-56, §8.3
        if self.state != "ROLLBACK":
            return
        c, r, s = self.rb["contain"][0], self.rb["route"][0], self.rb["stop"][0]
        if c == "pending" or r == "pending" or s in ("pending", "forced_pending"):
            return
        if c in ("unavailable", "failed", "timeout"):
            self.note("containment_not_effective", 0)
        ok = r in ("restored", "not_needed") and s in ("graceful_done", "done", "not_needed")
        sf = []
        if r in ("failed", "timeout"):
            sf.append("route_not_restored:" + (self.rb["route"][2] if r == "failed" else "timeout"))
        if s in ("failed", "timeout"):
            sf.append("candidate_not_stopped:" + (self.rb["stop"][2] if s == "failed" else "timeout"))
        left = ",".join(x for x, f in (("image", self.hist["import"]), ("container", self.hist["stage"])) if f) or "-"
        outcome = "ROLLED_BACK" if ok else "ATTENTION"
        self.terminal_rec = self.j("DECISION", "terminal",
                                   f"outcome={outcome} contain={c} route={r} stop={s} shortfall={','.join(sf) or '-'} "
                                   f"left={left} ignored={self.ignored_events} suppressed={self.ignored_suppressed}")
        self.terminal_time = now
        self.goto(outcome)

    # ----------------------------------------------------------------------------------------------- recovery (§12.8)
    def recover(self, r, now):
        # RV-8: valid only on the core_init state (IDLE, no step taken), txid equal, now in range and not earlier;
        # the inputs of the comparison are always valid, so a violation is an input error here, not modelled output
        if self.step_no != 1 or self.state != "IDLE" or not 0 <= now <= NOW_MAX or now < self.last_now:
            raise ValueError("RECOVER: not the first step on a fresh state, or now out of range (RV-8)")
        if r["tx"] is not None and (r["tx"] != self.txid or r["last"] == 0):
            raise ValueError("RECOVER: txid differs or last=0 (RV-8)")
        self.last_now = now                                            # RV-2: the step is counted
        if r["tx"] is None or r["terminal"]:                          # RV-2 (a), (b): no action (C-16: (c) removed)
            return
        # RV-3: counters and history flags from the prefix; nothing assumed durable; containment not known unavailable
        self.next_rec = r["last"] + 1; self.next_aid = r["aid"] + 1; self.durable_upto = 0
        for k in ("import", "stage", "start", "route_switch"):
            self.hist[k] = k in r["intents"]                           # a remove_previous INTENT sets nothing
        self.cunav = False
        if r["recovery"]:                                              # RV-10: a recovery in progress (Q-57 (b))
            self.resume(r, now)
            return
        mask = sum(1 << i for i, k in enumerate(FWD_KINDS) if k in r["intents"])
        # RV-4: NOTE recovery ref=last, then the §8.1 entry from IDLE, reason recovery, what=- fn=- m1=mask m2=aid m3=0
        self.note("recovery", r["last"])
        self.rollback("recovery", "-", None, mask, r["aid"], 0)

    def resume(self, r, now):
        """§12.8 RV-10: re-issue the unfinished effects of the recovery in progress; no NOTE, no DECISION rollback.
        Items applicable by the INTENTs as in RV-4; contain always re-issued; route and stop from their DONE records."""
        started, switched = self.hist["start"], self.hist["route_switch"]
        self.awaited_rec = 0; self.awaited_deadline = 0
        self.rb = {"contain": ["not_needed", 0, None], "route": ["not_needed", 0, None], "stop": ["not_needed", 0, None]}
        self.goto("ROLLBACK"); self.phase = None

        def issue(item, kind):                                         # aids from max_aid + 1, deadlines from now
            aid = self.next_aid; self.next_aid += 1
            a = Action(aid, kind, now + self.cfg[TIMEOUT_KEY[kind]] * 1000)
            self.actions[aid] = a; self.rb[item] = ["pending", aid, None]
            self.eff(kind, aid, a.deadline)

        if started:
            issue("contain", "contain")                                # always (plan §7.3 (b))
        if switched:
            d = r["route_restore"]
            if d is None:
                issue("route", "route_restore")
            else:                                                      # §8.2: ok -> restored, failed, timeout
                res, cause = d
                self.rb["route"] = {"ok": ["restored", 0, None], "failed": ["failed", 0, cause],
                                    "timeout": ["timeout", 0, "timeout"]}[res]
        if started:
            f, g = r["stop_forced"], r["stop_graceful"]
            if f is not None:                                          # resolved by the forced stop
                res, cause = f
                self.rb["stop"] = {"ok": ["done", 0, None], "failed": ["failed", 0, cause],
                                   "timeout": ["timeout", 0, "timeout"]}[res]
            elif g is not None and g[0] == "ok":
                self.rb["stop"] = ["graceful_done", 0, None]
            elif g is not None:                                        # failed or timed out: resume the forced stop
                self.forced_stop()
            else:
                issue("stop", "stop_graceful")
        self.terminal_check(now)                                       # nothing pending: DECISION terminal only

    # ----------------------------------------------------------------------------------------------- TICK (§7.2)
    def tick(self, now):
        s = self.state
        # 1. awaited journal record deadline (T-20)
        if s in IMPORT_TO_WATCH and self.awaited_rec and now >= self.awaited_deadline:
            self.rollback("journal_timeout", m1=self.awaited_rec)
            self.tick_tail(now); return
        # 2. effect deadlines, ascending aid
        for aid in sorted(self.actions):
            a = self.actions[aid]
            if a.status != "outstanding" or now < a.deadline:
                continue
            if a.kind in ("import", "stage", "start") and s in ("IMPORT", "STAGE", "START"):
                a.status = "resolved"; a.resolution = "timeout"         # T-19
                self.j("DONE", a.kind, f"aid={aid} result=timeout cause=timeout")
                self.rollback("action_timeout", what=a.kind, m1=aid)
                self.tick_tail(now); return
            if a.kind == "route_switch" and s == "PROMOTE":            # T-38
                a.status = "resolved"; a.resolution = "timeout"
                self.j("DONE", a.kind, f"aid={aid} result=timeout cause=timeout")
                self.j("HOLD", "route_switch_failed", "what=- fn=- reason=timeout")
                self.rollback("action_timeout", what="route_switch", m1=aid)
                self.tick_tail(now); return
            if a.kind == "remove_previous" and s == "COMMITTED":       # T-48
                a.status = "resolved"; a.resolution = "timeout"
                self.j("DONE", a.kind, f"aid={aid} result=timeout cause=timeout")
                self.note("remove_previous_failed", aid)
                continue
            if s == "ROLLBACK" and a.kind in ("contain", "route_restore", "stop_graceful", "stop_forced"):
                self.rollback_timeout(a)                               # T-50, T-51, T-53, T-54
        # 3. state rules
        if s == "CHECK":
            self.tick_check(now)
        elif s == "START" and self.phase == "PRE_HOLD":
            self.tick_pre_hold(now, [])
        elif s == "VALIDATE":
            self.tick_validate(now)
        elif s == "PROMOTE":
            self.tick_promote(now)
        elif s == "WATCH":
            self.tick_watch(now)
        self.tick_tail(now)

    def tick_tail(self, now):
        self.terminal_check(now)                                       # 4.
        if self.state in TERMINAL and not self.reported and not self.report_blocked_noted \
                and now - self.terminal_time >= self.cfg["journal_timeout_ms"] * 1000:
            self.note("report_blocked", self.terminal_rec)             # T-58
            self.report_blocked_noted = True

    def tick_check(self, now):
        if self.check_sub == "await":
            if now - self.t_check >= self.cfg["check_timeout_ms"] * 1000:
                self.reject("check_timeout")                           # T-08
            return
        if now - self.pre_hold_since >= self.m["pre_s"] * 1000000:
            self.reject("precondition_timeout")                        # T-07
        elif self.U(now):
            self.check_passed()                                        # T-06

    def first(self, causes):
        return min(causes, key=lambda c: PRIO_RANK[c[0]]) if causes else None

    def validate_causes(self, now):
        """T-21 ... T-25, T-69 (each under the policy, T-77); list of (reason, kwargs)."""
        out = []
        P = self.pset(); m = self.m
        for k in P:
            if k != VMODE_KEY and self.status(k, now)[0] == "FAIL":    # T-21
                s = self.sigs[k]
                out.append(("evidence_fail", self.what_fn(k, m1=s.m1, m2=s.m2, m3=s.m3))); break
        if not self.policy_ro:
            for f in range(self.nfn):
                k = 4 + f; th = self.profs[f]["unknown_reaction_ms"] * 1000
                if self.colocated(f) and self.el(k, now) >= th:         # T-22
                    out.append(("protected_evidence_unknown", self.what_fn(k, m1=self.el(k, now), m2=th))); break
            for f in range(self.nfn):
                k = 4 + f; th = m["ev_s"] * 1000000
                if not self.colocated(f) and self.el(k, now) >= th:     # T-23
                    out.append(("offcpu_protected_unknown", self.what_fn(k, m1=self.el(k, now), m2=th))); break
        th = m["ready_s"] * 1000000
        if self.el(READY, now) >= th:                                  # T-24
            out.append(("readiness_timeout", self.what_fn(READY, m1=self.el(READY, now), m2=th)))
        th = m["ev_s"] * 1000000
        for k in ((ALIVE, ROUTE) if self.policy_ro else (ALIVE, PRIO, ROUTE)):
            if self.el(k, now) >= th:                                  # T-25
                out.append(("evidence_unavailable", self.what_fn(k, m1=self.el(k, now), m2=th))); break
        if self.restricted() and now - self.mode_ts >= th:             # T-69
            out.append(("mode_unavailable", self.what_fn(VMODE_KEY, m1=now - self.mode_ts, m2=th)))
        return out

    def what_fn(self, k, m1=0, m2=0, m3=0):
        if k == VMODE_KEY:
            return {"what": "vehicle_mode", "fn": None, "m1": m1, "m2": m2, "m3": m3}
        if k >= 4:
            return {"what": "fn", "fn": k - 4, "m1": m1, "m2": m2, "m3": m3}
        return {"what": SIG_NAME[k], "fn": None, "m1": m1, "m2": m2, "m3": m3}

    def precondition_cause(self, now):
        th = self.m["pre_s"] * 1000000
        return ("precondition_timeout", {"what": "-", "fn": None, "m1": now - self.pre_hold_since, "m2": th, "m3": 0})

    def tick_validate(self, now):
        causes = self.validate_causes(now)
        if self.pre_hold_active and now - self.pre_hold_since >= self.m["pre_s"] * 1000000:
            causes.append(self.precondition_cause(now))                # T-33
        c = self.first(causes)
        if c:
            self.rollback(c[0], **c[1]); return
        P = self.pset()
        allpass = self.all_pass(P, now)
        hs = self.hold_since if self.hold_since is not None else (now if allpass else None)
        hold_ok = allpass and hs is not None and now - hs >= self.m["hold_s"] * 1000000
        recheck = self.m["recheck"] & RECHECK_PROMOTE
        if self.pre_hold_active and self.U(now) and not hold_ok:       # T-32: T-30 not met with the would-be hold_since (Q-52)
            self.note("precondition_restored", 0); self.pre_hold_active = False
        unk = [(k, self.status(k, now)[1]) for k in P if self.status(k, now)[0] == "UNKNOWN"]
        if unk:                                                        # T-26 / T-71
            k, reason = unk[0]
            w = self.what_fn(k)
            key = (w["what"], w["fn"], reason)
            if key != self.last_hold:
                self.j("HOLD", "unknown", f"what={w['what']} fn={'-' if w['fn'] is None else w['fn']} reason={reason}")
                self.last_hold = key
        elif self.last_hold is not None:                               # T-27
            self.note("hold_cleared", 0); self.last_hold = None
        if allpass and self.hold_since is None:                        # T-28
            self.hold_since = now
        if allpass and now - self.hold_since >= self.m["hold_s"] * 1000000:
            if not recheck or self.U(now):                             # T-30
                if self.pre_hold_active:
                    self.note("precondition_restored", 0); self.pre_hold_active = False
                fw = " ".join(f"f{i}={self.sigs[4 + i].m1}/{self.sigs[4 + i].m2}/{self.sigs[4 + i].m3}"
                              for i in range(self.nfn))
                self.j("DECISION", "promote", f"hold_us={now - self.hold_since}" + (f" {fw}" if fw else ""))
                self.promote_hold_since = self.hold_since
                self.goto("PROMOTE")
                self.intent("route_switch")
            elif not self.pre_hold_active:                             # T-31
                self.j("HOLD", "precondition_changed", f"what=- fn=- reason={self.hold_reason(now)}")
                self.pre_hold_active = True; self.pre_hold_since = now

    def tick_pre_hold(self, now, causes):                              # T-13, then T-12 (START or PROMOTE PRE_HOLD)
        th = self.m["pre_s"] * 1000000
        if now - self.pre_hold_since >= th:
            causes = causes + [self.precondition_cause(now)]
        c = self.first(causes)
        if c:
            self.rollback(c[0], **c[1]); return
        if self.U(now):
            self.note("precondition_restored", 0); self.pre_hold_active = False
            self.emit_forward(now)

    def tick_promote(self, now):
        causes = self.validate_causes(now)                             # T-39
        if self.phase == "DONE_WAIT" and not self.mode_allowed():      # T-40
            causes.append(("mode_left_allowed", {"what": "-", "fn": None, "m1": self.mode, "m2": self.mode_seq, "m3": 0}))
        if self.phase == "PRE_HOLD":
            self.tick_pre_hold(now, causes); return
        c = self.first(causes)
        if c:
            self.rollback(c[0], **c[1])

    def tick_watch(self, now):
        C = self.cset(); m = self.m
        causes = []
        for k in C:
            if k != VMODE_KEY and self.status(k, now)[0] == "FAIL":    # T-41
                s = self.sigs[k]
                causes.append(("evidence_fail", self.what_fn(k, m1=s.m1, m2=s.m2, m3=s.m3))); break
        if not self.policy_ro:
            for f in range(self.nfn):
                k = 4 + f; th = self.profs[f]["unknown_reaction_ms"] * 1000
                if self.colocated(f) and self.el(k, now) >= th:         # T-42
                    causes.append(("protected_evidence_unknown", self.what_fn(k, m1=self.el(k, now), m2=th))); break
        if not self.mode_allowed():                                    # T-43
            causes.append(("mode_left_allowed", {"what": "-", "fn": None, "m1": self.mode, "m2": self.mode_seq, "m3": 0}))
        th = m["wev_s"] * 1000000
        for k in ((READY, ALIVE, ROUTE) if self.policy_ro else (READY, ALIVE, PRIO, ROUTE)):
            if self.el(k, now) >= th:                                  # T-44
                causes.append(("watch_evidence_unavailable", self.what_fn(k, m1=self.el(k, now), m2=th))); break
        if self.restricted() and now - self.mode_ts >= th:             # T-70
            causes.append(("mode_unavailable", self.what_fn(VMODE_KEY, m1=now - self.mode_ts, m2=th)))
        c = self.first(causes)
        if c:
            self.rollback(c[0], **c[1]); return
        if not self.policy_ro:                                         # T-45 (not under readiness_only, T-78)
            for f in range(self.nfn):
                if self.colocated(f):
                    continue
                bit = 1 << f
                if self.status(4 + f, now)[0] != "PASS":
                    if not self.offcpu_noted & bit:
                        self.note("offcpu_not_pass", f)
                        self.offcpu_noted |= bit; self.offcpu_mask |= bit
                else:
                    self.offcpu_noted &= ~bit
        allpass = self.all_pass(C, now)
        if allpass and self.cpass_since is None:
            self.cpass_since = now
        rbw = m["rbw_s"] * 1000000
        if allpass and self.cpass_since is not None and now - self.cpass_since >= rbw and now - self.t_watch >= rbw:
            self.terminal_rec = self.j("DECISION", "commit", f"pass_us={now - self.cpass_since} offcpu={self.offcpu_mask} "
                                       f"ignored={self.ignored_events} suppressed={self.ignored_suppressed}")   # T-46
            self.terminal_time = now
            self.goto("COMMITTED")
            aid = self.next_aid; self.next_aid += 1
            self.remove_aid = aid
            self.remove_intent_rec = self.j("INTENT", "remove_previous", f"aid={aid}")

    # ----------------------------------------------------------------------------------------------- BI-11 (§13, §8.3)
    def bi11(self, w):
        """-> (verdict, reason, cls); cls: None, 'A' (UNCONFIRMED only), 'B' (CONFIRMED contradicted),
        'C' (world leftover not reported), 'RB' (ROLLED_BACK world mismatch)."""
        if w is None:
            return "NOT_EVALUABLE", "NO_WORLD", None
        if self.state == "ROLLED_BACK":
            if w["prev"] == 1 and w["cand"] == 0 and w["running"] == 0:
                return "PASS", None, None
            return "FAIL", "ROLLED_BACK_WORLD_MISMATCH", "RB"
        if self.state != "ATTENTION":
            return "PASS", None, None
        items = ((self.rb["route"], w["prev"] != 1, ("restored",)), (self.rb["stop"], w["running"] == 1,
                                                                    ("graceful_done", "done")))
        for (st, _aid, cause), left, okv in items:                     # (1) soundness
            confirmed_ok = st in okv
            confirmed_left = st == "failed" and cause == "mismatch"
            if (confirmed_ok and left) or (confirmed_left and not left):
                return "FAIL", "ATTENTION_SHORTFALL_MISMATCH", "B"
        for (st, _aid, _c), left, _ in items:                          # (2) completeness
            if left and st == "not_needed":
                return "FAIL", "ATTENTION_SHORTFALL_MISMATCH", "C"
        for (st, _aid, cause), _l, _ in items:                         # (3) visibility
            if st == "timeout" or (st == "failed" and cause == "error"):
                return "PASS_WITH_UNKNOWN", "UNCONFIRMED_ITEM", "A"
        return "PASS", None, None


VMODE_KEY = -1


# ------------------------------------------------------------------------------------------------ the sequence runner
def parse_kv(toks, keys, what):
    d = {}
    for kv in toks:
        k, v = kv.split("=", 1)
        if k not in keys:
            raise ValueError(f"{what}: unknown key {k}")
        d[k] = v if k == "policy" else int(v)
    miss = [k for k in keys if k not in d]
    if miss:
        raise ValueError(f"{what}: missing {miss}")
    return d


def run(lines, write, on_seq_end=None, probe=None):
    """Run every sequence of an events file; write(line) receives the trace. probe (a dict), if given, holds the
    current sequence name and model under "name" and "model" while write() is called (the harness reads the PENDING
    tags of the branch at a differing line)."""
    cfg = None; profs = []; model = None; stack = []; name = None
    if probe is None:
        probe = {}
    for raw in lines:
        line = raw.rstrip("\n")
        if not line or line.startswith("#"):
            continue
        t = line.split()
        tag = t[0]
        if tag == "CFG":
            cfg = parse_kv(t[1:], CFG_KEYS, "CFG")
        elif tag == "PROFS":
            profs = []
        elif tag == "PROF":
            profs.append(parse_kv(t[1:], PROF_KEYS, "PROF"))
        elif tag == "SEQ":
            name = t[1]; model = Model(cfg, list(profs)); stack = []
            probe["name"] = name; probe["model"] = model
            write(line); write(model.init_line())
        elif tag == "WORLD":
            model.world = {k: int(v) for k, v in (kv.split("=") for kv in t[1:])}
        elif tag == "PUSH":
            stack.append(model.clone()); write("PUSH")
        elif tag == "POP":
            model = stack.pop(); probe["model"] = model; write("POP")
        elif tag == "END":
            write("END")
            if on_seq_end:
                on_seq_end(name, model)
        elif tag == "EV":
            for out in model.step(parse_ev(line)):
                write(out)
        else:
            raise ValueError(f"unknown line: {line}")


def main(argv):
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__); return 2
    out = sys.stdout
    if len(argv) == 3 and argv[1] == "--out":
        out = open(argv[2], "w")
    with open(argv[0]) as f:
        run(f, lambda s: out.write(s + "\n"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
