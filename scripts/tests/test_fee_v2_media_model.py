"""FEE2 byte-level design model. This is not a CVM0146 Flash emulator."""
from dataclasses import dataclass, field
from copy import deepcopy
from struct import pack, unpack_from
from zlib import crc32
import unittest

PAGE = 1024
HEADER = 64
TAIL = 960
FIRST_SLOT = 944
MAX_USED = 864
GAP = 32
FF = b"\xff"
MAX_GEN = (1 << 64) - 1
ABSENT = 255
LAYOUT = 0x10203040


def crc(data):
    return crc32(data) & 0xffffffff


def align8(n):
    return (n + 7) & ~7


def blank(data):
    return isinstance(data, bytes) and data == FF * len(data)


@dataclass(frozen=True)
class Config:
    lengths: tuple = ((1, 3), (2, 8), (3, 9))
    layout: int = LAYOUT

    @property
    def fingerprint(self):
        wire = b"CFG2" + pack("<IBII", self.layout, 3, PAGE, 131072)
        wire += b"".join(pack("<BII", i, i * PAGE, PAGE) for i in range(3))
        wire += pack("<H", len(self.lengths))
        wire += b"".join(pack("<HH", k, size) for k, size in self.lengths)
        return crc(wire)

    def valid_payload(self, key, data):
        return key in dict(self.lengths) and len(data) == dict(self.lengths)[key]

    def admissible(self):
        keys=[k for k,_ in self.lengths]
        if (not 0<=self.layout<=0xffffffff or not keys or len(keys)>65535
                or keys!=sorted(set(keys)) or any(not 0<=k<=65535 or not 1<=n<=65535 for k,n in self.lengths)):
            return False
        sizes=[align8(n)+16 for _,n in self.lengths]
        return sum(sizes)+max(sizes)<=MAX_USED


def checkpoint_digest(cfg, values):
    wire = b"SET2" + pack("<IIH", cfg.layout, cfg.fingerprint, len(cfg.lengths))
    for key, length in cfg.lengths:
        value = values.get(key)
        wire += pack("<HHB", key, length, int(value is not None))
        if value is not None:
            if not cfg.valid_payload(key, value):
                raise ValueError("bad checkpoint payload")
            wire += value
    return crc(wire)


@dataclass(frozen=True)
class Identity:
    zone: int
    gen: int
    parent: int = ABSENT
    parent_gen: int = 0
    retire: int = ABSENT
    retire_gen: int = 0

    def valid(self):
        if self.zone not in range(3) or not 1 <= self.gen <= MAX_GEN:
            return False
        if self.gen == 1:
            return (self.parent, self.parent_gen, self.retire, self.retire_gen) == (ABSENT, 0, ABSENT, 0)
        if self.gen == 2:
            return (self.parent in range(3) and self.parent != self.zone
                    and self.parent_gen == 1 and self.retire == ABSENT and self.retire_gen == 0)
        return (set((self.zone, self.parent, self.retire)) == set(range(3))
                and self.parent_gen == self.gen - 1 and self.retire_gen == self.gen - 2)


def header_bytes(cfg, ident, values):
    if not ident.valid():
        raise ValueError("invalid lineage")
    if any(not cfg.valid_payload(k, v) for k, v in values.items()):
        raise ValueError("invalid checkpoint")
    h = b"FEE2" + pack("<BBBBIIQQQ", 2, ident.zone, ident.parent, ident.retire,
                       cfg.layout, cfg.fingerprint, ident.gen, ident.parent_gen, ident.retire_gen)
    assert len(h) == 40
    h += pack("<I", crc(b"PRE2" + h)) + b"PRE2"
    h += pack("<HHI", len(values), len(cfg.lengths), checkpoint_digest(cfg, values))
    h += pack("<I", crc(b"SEA2" + h)) + b"SEA2"
    assert len(h) == HEADER
    return h


def decode_prepare(cfg, zone, h):
    if len(h) != HEADER or h[:4] != b"FEE2" or h[44:48] != b"PRE2":
        return None
    if unpack_from("<I", h, 40)[0] != crc(b"PRE2" + h[:40]):
        return None
    ver, zid, parent, retire, layout, fingerprint, gen, parent_gen, retire_gen = unpack_from("<BBBBIIQQQ", h, 4)
    i = Identity(zid, gen, parent, parent_gen, retire, retire_gen)
    if ver != 2 or zid != zone or layout != cfg.layout or fingerprint != cfg.fingerprint or not i.valid():
        return None
    return i


def record_commit(cfg, ident, slot, desc, logical):
    preimage = (b"REC2" + pack("<IIBQH", cfg.layout, cfg.fingerprint,
                               ident.zone, ident.gen, slot) + desc + logical)
    return pack("<I", crc(preimage)) + b"REC2"


@dataclass(frozen=True)
class Scan:
    state: str
    ident: Identity = None
    checkpoint: dict = field(default_factory=dict)
    latest: dict = field(default_factory=dict)
    entries: int = 0
    data_end: int = HEADER
    closed_tail: bool = True
    reason: str = ""


