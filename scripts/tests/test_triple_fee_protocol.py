"""Abstract FEE protocol comparison. No physical format or device driver."""
from collections import defaultdict
from copy import deepcopy
from dataclasses import dataclass, field, replace
import unittest

KEYS = ("A", "B")
REJECTED = "rejected"
UNKNOWN_COMPLETE = "unknown-complete"
UNKNOWN_TORN = "unknown-torn"
FAULTS = (REJECTED, UNKNOWN_COMPLETE, UNKNOWN_TORN)


@dataclass(frozen=True)
class Record:
    key: str
    gen: int
    payload: str
    committed: bool = False
    valid: bool = True


@dataclass
class Zone:
    capacity: int = 8
    state: str = "blank"    # blank, staging, active, unknown, lost
    slot: int = -1          # logical replica identity, not physical location
    epoch: int = 0
    records: list = field(default_factory=list)


@dataclass(frozen=True)
class Action:
    kind: str
    zone: int
    record: Record = None
    slot: int = -1
    epoch: int = 0
    expected: tuple = ()
    scratch: int = -1
    mode: str = ""


def checked_records(zone):
    if zone.state not in ("active", "staging"):
        return []
    return [r for r in zone.records if r.valid and r.committed]


def latest_in(zone):
    out = {}
    for record in checked_records(zone):
        if record.key not in out or record.gen > out[record.key][0]:
            out[record.key] = (record.gen, record.payload)
        elif record.gen == out[record.key][0] and record.payload != out[record.key][1]:
            raise ValueError("conflicting payload within a latest generation")
    return out


def freeze(data):
    return tuple(sorted(data.items()))


def snapshot_copy(data, capacity=8, slot=0, epoch=1):
    return Zone(capacity, "active", slot, epoch,
                [Record(k, g, p, True) for k, (g, p) in sorted(data.items())])


@dataclass(frozen=True)
class BMount:
    current: dict = None
    historical: dict = None
    status: str = "unavailable"


def mount_b(media):
    active = [z for z in media if z.state == "active"]
    if not active:
        return BMount()
    epoch = max(z.epoch for z in active)
    newest_candidates = [z for z in active if z.epoch == epoch]
    # Physical traversal order never resolves a conflicting checkpoint identity.
    if len(newest_candidates) != 1:
        return BMount(status="ambiguous-checkpoint")
    try:
        observed = latest_in(newest_candidates[0])
    except ValueError:
        return BMount(status="ambiguous-record")
    if (any(z.state in ("unknown", "lost") for z in media)
            or any(r.committed and not r.valid for r in newest_candidates[0].records)):
        # An unreadable zone or corrupt committed record may hide the newest value.
        return BMount(historical=observed, status="historical-only")
    return BMount(current=observed, status="current")


def mount_c(media):
    # A published scratch copy shares the original logical slot.
    # One logical slot cannot vote twice for an identical record generation.
    evidence = defaultdict(set)
    for zone in media:
        if zone.state == "active" and 0 <= zone.slot < 3:
            for r in checked_records(zone):
                evidence[(zone.slot, r.key, r.gen)].add(r.payload)
    votes = defaultdict(set)
    for (slot, key, gen), payloads in evidence.items():
        if len(payloads) == 1:
            votes[(key, gen, next(iter(payloads)))].add(slot)
    out = {}
    for (key, gen, payload), slots in votes.items():
        if len(slots) >= 2:
            current = out.get(key)
            if current is None or gen > current[0]:
                out[key] = (gen, payload)
            elif gen == current[0] and payload != current[1]:
                raise AssertionError("two conflicting quorums")
    return out


def next_generation(media, key):
    # Include identifiable valid but non-quorum and uncommitted entries.
    observed = [r.gen for z in media if z.state in ("active", "staging")
                for r in z.records if r.key == key and r.valid]
    return max(observed, default=0) + 1


def clean_c(media):
    if len(media) != 4:
        return False
    if any(z.state not in ("active", "blank") for z in media):
        return False
    active = [z for z in media if z.state == "active"]
    blanks = [z for z in media if z.state == "blank"]
    if sorted(z.slot for z in active) != [0, 1, 2] or len(blanks) != 1:
        return False
    if blanks[0].records:
        return False
    if any(not r.valid or not r.committed for z in active for r in z.records):
        return False
    quorum = mount_c(media)
    try:
        return set(quorum) == set(KEYS) and all(latest_in(z) == quorum for z in active)
    except ValueError:
        return False


