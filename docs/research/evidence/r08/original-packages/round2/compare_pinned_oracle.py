#!/usr/bin/env python3
"""Run only with independently built pinned Core/OpenLibm oracle. No pool/network."""
import argparse,csv,hashlib,json,pathlib,struct,subprocess,tempfile
P=pathlib.Path
CORE='bc08108ceccd957c79040dc7fedc1d56d8d47f97'
LIB='9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d'
HEADER='0040002003020100070605040b0a09080f0e0d0c13121110171615141b1a19181f1e1d1c5b5d507845ead90ea4c4caeef4baef7817c0fb2169d20739883e22bb6d8cf8ef0be1697171e3021d06000000'
KATS={0:'18c43a01e1ca2f574b34b80fd1ba1e6523e8ffb3701f73c3127804bfe57649c2',6:'a0cba391e2eda64e067cf2c4f2209370bae8b31ac7ff4cc6cf141ebb25073a15',7:'9e96e181670e3b198f0bfb4c8c6586dd431c9d422628577b575e484f8068a8e7',8:'90f260f1decd6ee5dbf494e8e25dfba16b3db3c13146719499d655f2b58d8fbd',2**32-1:'4195b28c3892661c3bd563d368b4cd141d880921fb7652ae3bcd34f64ea39b61'}
def cmd(*args):
    return subprocess.run([str(x) for x in args],check=True,capture_output=True,text=True,timeout=300).stdout

def pin(path,expected):
    if cmd('git','-C',path,'rev-parse','HEAD').strip()!=expected or cmd('git','-C',path,'status','--porcelain','--untracked-files=all').strip():
        raise RuntimeError(f'wrong or dirty checkout: {path}')
def sha(p):return hashlib.sha256(P(p).read_bytes()).hexdigest()
def payload(p,count):
    raw=P(p).read_bytes()
    if len(raw)!=12+32*count or struct.unpack('<8sI',raw[:12])!=(b'PPWDIG1\0',count):raise RuntimeError('oracle transcript contract')
    return raw[12:]
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--oracle',required=True,type=P);p.add_argument('--exporter',required=True,type=P);p.add_argument('--core',required=True,type=P);p.add_argument('--openlibm',required=True,type=P);p.add_argument('--build-evidence',required=True,type=P,help='actual compiler/link evidence for oracle, retained and reviewed separately');p.add_argument('--corpus',nargs='+',required=True,type=P);p.add_argument('--report',required=True,type=P);a=p.parse_args();pin(a.core,CORE);pin(a.openlibm,LIB)
    if not a.build_evidence.is_file() or not a.build_evidence.stat().st_size:raise RuntimeError('missing link/build evidence')
    oracle=a.oracle.resolve(); exporter=a.exporter.resolve();total=0; rows=[]
    with tempfile.TemporaryDirectory() as td:
        t=P(td);o=t/'oracle.bin';r=t/'ref.bin';h=t/'tiered.bin'
        def compare(header,start,count,expected=None):
            msg=cmd(oracle,'--header-hex',header,'--nonce-start',start,'--nonce-count',count,'--output',o)
            if msg.strip()!=f'PINNED CORE digest oracle: {count} complete 32-byte digests':raise RuntimeError('unexpected oracle summary')
            actual=payload(o,count);cmd(exporter,header,start,count,r,h);ref=r.read_bytes();tier=h.read_bytes()
            if expected is not None and actual.hex()!=expected:raise RuntimeError('fixed KAT failed')
            if len(ref)!=32*count or len(tier)!=32*count:raise RuntimeError('export length')
            for i in range(count):
                z=actual[32*i:32*(i+1)]
                if z!=ref[32*i:32*(i+1)] or z!=tier[32*i:32*(i+1)]:
                    raise RuntimeError(f'digest mismatch header={header} nonce={start+i} oracle={z.hex()} mirror={ref[32*i:32*(i+1)].hex()} tier={tier[32*i:32*(i+1)].hex()}')
            return hashlib.sha256(actual).hexdigest()
        for n,d in KATS.items():compare(HEADER,n,1,d)
        seen=set()
        for f in a.corpus:
            with f.open(newline='') as stream:
                for row in csv.DictReader(stream):
                    header=row['header_nonce_zero'];count=int(row['nonce_count'])
                    if header in seen or count<3:raise RuntimeError('duplicate or invalid corpus')
                    seen.add(header)
                    for start,n in [(0,count-2),(2**32-2,2)]:
                        digest=compare(header,start,n);total+=n;rows.append(dict(header=header,start=start,count=n,sha256=digest))
    result=dict(status='match',scope='pinned checkouts and full transcript parity; build linkage evidence requires separate review',core=CORE,openlibm=LIB,oracle_sha256=sha(oracle),exporter_sha256=sha(exporter),build_evidence_sha256=sha(a.build_evidence),kat=5,nonces=total,segments=rows)
    a.report.write_text(json.dumps(result,indent=2)+'\n');print(f'{total} corpus digests + 5 KAT matched')
if __name__=='__main__':main()