def scan_page(cfg, zone, image, proof=None):
    if not isinstance(image, bytes) or len(image) != PAGE:
        return Scan("unknown", reason="unreadable page")
    if blank(image):
        # This classification concerns raw bytes unless qualified by an
        # independent physical blank oracle.
        if proof is None or not proof(zone,0,PAGE):
            return Scan("unknown",reason="raw FF but physical blank unconfirmed")
        return Scan("blank")
    f, t = image[:HEADER], image[TAIL:]
    fi, ti = decode_prepare(cfg, zone, f), decode_prepare(cfg, zone, t)
    if fi is None or ti is None or fi != ti or f[:48] != t[:48]:
        return Scan("unknown", reason="invalid or disagreeing prepare")
    if blank(f[56:]) and blank(t[56:]):
        # Raw FF alone is not physical proof of a never-programmed seal.
        if proof is None or not proof(zone,56,8) or not proof(zone,TAIL+56,8):
            return Scan("unknown",fi,reason="both seals raw FF but physical blank unconfirmed")
        return Scan("prepared", fi, reason="precommit, not erasable automatically")
    if f != t or f[60:64] != b"SEA2" or unpack_from("<I", f, 56)[0] != crc(b"SEA2"+f[:56]):
        return Scan("unknown", fi, reason="missing, disagreeing or corrupt seal")
    count, cfg_count, expect_digest = unpack_from("<HHI", f, 48)
    if cfg_count != len(cfg.lengths) or count > cfg_count:
        return Scan("unknown", fi, reason="invalid checkpoint count")
    data_end = HEADER
    entries = []
    latest = {}
    closed_tail = False
    next_slot = FIRST_SLOT
    def intact_blank(start, end):
        return (blank(image[start:end]) and proof is not None
                and proof(zone,start,end-start))
    while next_slot >= data_end + GAP:
        desc = image[next_slot:next_slot+8]
        commit = image[next_slot+8:next_slot+16]
        if blank(commit):
            if blank(desc):
                # Without a descriptor, nonblank orphan payload has unknown
                # length. Never guess the tail or step over a later claim.
                if not blank(image[data_end:next_slot]):
                    return Scan("unknown", fi, reason="unlocated orphan or later claim")
                if proof is not None and not intact_blank(data_end,next_slot+16):
                    closed_tail = True
                break
            key,length,offset,flags=unpack_from("<HHHH",desc)
            end=offset+align8(length)
            if (dict(cfg.lengths).get(key)!=length or length==0 or flags!=1
                    or offset!=data_end or end+GAP>next_slot):
                return Scan("unknown", fi, reason="torn or invalid descriptor")
            # Only a valid descriptor, independent blank commit and no other
            # residue beyond the exact padded orphan proves an incomplete tail.
            if not intact_blank(next_slot+8,next_slot+16) or not intact_blank(end,next_slot):
                return Scan("unknown",fi,reason="unqualified incomplete tail")
            # A large purported orphan could conceal a later fixed-slot
            # commit. Reject any plausible REC2 tag in that ambiguous span;
            # never interpret those payload bytes as a recoverable index.
            for later in range(next_slot-16,data_end-1,-16):
                if image[later+12:later+16]==b"REC2":
                    return Scan("unknown",fi,reason="possible later commit behind incomplete descriptor")
            closed_tail=True
            break
        if commit[4:] != b"REC2":
            return Scan("unknown", fi, reason="nonblank malformed record commit")
        key, length, offset, flags = unpack_from("<HHHH", desc)
        if dict(cfg.lengths).get(key) != length or length == 0 or flags != 1 or offset != data_end:
            return Scan("unknown", fi, reason="record descriptor")
        end = offset + align8(length)
        if offset < HEADER or end + GAP > next_slot:
            return Scan("unknown", fi, reason="record bounds/collision")
        logical = image[offset:offset+length]
        if not blank(image[offset+length:end]) or record_commit(cfg, fi, next_slot, desc, logical) != commit:
            return Scan("unknown", fi, reason="record CRC/padding")
        entries.append((key, logical))
        latest[key] = logical
        data_end = end
        next_slot -= 16
    if next_slot < data_end + GAP:
        # At capacity, the remaining reserved gap must have no claims.
        if not blank(image[data_end:next_slot+16]):
            return Scan("unknown", fi, reason="reserved gap nonblank")
        # Full is not the same as a failed/incomplete tail.
        if proof is not None and not intact_blank(data_end,next_slot+16):
            closed_tail = True
    initial = entries[:count]
    if len(initial) != count or [k for k, _ in initial] != sorted({k for k, _ in initial}):
        return Scan("unknown", fi, reason="checkpoint order/unique keys")
    checkpoint = dict(initial)
    if checkpoint_digest(cfg, checkpoint) != expect_digest:
        return Scan("unknown", fi, reason="checkpoint digest")
    return Scan("sealed", fi, checkpoint, latest, len(entries), data_end, closed_tail)


@dataclass(frozen=True)
class Mount:
    state: str
    current: Scan = None
    previous: Scan = None
    historical: Scan = None
    retire: Scan = None
    writable_cold: bool = False
    reason: str = ""


