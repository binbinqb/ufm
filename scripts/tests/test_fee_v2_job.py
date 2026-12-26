"""Host differential and step-budget tests for the FEE V2 read-only job."""
from dataclasses import dataclass
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import test_fee_v2_media_model as oracle

ROOT = Path(__file__).resolve().parents[2]
FEE = ROOT / "src/mid/nvm/fee/v2"
HARNESS = ROOT / "scripts/tests/fee_v2_job.c"
BASE = "e0feba0349ec68df382b332c70cb1d4205952e1c"
FLAGS = ["gcc", "-std=c99", "-pedantic", "-Wall", "-Wextra", "-Werror", "-O0"]


@dataclass(frozen=True)
class Geometry:
    layout: int
    span: int
    offsets: tuple
    lengths: tuple

    def header(self):
        return (struct.pack("<IHHIII",self.layout,self.span,len(self.lengths),*self.offsets)
                + b"".join(struct.pack("<HH",k,n) for k,n in self.lengths))

    def fingerprint(self):
        body = b"CFG2"+struct.pack("<IBII",self.layout,3,1024,131072)
        body += b"".join(struct.pack("<BII",i,off,self.span) for i,off in enumerate(self.offsets))
        body += struct.pack("<H",len(self.lengths))
        body += b"".join(struct.pack("<HH",k,n) for k,n in self.lengths)
        return oracle.crc(body)


GEO = Geometry(oracle.CFG.layout,1024,(0,1024,2048),oracle.CFG.lengths)


def frame(pages, used, unreadable=(), late_unknown=255):
    span=len(pages[0])
    return (b"".join(bytes(p) for p in pages)
            + bytes(int(offset in slots) for slots in used for offset in range(0,span,8))
            + bytes((sum(1<<z for z in unreadable),late_unknown)))


def oracle_frame(media):
    return frame(media.pages,media.used,media.unreadable)


def header_bytes(geo,identity,checkpoint):
    # Independent format fixture extends the fixed 1KiB oracle to configured
    # multi-page geometry. No C serializer, parser or native packing is used.
    zone,generation,parent,parent_gen,retire,retire_gen=identity
    fp=geo.fingerprint()
    keyset=b"SET2"+struct.pack("<IIH",geo.layout,fp,len(geo.lengths))
    for key,length in geo.lengths:
        value=checkpoint.get(key)
        keyset+=struct.pack("<HHB",key,length,int(value is not None))
        if value is not None:
            assert len(value)==length
            keyset+=value
    h=b"FEE2"+struct.pack("<BBBBIIQQQ",2,zone,parent,retire,geo.layout,fp,generation,parent_gen,retire_gen)
    h+=struct.pack("<I",oracle.crc(b"PRE2"+h))+b"PRE2"
    h+=struct.pack("<HHI",len(checkpoint),len(geo.lengths),oracle.crc(keyset))
    h+=struct.pack("<I",oracle.crc(b"SEA2"+h))+b"SEA2"
    assert len(h)==64
    return h


def make_zone(geo,identity,checkpoint,append=()):
    zone,generation,*_=identity
    assert 0<=zone<3
    page=bytearray(b"\xff"*geo.span)
    used=set()
    def put(offset,data):
        assert offset%8==0 and len(data)%8==0
        for i in range(0,len(data),8):
            phrase=data[i:i+8]
            if phrase!=b"\xff"*8:
                assert offset+i not in used
                page[offset+i:offset+i+8]=phrase
                used.add(offset+i)
    h=header_bytes(geo,identity,checkpoint)
    put(0,h)
    put(geo.span-64,h)
    data_end=64
    expected_refs={}
    for i,(key,value) in enumerate(list(sorted(checkpoint.items()))+list(append)):
        assert dict(geo.lengths)[key]==len(value)
        slot=geo.span-80-16*i
        desc=struct.pack("<HHHH",key,len(value),data_end,1)
        payload=value+b"\xff"*(oracle.align8(len(value))-len(value))
        assert slot>=data_end+len(payload)+32
        commit=b"REC2"+struct.pack("<IIBQH",geo.layout,geo.fingerprint(),zone,generation,slot)+desc+value
        put(data_end,payload)
        put(slot,desc+struct.pack("<I",oracle.crc(commit))+b"REC2")
        expected_refs[key]=(data_end,slot)
        data_end+=len(payload)
    return page,used,expected_refs