def find_blank(media):
    blank = [i for i, z in enumerate(media) if z.state == "blank" and not z.records]
    return blank[0] if len(blank) == 1 else None


def copy_actions(idx, expected):
    steps = []
    for key, (gen, payload) in expected:
        r = Record(key, gen, payload)
        steps += [Action("append", idx, r), Action("commit", idx, r),
                  Action("verify_record", idx, r)]
    return steps


def plan_write_c(media, key, payload):
    if not clean_c(media):
        return None
    active = [i for i, z in enumerate(media) if z.state == "active"]
    if any(len(media[i].records) >= media[i].capacity for i in active):
        return None
    expected = ((key, (next_generation(media, key), payload)),)
    return [a for i in active for a in copy_actions(i, expected)]


def clean_b(media):
    active = [z for z in media if z.state == "active"]
    if len(media) != 3 or len(active) != 2 or find_blank(media) is None:
        return False
    if any(z.state not in ("active", "blank") for z in media):
        return False
    if any(not r.valid or not r.committed for z in active for r in z.records):
        return False
    state = mount_b(media)
    try:
        return (state.status == "current" and set(state.current) == set(KEYS)
                and all(set(latest_in(z)) == set(KEYS) for z in active))
    except ValueError:
        return False


def plan_write_b(media, key, payload):
    if not clean_b(media):
        return None
    active = [i for i, z in enumerate(media) if z.state == "active"]
    target = max(active, key=lambda i: media[i].epoch)
    if len(media[target].records) >= media[target].capacity:
        return None
    return copy_actions(target, ((key, (next_generation(media, key), payload)),))


def plan_gc(media, mode, old):
    scratch = find_blank(media)
    if scratch is None or old == scratch or media[old].state != "active":
        return None
    if mode == "C":
        if not clean_c(media):
            return None
        latest = mount_c(media)
        slot = media[old].slot
    else:
        if not clean_b(media):
            return None
        sources = [i for i, z in enumerate(media) if z.state == "active"]
        if old != min(sources, key=lambda i: media[i].epoch):
            return None
        latest = mount_b(media).current
        slot = 0
    expected = freeze(latest)
    if set(latest) != set(KEYS) or len(expected) > media[scratch].capacity:
        return None
    epoch = max(z.epoch for z in media) + 1
    return ([Action("prepare_zone", scratch, slot=slot, epoch=epoch)]
            + copy_actions(scratch, expected)
            + [Action("verify_staging", scratch, expected=expected),
               Action("publish_zone", scratch, expected=expected),
               Action("verify_published", scratch, expected=expected),
               Action("erase_old", old, expected=expected, scratch=scratch, mode=mode)])


def require(ok):
    if not ok:
        raise ValueError("precondition failed; no operation authorized")


def erase_permit(idx, zone, expected):
    return (idx, zone.slot, zone.epoch, expected)


def apply(media, step, outcome="ok", permits=None):
    """A returned unknown result terminates the attempted transaction."""
    if outcome == REJECTED:
        if permits is not None:
            permits.clear()
        return
    z = media[step.zone]
    torn = outcome == UNKNOWN_TORN
    if step.kind == "append":
        require(z.state in ("active", "staging") and len(z.records) < z.capacity)
        z.records.append(replace(step.record, valid=not torn))
    elif step.kind == "commit":
        require(z.state in ("active", "staging"))
        require(bool(z.records) and z.records[-1] == step.record)
        z.records[-1] = replace(step.record, committed=not torn, valid=not torn)
    elif step.kind == "verify_record":
        require(replace(step.record, committed=True) in checked_records(z))
    elif step.kind == "prepare_zone":
        require(z.state == "blank" and not z.records)
        z.state = "unknown" if torn else "staging"
        z.slot, z.epoch = step.slot, step.epoch
    elif step.kind in ("verify_staging", "publish_zone", "verify_published"):
        require(z.state == ("active" if step.kind == "verify_published" else "staging"))
        require(freeze(latest_in(z)) == step.expected)
        if step.kind == "publish_zone":
            z.state = "unknown" if torn else "active"
        elif step.kind == "verify_published" and outcome == "ok":
            require(permits is not None)
            permits.add(erase_permit(step.zone, z, step.expected))
    elif step.kind == "erase_old":
        require(step.zone != step.scratch)
        other = media[step.scratch]
        token = erase_permit(step.scratch, other, step.expected)
        require(permits is not None and token in permits)
        require(other.state == "active" and freeze(latest_in(other)) == step.expected)
        require(z.state == "active")
        if step.mode == "C":
            require(other.slot == z.slot)
            active = [q for i, q in enumerate(media) if q.state == "active" and i != step.zone]
            require(sorted(q.slot for q in active) == [0, 1, 2])
            require(all(freeze(latest_in(q)) == step.expected for q in active))
        else:
            state = mount_b(media)
            require(state.status == "current" and freeze(state.current) == step.expected)
            active = sorted((q.epoch, i) for i,q in enumerate(media) if q.state == "active")
            require(len(active) == 3 and len({epoch for epoch,_ in active}) == 3)
            require(active[0][1] == step.zone and active[-1][1] == step.scratch)
            require(freeze(latest_in(media[active[1][1]])) == step.expected)
        permits.remove(token)
        media[step.zone] = Zone(z.capacity, "unknown" if torn else "blank")
    else:
        raise AssertionError(step.kind)
    if outcome != "ok" and permits is not None:
        permits.clear()