def link(child, parent):
    return (child.ident.parent == parent.ident.zone
            and child.ident.parent_gen == parent.ident.gen
            and child.ident.gen == parent.ident.gen + 1)


def mount(cfg, raw, proof=None):
    # Sole authority is three bytes images; no in-RAM active pointer or permit.
    if not cfg.admissible():
        return Mount("invalid-config",reason="unrepresentable or insufficient updateable capacity")
    if len(raw) != 3:
        return Mount("unknown", reason="wrong zone count")
    zones = [scan_page(cfg, i, image, proof) for i, image in enumerate(raw)]
    good = [z for z in zones if z.state == "sealed"]
    gens = [z.ident.gen for z in good]
    if len(gens) != len(set(gens)):
        return Mount("unknown", reason="duplicate generation")
    good.sort(key=lambda z: z.ident.gen)
    if any(z.state == "unknown" for z in zones):
        return Mount("historical-only", historical=good[-1] if good else None, reason="unknown may conceal newest")
    if not good:
        return Mount("virgin" if all(z.state == "blank" for z in zones) else "incomplete")
    if len(good) == 1:
        return Mount("historical-only", historical=good[0], reason="no verified previous")
    prev, cur = good[-2:]
    if not link(cur, prev) or cur.checkpoint != prev.latest:
        return Mount("historical-only", historical=cur, reason="checkpoint/parent disagreement")
    if len(good) == 3:
        old = good[0]
        if not (link(prev, old) and prev.checkpoint == old.latest
                and (cur.ident.retire, cur.ident.retire_gen) == (old.ident.zone, old.ident.gen)
                and cur.entries == len(cur.checkpoint) and cur.latest == cur.checkpoint
                and not cur.closed_tail):
            return Mount("historical-only", historical=cur, reason="unqualified retire chain")
        return Mount("retire-pending", cur, prev, retire=old)
    spare = next(z for z in zones if z not in good)
    if spare.state == "prepared":
        if (spare.ident.gen != cur.ident.gen+1 or spare.ident.parent != cur.ident.zone
                or spare.ident.retire != prev.ident.zone or spare.ident.retire_gen != prev.ident.gen):
            return Mount("historical-only", historical=cur, reason="suspect precommit lineage")
        sid=spare.ident.zone
        if proof is None or not proof(sid,56,8) or not proof(sid,TAIL+56,8):
            return Mount("historical-only",historical=cur,reason="precommit seals not physically proven blank")
        return Mount("precommit-pending", cur, prev, reason="scratch not qualified blank")
    if spare.state != "blank":
        return Mount("historical-only", historical=cur)
    return Mount("current", cur, prev, reason="cold reads only; append needs live ownership")