def older_and_newer(geo,append):
    latest=dict(append)
    old=make_zone(geo,(0,1,255,0,255,0),{})
    previous=make_zone(geo,(1,2,0,1,255,0),{},append)
    current=make_zone(geo,(2,3,1,2,0,1),latest)
    pages=[old[0],previous[0],current[0]]
    used=[old[1],previous[1],current[1]]
    return pages,used,current[2]


class FeeV2Jobs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.tmp=Path(cls.temp.name)
        cls.exe=cls.tmp/"job.exe"
        cls.build(FEE,cls.exe)
        # The old synchronous source is retrieved locally from the exact
        # pre-job commit; a normal clone has it. A shallow archive can run
        # all current/model tests without an external or stale fixture.
        cls.baseline=None
        old=cls.tmp/"baseline"
        old.mkdir()
        names=("fee_v2_format.h","fee_v2_format.c","fee_v2_scan.c")
        source=[]
        for name in names:
            path=f"src/mid/nvm/fee/v2/{name}"
            result=subprocess.run(["git","-c","safe.directory="+ROOT.as_posix(),
                                   "-C",str(ROOT),"show",BASE+":"+path],capture_output=True)
            if result.returncode:
                break
            source.append(result.stdout)
        if len(source)==len(names):
            for name,data in zip(names,source):
                (old/name).write_bytes(data)
            cls.baseline=cls.tmp/"old_sync.exe"
            cls.build(old,cls.baseline,["-DBASELINE_ONLY"])
            print(f"Independent pre-job synchronous baseline: {BASE}")
        else:
            print("Independent previous sync source unavailable (shallow/non-Git checkout); current/model tests still run")

    @classmethod
    def build(cls, source, output, defines=()):
        subprocess.run([*FLAGS,*defines,"-I",str(source),str(HARNESS),
                        str(source/"fee_v2_format.c"),str(source/"fee_v2_scan.c"),"-o",str(output)],
                       cwd=cls.tmp,check=True)

    def run_exe(self,exe,kind,fixture):
        proc=subprocess.run([str(exe),kind,str(fixture)],cwd=self.tmp,
                            capture_output=True,text=True,timeout=240)
        self.assertEqual(proc.returncode,0,(proc.stdout[-2000:],proc.stderr))
        return proc.stdout.splitlines()

    def batch(self,geo,rows):
        rows=list(rows)
        path=self.tmp/"cases.bin"
        path.write_bytes(geo.header()+b"".join(data for _,data in rows))
        actual=self.run_exe(self.exe,"batch",path)
        summary=actual[-1].split()
        self.assertEqual(summary[0],"summary")
        self.assertEqual(int(summary[1]),len(rows))
        self.assertLessEqual(int(summary[3]),64)
        self.assertLessEqual(int(summary[4]),1024)
        if self.baseline is not None:
            old=self.run_exe(self.baseline,"batch",path)
            self.assertEqual(len(old),len(actual))
            for (label,_),a,b in zip(rows,actual[:-1],old[:-1]):
                with self.subTest(baseline=label):
                    self.assertEqual(a,b)
        print(f"FEE03a rows={len(rows)}, max steps={summary[2]}, max read={summary[3]}, max probe={summary[4]}")
        return [row.split() for row in actual[:-1]]

    def test_01_all_model_cut_images(self):
        cfg=oracle.CFG
        init=oracle.Medium()
        plan=oracle.virgin_plan(cfg,init.raw(),init.physically_blank)
        images=[("init:"+label,m) for label,m in oracle.all_cuts(cfg,init,plan)]
        for key,value in ((1,oracle.VALUES[1]),(2,oracle.VALUES[2]),(3,b"123456789")):
            m=oracle.initialized()
            plan=oracle.live_append_plan(cfg,m.raw(),key,value,m.physically_blank)
            images.extend((f"append:{key}:{label}",a) for label,a in oracle.all_cuts(cfg,m,plan))
        m=oracle.with_values()
        plan=oracle.rotate_plan(cfg,m.raw(),m.physically_blank)
        images.extend(("gc:"+label,a) for label,a in oracle.all_cuts(cfg,m,plan))
        actual=self.batch(GEO,[(label,oracle_frame(img)) for label,img in images])
        for (label,img),c in zip(images,actual):
            with self.subTest(model=label):
                m=oracle.mount(cfg,img.raw(),img.physically_blank)
                self.assertEqual(c[2],m.state)
                self.assertEqual(tuple(map(int,c[3:7])),tuple(
                    255 if a is None else a.ident.zone for a in (m.current,m.previous,m.historical,m.retire)))
                refs={}
                if m.current is not None:
                    raw=img.raw()[m.current.ident.zone]
                    for i in range(m.current.entries):
                        slot=oracle.FIRST_SLOT-16*i
                        key,_,off,_=struct.unpack_from("<HHHH",raw,slot)
                        refs[key]=(off,slot)
                self.assertEqual(c[10:],[f"{refs[k][0]}:{refs[k][1]}" if k in refs else "65535:65535"
                                         for k,_ in cfg.lengths])
        print(f"FEE03a independent model cut rows: {len(images)}")

    def test_02_multpage_budget_and_late_unknown(self):
        geo=Geometry(0x11223344,2048,(0x1000,0x6000,0xe000),((1,880),(2,8)))
        pages,used,refs=older_and_newer(geo,[(1,b"A"*880),(2,b"12345678"),(1,b"B"*880)])
        expected=[f"{refs[k][0]}:{refs[k][1]}" for k,_ in geo.lengths]
        rows=self.batch(geo,[("two-page three-zone retirement",frame(pages,used)),
                             ("late page UNKNOWN behind OCCUPIED",frame(pages,used,late_unknown=2))])
        self.assertEqual(rows[0][2],"retire-pending")
        self.assertEqual(rows[0][3:7],["2","1","255","0"])
        self.assertEqual(rows[0][10:],expected)
        self.assertEqual(rows[1][2],"historical-only")
        self.assertEqual(rows[1][3],"255")
        self.assertEqual(rows[1][10:],["65535:65535"]*2)

    def test_03_maximum_zone_geometry_and_key_count(self):
        geo=Geometry(0x11223345,43008,(0,44032,87040),((1,21408),))
        pages,used,refs=older_and_newer(geo,[(1,b"\x35"*21408)])
        rows=self.batch(geo,[("largest-zone full logical payload",frame(pages,used))])
        self.assertEqual(rows[0][2],"retire-pending")
        self.assertEqual(rows[0][10:],[f"{refs[1][0]}:{refs[1][1]}"])
        keys=tuple((i+1,1) for i in range(1784))
        geo=Geometry(0x11223346,43008,(0,44032,87040),keys)
        old=make_zone(geo,(0,1,255,0,255,0),{})
        active=make_zone(geo,(1,2,0,1,255,0),{})
        pages=[old[0],active[0],bytearray(b"\xff"*geo.span)]
        used=[old[1],active[1],set()]
        rows=self.batch(geo,[("largest static key table",frame(pages,used))])
        self.assertEqual(rows[0][2],"current")
        self.assertEqual(rows[0][3],"1")
        self.assertEqual(rows[0][10:],["65535:65535"]*len(keys))

    def test_04_fault_at_every_callback_cancel_at_every_step(self):
        cfg=oracle.CFG
        m=oracle.with_values()
        plan=oracle.rotate_plan(cfg,m.raw(),m.physically_blank)
        m,_=oracle.prefix(cfg,m,plan,len(plan)-2)
        self.assertEqual(oracle.mount(cfg,m.raw(),m.physically_blank).state,"retire-pending")
        p=self.tmp/"faults.bin"
        p.write_bytes(GEO.header()+oracle_frame(m))
        result=self.run_exe(self.exe,"faults",p)
        tag,faults,cancels=result[0].split()
        self.assertEqual(tag,"fault_cancel")
        self.assertGreater(int(faults),0)
        self.assertGreater(int(cancels),0)
        print(f"FEE03a each callback fault={faults}, each step cancellation={cancels}")


if __name__=="__main__":
    unittest.main(verbosity=2)