def transaction_prefix(media, plan, count):
    fresh = deepcopy(media)
    permits = set()
    for step in plan[:count]:
        apply(fresh, step, permits=permits)
    return fresh, permits


def prefix(media, plan, count):
    # Cold image contains durable media only; the permit is volatile.
    return transaction_prefix(media, plan, count)[0]


def crash_images(media, plan):
    for cut in range(len(plan) + 1):
        yield (f"cut-{cut}", prefix(media, plan, cut))
    for cut, step in enumerate(plan):
        for fault in FAULTS:
            fresh, permits = transaction_prefix(media, plan, cut)
            apply(fresh, step, fault, permits)
            yield (f"step-{cut}-{step.kind}-{fault}", fresh)


def sector_loss(media, slot):
    fresh = deepcopy(media)
    if slot is not None:
        fresh[slot] = Zone(fresh[slot].capacity, "lost")
    return fresh


INITIAL = {"A": (1, "old-A"), "B": (1, "B")}
UPDATED = {"A": (2, "new-A"), "B": (1, "B")}


def media_c(capacity=8, scratch_capacity=8):
    return [snapshot_copy(INITIAL, capacity, i) for i in range(3)] + [Zone(scratch_capacity)]


def media_b(capacity=8, scratch_capacity=8):
    return [snapshot_copy(INITIAL, capacity, epoch=1),
            snapshot_copy(INITIAL, capacity, epoch=2), Zone(scratch_capacity)]