class Medium:
    """Tracks physical phrase usage solely to catch unsafe test operations."""
    def __init__(self):
        self.pages = [bytearray(FF * PAGE) for _ in range(3)]
        self.used = [set() for _ in range(3)]
        self.unreadable = set()

    def raw(self):
        return tuple(None if i in self.unreadable else bytes(p) for i, p in enumerate(self.pages))

    def physically_blank(self,zone,offset,n):
        if (zone in self.unreadable or offset%8 or n%8 or offset<0 or n<0 or offset+n>PAGE):
            return False
        return (blank(bytes(self.pages[zone][offset:offset+n]))
                and not any(i in self.used[zone] for i in range(offset,offset+n,8)))

    def program(self, zone, offset, data, effect="ok"):
        if offset % 8 or len(data) != 8 or not 0 <= offset <= PAGE-8:
            raise ValueError("phrase geometry")
        if zone in self.unreadable or offset in self.used[zone]:
            raise ValueError("cannot reprogram phrase")
        old = self.pages[zone][offset:offset+8]
        if any((a & b) != b for a,b in zip(old,data)):
            raise ValueError("0-to-1 program")
        if effect == "reject":
            return
        self.used[zone].add(offset)
        if effect.startswith("prefix"):
            n = int(effect[6:])
            data = bytes(data[:n] + old[n:])
        elif effect == "alternating":
            data = bytes(a & (b | 0x55) for a, b in zip(old, data))
        elif effect == "unknown":
            self.unreadable.add(zone)
            return
        self.pages[zone][offset:offset+8] = data

    def erase(self, zone, effect="ok"):
        if effect == "reject":
            return
        if effect in ("unknown","partial","partial_readable"):
            self.pages[zone][:PAGE//2] = FF*(PAGE//2)
            if effect!="partial_readable":
                self.unreadable.add(zone)
            return
        self.pages[zone] = bytearray(FF * PAGE)
        self.used[zone].clear()
        self.unreadable.discard(zone)


@dataclass(frozen=True)
class Action:
    kind: str
    zone: int
    offset: int = 0
    data: bytes = b""
    retire: int = -1


def phrase_actions(zone, offset, data):
    assert offset % 8 == 0 and len(data) % 8 == 0
    # Never intentionally program a proven virgin all-FF phrase. Cold mount
    # still cannot prove an attempted non-FF phrase never consumed ECC state.
    return [Action("program", zone, offset+i, data[i:i+8]) for i in range(0,len(data),8)
            if not blank(data[i:i+8])]


def usage(records):
    return sum(align8(len(v))+16 for _,v in records)


def records_plan(cfg, ident, records, start_entries=0, data_end=HEADER):
    used = data_end-HEADER + start_entries*16
    if any(not cfg.valid_payload(k,v) for k,v in records) or used+usage(records)>MAX_USED:
        raise ValueError("capacity/record invalid; no writes")
    plan=[]
    for i,(key,value) in enumerate(records,start_entries):
        slot=FIRST_SLOT-16*i
        desc=pack("<HHHH",key,len(value),data_end,1)
        padded=value+FF*(align8(len(value))-len(value))
        plan+=phrase_actions(ident.zone,data_end,padded)
        plan+=phrase_actions(ident.zone,slot,desc)
        plan+=phrase_actions(ident.zone,slot+8,record_commit(cfg,ident,slot,desc,value))
        data_end+=len(padded)
    return plan


def create_plan(cfg, ident, values):
    records=sorted(values.items())
    rec=records_plan(cfg,ident,records)
    head=header_bytes(cfg,ident,values)
    plan=[]
    for loc in (0,TAIL):
        plan+=phrase_actions(ident.zone,loc,head[:48])
    plan+=rec
    for loc in (0,TAIL):
        plan+=phrase_actions(ident.zone,loc+48,head[48:56])
    # Last programmed phrase in each header.
    for loc in (0,TAIL):
        plan+=phrase_actions(ident.zone,loc+56,head[56:])
    return plan


def virgin_plan(cfg,raw,proof=None):
    if (not cfg.admissible() or mount(cfg,raw,proof).state!="virgin"
            or proof is None or not all(proof(i,0,PAGE) for i in range(3))):
        return None
    return (create_plan(cfg,Identity(0,1),{})+[Action("verify_genesis",0)]
            + create_plan(cfg,Identity(1,2,0,1),{})+[Action("verify_genesis",1)])


def rotate_plan(cfg,raw,proof=None,pending=None):
    state=mount(cfg,raw,proof)
    if not cfg.admissible() or state.state!="current" or state.current.ident.gen==MAX_GEN:
        return None
    cur,prev=state.current,state.previous
    scratch=next(i for i,p in enumerate(raw) if blank(p))
    if proof is None or not proof(scratch,0,PAGE):
        return None
    ident=Identity(scratch,cur.ident.gen+1,cur.ident.zone,cur.ident.gen,
                   prev.ident.zone,prev.ident.gen)
    if pending is not None and not cfg.valid_payload(*pending):
        return None
    reserve=usage([pending]) if pending is not None else max(align8(n)+16 for _,n in cfg.lengths)
    if usage(sorted(cur.latest.items()))+reserve>MAX_USED:
        return None
    return create_plan(cfg,ident,cur.latest)+[Action("verify",scratch,retire=prev.ident.zone),
                                           Action("erase",prev.ident.zone,retire=scratch)]


def live_append_plan(cfg, raw, key, value, proof=None):
    state=mount(cfg,raw,proof)
    if not cfg.admissible() or proof is None or state.state!="current" or state.current.closed_tail:
        return None
    cur=state.current
    # Includes all future data phrases and fixed index/sentinel space; raw FF
    # alone is never enough to authorize even the first program action.
    end=TAIL-16*cur.entries
    if not proof(cur.ident.zone,cur.data_end,end-cur.data_end):
        return None
    try:
        return records_plan(cfg,cur.ident,[(key,value)],cur.entries,cur.data_end)
    except ValueError:
        return None


def permit_value(state):
    return (state.current.ident, state.previous.ident, state.retire.ident,
            tuple(sorted(state.current.checkpoint.items())))


def apply(cfg, media, action, permits, effect="ok"):
    if effect=="reject":
        permits.clear()
        return
    if action.kind=="program":
        media.program(action.zone,action.offset,action.data,effect)
    elif action.kind=="verify_genesis":
        scanned=scan_page(cfg,action.zone,media.raw()[action.zone],media.physically_blank)
        if (scanned.state!="sealed" or scanned.ident.gen!=action.zone+1 or scanned.latest
                or scanned.checkpoint or scanned.entries or scanned.closed_tail):
            raise ValueError("genesis replay failed")
        if action.zone==1 and mount(cfg,media.raw(),media.physically_blank).state!="current":
            raise ValueError("genesis parent replay failed")
    elif action.kind=="verify":
        current=mount(cfg,media.raw(),media.physically_blank)
        if current.state!="retire-pending" or current.current.ident.zone!=action.zone or current.retire.ident.zone!=action.retire:
            raise ValueError("independent cold replay/retire binding failed")
        if effect=="ok":
            permits.add(permit_value(current))
    elif action.kind=="erase":
        current=mount(cfg,media.raw(),media.physically_blank)
        if (current.state!="retire-pending" or current.retire.ident.zone!=action.zone
                or current.current.ident.zone!=action.retire or permit_value(current) not in permits):
            raise ValueError("no exact volatile erase permit")
        permits.remove(permit_value(current))
        media.erase(action.zone,effect)
    else:
        raise AssertionError(action)
    if effect!="ok":
        permits.clear()


def prefix(cfg,medium,plan,count):
    result=deepcopy(medium)
    permits=set()
    for a in plan[:count]:
        apply(cfg,result,a,permits)
    return result,permits


def all_cuts(cfg,medium,plan):
    for cut in range(len(plan)+1):
        result,_=prefix(cfg,medium,plan,cut)
        yield (f"cut-{cut}",result)
    for cut,a in enumerate(plan):
        effects=("reject","prefix0","prefix1","prefix4","prefix7","alternating","unknown") if a.kind=="program" else (
            ("reject","partial","partial_readable","unknown") if a.kind=="erase" else ("reject","unknown"))
        for effect in effects:
            result,permits=prefix(cfg,medium,plan,cut)
            apply(cfg,result,a,permits,effect)
            yield (f"action-{cut}-{a.kind}-{effect}",result)


CFG=Config()
EMPTY={}
VALUES={1:b"\xff"*3,2:b"ABCDEFGH"}


def initialized(cfg=CFG):
    m=Medium()
    plan=virgin_plan(cfg,m.raw(),m.physically_blank)
    return prefix(cfg,m,plan,len(plan))[0]


def with_values():
    m=initialized()
    for k,v in VALUES.items():
        plan=live_append_plan(CFG,m.raw(),k,v,proof=m.physically_blank)
        assert plan is not None
        m=prefix(CFG,m,plan,len(plan))[0]
    return m


def install(cfg,m,i,values):
    plan=create_plan(cfg,i,values)
    return prefix(cfg,m,plan,len(plan))[0]


def mutate(m,zone,offset,mask):
    m=deepcopy(m)
    m.pages[zone][offset]^=mask
    return m


class MediaModel(unittest.TestCase):
    counts={}
    def test_01_exact_format_crc_and_absence(self):
        self.assertEqual(crc(b"123456789"),0xcbf43926)
        ident=Identity(2,3,1,2,0,1)
        h=header_bytes(CFG,ident,VALUES)
        self.assertEqual(h[:8],b"FEE2\x02\x02\x01\x00")
        self.assertEqual(h[44:48],b"PRE2")
        self.assertEqual(h[60:64],b"SEA2")
        self.assertEqual(decode_prepare(CFG,2,h),ident)
        self.assertNotEqual(checkpoint_digest(CFG,VALUES),checkpoint_digest(CFG,{**VALUES,3:b"\xff"*9}))
        self.assertNotEqual(checkpoint_digest(CFG,VALUES),checkpoint_digest(CFG,{2:VALUES[2]}))
        golden=Config(((0x10,17),(0x20,8)),0x02000001)
        payload=bytes.fromhex("12"+"00"*15+"16")
        ident=Identity(2,3,1,2,0,1)
        self.assertEqual(golden.fingerprint,0xd4c0749b)
        self.assertEqual(checkpoint_digest(golden,{0x10:payload}),0x028bc38b)
        desc=bytes.fromhex("10 00 11 00 40 00 01 00")
        self.assertEqual(record_commit(golden,ident,944,desc,payload),bytes.fromhex("5B C4 CA 9D 52 45 43 32"))
        expected=bytes.fromhex("46 45 45 32 02 02 01 00 01 00 00 02 9B 74 C0 D4"
                              "03 00 00 00 00 00 00 00 02 00 00 00 00 00 00 00"
                              "01 00 00 00 00 00 00 00 44 09 B3 FE 50 52 45 32"
                              "01 00 02 00 8B C3 8B 02 08 3B 64 05 53 45 41 32")
        self.assertEqual(header_bytes(golden,ident,{0x10:payload}),expected)

    def test_02_virgin_initialization_cuts(self):
        m=Medium()
        self.assertNotEqual(mount(CFG,m.raw()).state,"virgin")
        self.assertEqual(mount(CFG,m.raw(),m.physically_blank).state,"virgin")
        plan=virgin_plan(CFG,m.raw(),m.physically_blank)
        n=0
        for label,image in all_cuts(CFG,m,plan):
            with self.subTest(label=label):
                mounted=mount(CFG,image.raw(),image.physically_blank)
                if mounted.current:
                    self.assertEqual(mounted.current.latest,{})
                    self.assertEqual(mounted.current.ident.gen,2)
                    self.assertEqual(mounted.previous.ident.gen,1)
                self.assertIsNone(live_append_plan(CFG,image.raw(),1,b"abc"))
                n+=1
        ready=initialized()
        self.assertEqual(mount(CFG,ready.raw(),ready.physically_blank).state,"current")
        g1_actions=len(create_plan(CFG,Identity(0,1),{}))+1
        only_g1=prefix(CFG,m,plan,g1_actions)[0]
        self.assertEqual(mount(CFG,only_g1.raw(),only_g1.physically_blank).state,"historical-only")
        self.assertIsNone(virgin_plan(CFG,only_g1.raw(),only_g1.physically_blank))
        self.assertIsNone(rotate_plan(CFG,only_g1.raw(),only_g1.physically_blank))
        self.counts["virgin/init cut and representative fault rows"]=n

    def test_03_record_append_cuts_and_ff_ambiguity(self):
        n=0
        for key,value in ((1,VALUES[1]),(2,VALUES[2]),(3,b"123456789")):
            m=initialized()
            plan=live_append_plan(CFG,m.raw(),key,value,proof=m.physically_blank)
            self.assertIsNotNone(plan)
            for label,image in all_cuts(CFG,m,plan):
                with self.subTest(key=key,label=label):
                    state=mount(CFG,image.raw(),image.physically_blank)
                    if state.current:
                        self.assertIn(state.current.latest,({}, {key:value}))
                    else:
                        self.assertIn(state.state,("historical-only","unknown"))
                    self.assertIsNone(live_append_plan(CFG,image.raw(),key,value))
                    n+=1
            end=prefix(CFG,m,plan,len(plan))[0]
            self.assertEqual(mount(CFG,end.raw(),end.physically_blank).current.latest,{key:value})
        # Virgin data and attempted program with no bit changes are equivalent
        # to raw mount, but physical phrase consumption differs.
        m=initialized()
        invisible=deepcopy(m)
        invisible.program(1,HEADER,b"12345678","prefix0")
        self.assertEqual(invisible.raw(),m.raw())
        self.assertEqual(mount(CFG,invisible.raw()),mount(CFG,m.raw()))
        self.assertIsNone(mount(CFG,invisible.raw()).current)
        self.assertIsNone(live_append_plan(CFG,invisible.raw(),2,b"12345678"))
        self.assertIsNone(live_append_plan(CFG,invisible.raw(),2,b"12345678",proof=invisible.physically_blank))
        self.assertIsNotNone(live_append_plan(CFG,m.raw(),2,b"12345678",proof=m.physically_blank))
        with self.assertRaises(ValueError):
            invisible.program(1,HEADER,b"12345678")
        self.counts["append cut and representative fault rows"]=n

    def test_04_gc_all_cuts_source_previous_preserved(self):
        m=with_values()
        plan=rotate_plan(CFG,m.raw(),m.physically_blank)
        self.assertIsNotNone(plan)
        n=0
        for label,image in all_cuts(CFG,m,plan):
            with self.subTest(label=label):
                state=mount(CFG,image.raw(),image.physically_blank)
                self.assertEqual(image.pages[1],m.pages[1])  # source survives every cut
                erase_index=len(plan)-1
                old_erase_possible=(label==f"cut-{len(plan)}" or label.startswith(f"action-{erase_index}-erase-"))
                if not old_erase_possible or label.endswith("-reject"):
                    self.assertEqual(image.pages[0],m.pages[0])
                if state.current:
                    self.assertEqual(state.current.latest,VALUES)
                n+=1
        torn,permits=prefix(CFG,m,plan,len(plan)-1)
        apply(CFG,torn,plan[-1],permits,"partial_readable")
        self.assertFalse(torn.unreadable)
        self.assertIsNone(mount(CFG,torn.raw(),torn.physically_blank).current)
        self.assertIsNone(rotate_plan(CFG,torn.raw(),torn.physically_blank))
        end=prefix(CFG,m,plan,len(plan))[0]
        self.assertEqual(mount(CFG,end.raw(),end.physically_blank).current.latest,VALUES)
        self.assertTrue(blank(end.raw()[0]))
        self.counts["GC cut and representative fault rows"]=n

    def test_05_erase_requires_cold_revalidation_and_exact_target(self):
        m=with_values()
        plan=rotate_plan(CFG,m.raw(),m.physically_blank)
        published,permits=prefix(CFG,m,plan,len(plan)-2)
        self.assertEqual(mount(CFG,published.raw()).state,"retire-pending")
        for a in (plan[-1],Action("erase",1,retire=2),Action("erase",2,retire=2)):
            snapshot=published.raw()
            with self.assertRaises(ValueError):
                apply(CFG,published,a,set())
            self.assertEqual(published.raw(),snapshot)
        apply(CFG,published,plan[-2],permits)
        for wrong in (Action("erase",1,retire=2),Action("erase",2,retire=2)):
            with self.assertRaises(ValueError):
                apply(CFG,published,wrong,permits)
        apply(CFG,published,plan[-1],permits)
        self.assertFalse(permits)
        self.assertEqual(mount(CFG,published.raw(),published.physically_blank).state,"current")

    def test_06_corrupt_committed_vs_confirmed_incomplete(self):
        m=initialized()
        plan=live_append_plan(CFG,m.raw(),2,VALUES[2],proof=m.physically_blank)
        partial=prefix(CFG,m,plan,len(plan)-1)[0]
        self.assertIsNone(mount(CFG,partial.raw()).current)
        state=mount(CFG,partial.raw(),partial.physically_blank)
        self.assertEqual(state.current.latest,{})
        self.assertTrue(state.current.closed_tail)
        committed=prefix(CFG,m,plan,len(plan))[0]
        for offset in (HEADER,FIRST_SLOT,FIRST_SLOT+8,60,TAIL+60):
            bad=mutate(committed,1,offset,1)
            self.assertIsNone(mount(CFG,bad.raw(),bad.physically_blank).current)
        self.assertEqual(mount(CFG,committed.raw(),committed.physically_blank).current.latest,{2:VALUES[2]})

    def test_07_retired_slot_unknown_and_chain_binding(self):
        m=with_values()
        plan=rotate_plan(CFG,m.raw(),m.physically_blank)
        m=prefix(CFG,m,plan,len(plan))[0]
        plan=rotate_plan(CFG,m.raw(),m.physically_blank)
        m=prefix(CFG,m,plan,len(plan))[0]
        state=mount(CFG,m.raw(),m.physically_blank)
        self.assertEqual(state.current.ident.gen,4)
        retired=state.current.ident.retire
        unknown=deepcopy(m)
        unknown.unreadable.add(retired)
        answer=mount(CFG,unknown.raw(),unknown.physically_blank)
        self.assertIsNone(answer.current)
        self.assertEqual(answer.state,"historical-only")
        self.assertEqual(answer.historical.ident.gen,4)
        self.assertIsNone(rotate_plan(CFG,unknown.raw(),unknown.physically_blank))
        self.assertIsNone(live_append_plan(CFG,unknown.raw(),1,b"abc",proof=unknown.physically_blank))

    def test_08_duplicate_generation_and_unexpected_append(self):
        m=Medium()
        m=install(CFG,m,Identity(0,1),{})
        m=install(CFG,m,Identity(1,1),{})
        self.assertEqual(mount(CFG,m.raw(),m.physically_blank).state,"unknown")
        source=with_values()
        plan=rotate_plan(CFG,source.raw(),source.physically_blank)
        published,_=prefix(CFG,source,plan,len(plan)-2)
        latest=mount(CFG,published.raw()).current
        # Force a well-formed appended REC2 before old retirement; this is
        # deliberately not a normal public plan.
        injected=records_plan(CFG,latest.ident,[(1,b"abc")],latest.entries,latest.data_end)
        wrong=prefix(CFG,published,injected,len(injected))[0]
        self.assertIsNone(mount(CFG,wrong.raw(),wrong.physically_blank).current)
        with self.assertRaises(ValueError):
            apply(CFG,wrong,plan[-2],set())

    def test_09_capacity_exact_and_max_generation(self):
        cfg=Config(((1,416),))
        value=b"A"*416
        self.assertTrue(cfg.admissible())
        self.assertEqual(usage([(1,value),(1,value)]),MAX_USED)
        m=initialized(cfg)
        for _ in range(2):
            plan=live_append_plan(cfg,m.raw(),1,value,proof=m.physically_blank)
            self.assertIsNotNone(plan)
            m=prefix(cfg,m,plan,len(plan))[0]
        self.assertEqual(mount(cfg,m.raw(),m.physically_blank).current.latest,{1:value})
        self.assertIsNone(live_append_plan(cfg,m.raw(),1,value,proof=m.physically_blank))
        self.assertIsNotNone(rotate_plan(cfg,m.raw(),m.physically_blank,pending=(1,value)))
        # A superficially valid 848-byte record fits physically but cannot
        # sustain its worst next write. Only synthesize it as bad config input.
        invalid=Config(((1,848),))
        self.assertFalse(invalid.admissible())
        m=Medium()
        before=m.raw()
        self.assertIsNone(virgin_plan(invalid,m.raw(),m.physically_blank))
        self.assertEqual(m.raw(),before)
        m=install(invalid,m,Identity(0,1),{})
        m=install(invalid,m,Identity(1,2,0,1),{})
        v=b"A"*848
        bad_plan=records_plan(invalid,Identity(1,2,0,1),[(1,v)])
        m=prefix(invalid,m,bad_plan,len(bad_plan))[0]
        before=m.raw()
        self.assertEqual(mount(invalid,m.raw(),m.physically_blank).state,"invalid-config")
        self.assertIsNone(rotate_plan(invalid,m.raw(),m.physically_blank,pending=(1,v)))
        self.assertIsNone(live_append_plan(invalid,m.raw(),1,v,proof=m.physically_blank))
        self.assertEqual(m.raw(),before)
        m=Medium()
        m=install(CFG,m,Identity(0,MAX_GEN-1,2,MAX_GEN-2,1,MAX_GEN-3),{})
        m=install(CFG,m,Identity(1,MAX_GEN,0,MAX_GEN-1,2,MAX_GEN-2),{})
        self.assertEqual(mount(CFG,m.raw(),m.physically_blank).current.ident.gen,MAX_GEN)
        self.assertIsNone(rotate_plan(CFG,m.raw(),m.physically_blank))
        with self.assertRaises(ValueError):
            header_bytes(CFG,Identity(1,MAX_GEN+1,0,MAX_GEN,2,MAX_GEN-1),{})

    def test_10_configuration_and_checkpoint_mismatch(self):
        m=with_values()
        self.assertIsNone(mount(Config(((1,3),(2,8),(4,9))),m.raw(),m.physically_blank).current)
        bad=install(CFG,m,Identity(2,3,1,2,0,1),{1:b"abc",2:VALUES[2]})
        self.assertIsNone(mount(CFG,bad.raw(),bad.physically_blank).current)
        wrong=install(CFG,m,Identity(2,3,0,2,1,1),VALUES)
        self.assertIsNone(mount(CFG,wrong.raw(),wrong.physically_blank).current)

    def test_11_hidden_later_rec_and_physical_blank(self):
        cfg=Config(((1,256),(2,8)))
        self.assertTrue(cfg.admissible())
        m=initialized(cfg)
        ident=Identity(1,2,0,1)
        for i in range(20):
            plan=live_append_plan(cfg,m.raw(),2,b"abcdefgh",proof=m.physically_blank)
            m=prefix(cfg,m,plan,len(plan))[0]
        cur=mount(cfg,m.raw(),m.physically_blank).current
        next_slot=FIRST_SLOT-16*cur.entries
        self.assertEqual((cur.data_end,next_slot),(224,624))
        # Adversarial malformed history: a later valid commit is hidden in
        # the large alleged orphan. No attempted normal plan writes this.
        m.program(1,next_slot,pack("<HHHH",1,256,224,1))
        m.program(1,224,b"abcdefgh")
        later=464
        desc=pack("<HHHH",2,8,224,1)
        m.program(1,later,desc)
        m.program(1,later+8,record_commit(cfg,ident,later,desc,b"abcdefgh"))
        self.assertIsNone(mount(cfg,m.raw(),m.physically_blank).current)
        self.assertIsNone(rotate_plan(cfg,m.raw(),m.physically_blank))
        # A known raw-FF spare is not permission to program if hidden phrase
        # consumption invalidates independent physical proof.
        m=initialized()
        invisible=deepcopy(m)
        invisible.program(2,0,b"12345678","prefix0")
        self.assertEqual(invisible.raw(),m.raw())
        self.assertIsNone(mount(CFG,invisible.raw(),invisible.physically_blank).current)
        self.assertIsNone(rotate_plan(CFG,invisible.raw(),invisible.physically_blank))
        # Both exact PREPARED headers but an invisible consumed seal.
        plan=rotate_plan(CFG,m.raw(),m.physically_blank)
        stage=prefix(CFG,m,plan,12)[0]  # six prepare phrases per mirror
        self.assertEqual(mount(CFG,stage.raw(),stage.physically_blank).state,"precommit-pending")
        self.assertIsNone(mount(CFG,stage.raw()).current)
        stage.program(2,56,b"12345678","prefix0")
        self.assertIsNone(mount(CFG,stage.raw(),stage.physically_blank).current)
        self.assertIsNone(rotate_plan(CFG,stage.raw(),stage.physically_blank))

    def test_12_beyond_contract_undetectable_complete_append_loss(self):
        # An entire ACKed record can only be made physically blank here by
        # invoking an out-of-contract destructive fault, not a normal erase.
        old=initialized()
        plan=live_append_plan(CFG,old.raw(),2,VALUES[2],old.physically_blank)
        acked=prefix(CFG,old,plan,len(plan))[0]
        self.assertEqual(mount(CFG,acked.raw(),acked.physically_blank).current.latest,{2:VALUES[2]})
        lost=deepcopy(acked)
        for a in plan:
            lost.pages[a.zone][a.offset:a.offset+8]=FF*8
            lost.used[a.zone].remove(a.offset)
        self.assertEqual(lost.raw(),old.raw())
        self.assertEqual(lost.used,old.used)
        self.assertEqual(mount(CFG,lost.raw(),lost.physically_blank),
                         mount(CFG,old.raw(),old.physically_blank))
        self.assertEqual(mount(CFG,lost.raw(),lost.physically_blank).current.latest,{})
        # Without an independent post-append witness, detection of total
        # record disappearance is not a property of this format.

    def test_13_invalid_config_rejected_before_encoding(self):
        cases=(Config(((65536,8),)),Config(((1,65536),)),Config(((1,0),)),
               Config(((1,8),(1,8))),Config(((2,8),(1,8))),Config(layout=-1),
               Config(layout=1<<32),Config(()))
        for cfg in cases:
            m=Medium()
            with self.subTest(cfg=cfg):
                before=m.raw()
                self.assertEqual(mount(cfg,m.raw(),m.physically_blank).state,"invalid-config")
                self.assertIsNone(virgin_plan(cfg,m.raw(),m.physically_blank))
                self.assertIsNone(rotate_plan(cfg,m.raw(),m.physically_blank))
                self.assertIsNone(live_append_plan(cfg,m.raw(),1,b"abc",m.physically_blank))
                self.assertEqual(m.raw(),before)
        self.counts["invalid configuration rejects"]=len(cases)

    @classmethod
    def tearDownClass(cls):
        for name,value in cls.counts.items():
            print(f"{name}: {value}")


if __name__=="__main__":
    unittest.main(verbosity=2)