class ProtocolComparison(unittest.TestCase):
    counts = {}

    def test_01_c_append_all_cuts_and_faults(self):
        media = media_c()
        plan = plan_write_c(media, "A", "new-A")
        self.assertEqual(len(plan), 9)
        count = 0
        for label, image in crash_images(media, plan):
            for lost in [None, 0, 1, 2, 3]:
                with self.subTest(cut=label, loss=lost):
                    recovered = mount_c(sector_loss(image, lost))
                    self.assertIn(recovered, (INITIAL, UPDATED))
                    count += 1
        # ACK is permitted only after all slots commit + verify.
        complete = prefix(media, plan, len(plan))
        self.assertTrue(clean_c(complete))
        self.assertEqual(mount_c(complete), UPDATED)
        for i in range(3):
            self.assertEqual(latest_in(complete[i]), UPDATED)
        for lost in [None, 0, 1, 2, 3]:
            self.assertEqual(mount_c(sector_loss(complete, lost)), UPDATED)
        self.counts["C append before ACK"] = count
        self.counts["C append after ACK"] = 5

    def test_02_b_counterexample_after_ack(self):
        media = media_b()
        plan = plan_write_b(media, "A", "new-A")
        self.assertEqual(len(plan), 3)
        for label, image in crash_images(media, plan):
            with self.subTest(cut=label):
                state = mount_b(image)
                self.assertEqual(state.status, "current")
                self.assertIn(state.current, (INITIAL, UPDATED))
        complete = prefix(media, plan, len(plan))
        self.assertEqual(mount_b(complete).current, UPDATED)
        fallback = mount_b(sector_loss(complete, 1))
        self.assertEqual(fallback.status, "historical-only")
        self.assertIsNone(fallback.current)
        self.assertEqual(fallback.historical, INITIAL)
        self.counts["B append before ACK, no loss"] = 13
        self.counts["B latest lost after ACK counterexample"] = 1

    def test_03_c_gc_all_cuts_and_faults(self):
        media = media_c()
        media = prefix(media, plan_write_c(media, "A", "new-A"), 9)
        total = 0
        for old in (0, 1, 2):
            plan = plan_gc(media, "C", old)
            self.assertEqual(len(plan), 11)
            for label, image in crash_images(media, plan):
                for lost in [None, 0, 1, 2, 3]:
                    with self.subTest(old=old, cut=label, loss=lost):
                        self.assertEqual(mount_c(sector_loss(image, lost)), UPDATED)
                        total += 1
            end = prefix(media, plan, len(plan))
            self.assertTrue(clean_c(end))
            self.assertEqual(end[old].state, "blank")
            self.assertEqual(latest_in(end[3]), UPDATED)
        self.counts["C GC all 3 replacement identities"] = total

    def test_04_b_gc_all_cuts_no_loss(self):
        media = media_b()
        media = prefix(media, plan_write_b(media, "A", "new-A"), 3)
        plan = plan_gc(media, "B", 0)
        self.assertEqual(len(plan), 11)
        count = 0
        for label, image in crash_images(media, plan):
            with self.subTest(cut=label):
                recovered = mount_b(image)
                if any(z.state == "unknown" for z in image):
                    self.assertEqual(recovered.status, "historical-only")
                    self.assertIsNone(recovered.current)
                    self.assertEqual(recovered.historical, UPDATED)
                else:
                    self.assertEqual(recovered.status, "current")
                    self.assertEqual(recovered.current, UPDATED)
                count += 1
        complete = prefix(media, plan, len(plan))
        fallback = mount_b(sector_loss(complete, 2))
        self.assertEqual(fallback.status, "historical-only")
        self.assertIsNone(fallback.current)
        self.assertEqual(fallback.historical, UPDATED)
        self.counts["B GC no loss"] = count

    def test_05_no_write_without_capacity_or_known_blank(self):
        cases = []
        m = media_c(capacity=2)
        cases.append((m, lambda: plan_write_c(m, "A", "new-A")))
        # Capture independent media in each closure.
        m2 = media_c(scratch_capacity=1)
        cases.append((m2, lambda: plan_gc(m2, "C", 0)))
        m3 = media_b(scratch_capacity=1)
        cases.append((m3, lambda: plan_gc(m3, "B", 0)))
        m4 = media_c()
        m4[3].state = "unknown"
        cases.append((m4, lambda: plan_gc(m4, "C", 0)))
        m5 = media_b()
        m5[2].state = "unknown"
        cases.append((m5, lambda: plan_gc(m5, "B", 0)))
        m6 = sector_loss(media_c(), 0)
        cases.append((m6, lambda: plan_write_c(m6, "A", "new-A")))
        for idx, (image, planner) in enumerate(cases):
            with self.subTest(case=idx):
                snapshot = deepcopy(image)
                self.assertIsNone(planner())
                self.assertEqual(image, snapshot)
        self.counts["capacity/unknown/degraded preflight rejects"] = len(cases)

    def test_06_gc_refuses_erase_without_full_verified_replacement(self):
        media = media_c()
        plan = plan_gc(media, "C", 1)
        count = 0
        for cut in range(11):
            pending = prefix(media, plan, cut)
            before = deepcopy(pending)
            with self.subTest(cut=cut):
                # On a cold start even physically published and previously
                # verified metadata cannot carry a volatile erase permit.
                with self.assertRaises(ValueError):
                    apply(pending, plan[-1], permits=set())
                self.assertEqual(pending, before)
                count += 1
        published, permits = transaction_prefix(media, plan, 10)
        published[3].records.pop()
        before = deepcopy(published)
        with self.assertRaises(ValueError):
            apply(published, plan[-1], permits=permits)
        self.assertEqual(published, before)
        self.counts["C premature/cold erase rejects plus missing latest"] = count+1

    def test_07_orphans_generation_and_degraded_write_gate(self):
        media = media_c()
        media = prefix(media, plan_write_c(media, "A", "new-A"), 9)
        media[0].records.append(Record("A", 0, "lower-orphan", True))
        media[1].records.append(Record("A", 7, "higher-orphan", True))
        self.assertEqual(mount_c(media), UPDATED)
        self.assertEqual(next_generation(media, "A"), 8)
        before = deepcopy(media)
        self.assertIsNone(plan_write_c(media, "A", "next"))
        self.assertIsNone(plan_gc(media, "C", 1))
        self.assertEqual(media, before)
        for lost in [0, 1, 2]:
            self.assertEqual(mount_c(sector_loss(media, lost)), UPDATED)
        partial = prefix(media_c(), plan_write_c(media_c(), "A", "new-A"), 6)
        self.assertEqual(mount_c(partial), UPDATED)  # speculative before ACK
        self.assertFalse(clean_c(partial))
        self.assertIsNone(plan_write_c(partial, "A", "next"))
        self.assertIsNone(plan_gc(partial, "C", 0))
        torn = prefix(media_c(), plan_write_c(media_c(), "A", "new-A"), 0)
        step = plan_write_c(torn, "A", "new-A")[0]
        apply(torn, step, UNKNOWN_TORN)
        self.assertIsNone(plan_write_c(torn, "A", "next"))

    def test_08_dedup_and_identical_quorum(self):
        m = media_c()
        m[0].records.append(Record("A", 2, "x", True))
        # Published physical copy of ID 0 does not create a second vote.
        m[3] = snapshot_copy(latest_in(m[0]), slot=0, epoch=2)
        self.assertEqual(mount_c(m), INITIAL)
        m[1].records.append(Record("A", 2, "different", True))
        self.assertEqual(mount_c(m), INITIAL)
        m[2].records.append(Record("A", 2, "x", True))
        self.assertEqual(mount_c(m)["A"], (2, "x"))
        # If one logical identity contains conflicting committed copies,
        # that slot cannot contribute a vote for the ambiguous generation.
        m[3].records[-2] = Record("A", 2, "conflict", True)
        self.assertEqual(mount_c(m), INITIAL)

    def test_09_beyond_fault_contract_counterexample(self):
        m = media_c()
        complete = prefix(m, plan_write_c(m, "A", "new-A"), 9)
        # Two independent lost/unreadable copies cannot form a quorum.
        degraded = sector_loss(sector_loss(complete, 0), 1)
        self.assertEqual(mount_c(degraded), {})
        unknown = sector_loss(complete, 0)
        unknown[1] = Zone(state="unknown")
        self.assertEqual(mount_c(unknown), {})

    def test_10_continuous_scratch_rotation(self):
        m = media_c()
        total = 0
        for replica in range(3):
            old = next(i for i,z in enumerate(m) if z.state=="active" and z.slot==replica)
            scratch = find_blank(m)
            expected = mount_c(m)
            plan = plan_gc(m, "C", old)
            m = prefix(m, plan, len(plan))
            self.assertEqual(find_blank(m), old)
            self.assertEqual(m[scratch].slot, replica)
            self.assertEqual(mount_c(m), expected)
            self.assertTrue(clean_c(m))
            update = plan_write_c(m, "A", f"cycle-{replica}")
            m = prefix(m, update, len(update))
            expected = {"A": (replica + 2, f"cycle-{replica}"), "B": (1, "B")}
            self.assertEqual(mount_c(m), expected)
            for lost in [None, 0, 1, 2, 3]:
                self.assertEqual(mount_c(sector_loss(m, lost)), expected)
                total += 1
        self.counts["C sequential GC/update, post-ACK loss checks"] = total

    def test_11_unknown_result_stops_before_erase(self):
        media = media_c()
        plan = plan_gc(media, "C", 1)
        erase_index = len(plan) - 1
        count = 0
        for cut in range(erase_index):
            for fault in FAULTS:
                fresh, permits = transaction_prefix(media, plan, cut)
                apply(fresh, plan[cut], fault, permits)
                self.assertFalse(permits)
                self.assertEqual(fresh[:3], media[:3])
                self.assertEqual(mount_c(fresh), INITIAL)
                count += 1
        staged = prefix(media, plan, 9)
        self.assertFalse(clean_c(staged))
        self.assertIsNone(plan_write_c(staged, "A", "new-A"))
        self.assertIsNone(plan_gc(staged, "C", 0))
        self.assertIsNone(plan_gc(media[:3], "C", 0))
        self.counts["C rejected/unknown pre-erase checks, originals unchanged"] = count

    def test_12_b_unavailable_ambiguous_and_degraded(self):
        media = media_b()
        newer = prefix(media, plan_write_b(media, "A", "new-A"), 3)
        cases = []
        unknown = deepcopy(newer)
        unknown[1] = Zone(state="unknown")
        cases.append((unknown, "historical-only", INITIAL))
        lost = sector_loss(newer, 1)
        cases.append((lost, "historical-only", INITIAL))
        tie = deepcopy(newer)
        tie[0].epoch = tie[1].epoch
        cases.append((tie, "ambiguous-checkpoint", None))
        conflict = deepcopy(newer)
        conflict[1].records.append(Record("A", 2, "conflict", True))
        cases.append((conflict, "ambiguous-record", None))
        for case, status, historical in cases:
            with self.subTest(status=status):
                result=mount_b(case)
                self.assertEqual(result.status, status)
                self.assertIsNone(result.current)
                self.assertEqual(result.historical,historical)
                before=deepcopy(case)
                self.assertIsNone(plan_write_b(case,"A","other"))
                self.assertIsNone(plan_gc(case,"B",0))
                self.assertEqual(case,before)
        self.counts["B unknown/lost/tie/conflict read/write rejects"] = len(cases)

    def test_13_erase_permit_requires_fresh_exact_verification(self):
        count = 0
        for mode, base, old in (("B", media_b(), 0), ("C", media_c(), 1)):
            plan=plan_gc(base, mode, old)
            verify, erase=plan[-2:]
            self.assertEqual(verify.kind, "verify_published")
            for fault in FAULTS:
                m=prefix(base, plan, len(plan)-2)
                permits=set()
                apply(m,verify,fault,permits)
                snapshot=deepcopy(m)
                self.assertFalse(permits)
                with self.assertRaises(ValueError):
                    apply(m,erase,permits=permits)
                self.assertEqual(m,snapshot)
                count += 1
            # After a cold boot fresh independent verification can authorize
            # this exact published scratch. Mount never reads permits.
            m=prefix(base, plan, len(plan)-2)
            permits=set()
            apply(m,verify,permits=permits)
            self.assertEqual(len(permits),1)
            m[verify.zone].epoch += 1
            before=deepcopy(m)
            with self.assertRaises(ValueError):
                apply(m,erase,permits=permits)
            self.assertEqual(m,before)
            count+=1
            m=prefix(base, plan, len(plan)-2)
            permits=set()
            apply(m,verify,permits=permits)
            apply(m,erase,permits=permits)
            self.assertFalse(permits)
            self.assertEqual(m[old].state,"blank")
        self.counts["B/C unknown/rejected verify or stale epoch token rejects"] = count

    def test_14_b_proven_incomplete_vs_corrupt_committed(self):
        cases=[(Record("A",2,"pending",False,True),"current"),
               (Record("A",2,"torn",False,False),"current"),
               (Record("A",2,"corrupt",True,False),"historical-only")]
        for record,status in cases:
            m=media_b()
            m[1].records.append(record)
            recovered=mount_b(m)
            self.assertEqual(recovered.status,status)
            if status=="current":
                self.assertEqual(recovered.current,INITIAL)
            else:
                self.assertIsNone(recovered.current)
                self.assertEqual(recovered.historical,INITIAL)
            before=deepcopy(m)
            self.assertIsNone(plan_gc(m,"B",0))
            self.assertIsNone(plan_write_b(m,"A","next"))
            self.assertEqual(m,before)
        self.counts["B incomplete/corrupt media write and GC rejects"] = len(cases)

    def test_15_c_conflicting_replica_votes_block_changes(self):
        media=media_c()
        media[0].records.append(Record("A",1,"conflict",True))
        self.assertEqual(mount_c(media),INITIAL)
        before=deepcopy(media)
        self.assertFalse(clean_c(media))
        self.assertIsNone(plan_write_c(media,"A","next"))
        self.assertIsNone(plan_gc(media,"C",1))
        self.assertEqual(media,before)

    def test_16_b_erase_target_and_previous_completeness(self):
        initial=media_b()
        plan=plan_gc(initial,"B",0)
        for victim in (1,2):
            m,permits=transaction_prefix(initial,plan,len(plan)-1)
            before=deepcopy(m)
            before_permits=set(permits)
            with self.assertRaises(ValueError):
                apply(m,replace(plan[-1],zone=victim),permits=permits)
            self.assertEqual(m,before)
            self.assertEqual(permits,before_permits)
        incomplete=media_b()
        incomplete[0].records.pop()
        conflicting=media_b()
        conflicting[0].records.append(Record("A",1,"conflict",True))
        for m in (incomplete,conflicting):
            before=deepcopy(m)
            self.assertIsNone(plan_write_b(m,"A","next"))
            self.assertIsNone(plan_gc(m,"B",0))
            self.assertEqual(m,before)
        self.counts["B forged erase or malformed previous rejects"] = 4

    @classmethod
    def tearDownClass(cls):
        for name, value in cls.counts.items():
            print(f"{name}: {value}")


if __name__ == "__main__":
    unittest.main(verbosity=2)
