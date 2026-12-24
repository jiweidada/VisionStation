"""Verify every catalogue entry with external GigE Vision clients in isolated Webots worlds."""
import argparse
import csv
import json
import re
from datetime import datetime
import subprocess
import uuid

import numpy as np

from accept import Control, check
from capture import preview
from catalog import MODELS, DEFAULT_MODEL, PFNC
from paths import OUT, SDK, ENV
from run import camera, discover, HOST, tool, vendor_test

def verify_registers(host,p):
    c=Control(host)
    tx=c.exchange
    try:
        tx(0xa00,2)
        expected=(*p.output,*p.origin,PFNC[p.formats[0]])
        check(tuple(tx(a) for a in range(0x2000,0x2014,4))==expected,'wrong defaults')
        # Standard exposure endpoints are inclusive. Out-of-range writes must not change them.
        lo,hi=p.exposure_us
        for valid,invalid in [(lo,lo-1),(hi,hi+1)]:
            tx(0x2014,valid)
            tx(0x2014,invalid,0x8002)
            check(tx(0x2014)==valid,'exposure changed after rejected write')
        tx(0x2014,10000)
        minimum=int(1_000_000/p.rated_fps)
        tx(0x201c,minimum)
        tx(0x201c,minimum-1,0x8002)
        check(tx(0x201c)==minimum,'frame period range')
        tx(0x201c,200000)
        tx(0x2008,0)
        tx(0x200c,0)
        for addr,limit in zip((0x2000,0x2004),p.sensor):
            tx(addr,limit)
            tx(addr,limit+p.increment,0x8002)
            check(tx(addr)==limit,'sensor limits')
        tx(0x2000,320)
        tx(0x2004,240)
        tx(0x2008,96)
        tx(0x200c,64)
        if p.increment==2:
            tx(0x2008,95,0x8002)
            tx(0x2004,239,0x8002)
        for a,v in zip((0x2008,0x200c,0x2000,0x2004),p.origin+p.output):
            tx(a,v)
        for fmt,code in PFNC.items():
            if fmt not in p.formats:
                tx(0x2010,code,0x8002)
                continue
            tx(0x2010,code)
            limit=p.limit(fmt)*p.gain_units_per_db
            check(tx(0x2030)==limit,'dynamic gain ceiling')
            tx(0x2018,limit)
            tx(0x2018,limit+1,0x8002)
            check(tx(0x2018)==limit,'gain changed after rejected write')
            for other in p.formats:
                if p.limit(other)<p.limit(fmt):
                    tx(0x2010,PFNC[other],0x8002)
                    check(tx(0x2010)==code,'incompatible mode accepted')
            tx(0x2018,0)
        tx(0x2010,PFNC[p.formats[0]])
        tx(0xa00,0)
    finally:
        c.close()


def compare(scene,folder,p,fmt,order='big'):
    meta=json.loads((folder/'frame.json').read_text())
    w,h=p.output
    x,y=p.origin
    check([meta[k] for k in ('width','height','x','y','pixel_format','pfnc')]==
          [w,h,x,y,fmt,PFNC[fmt]],'incorrect transmitted geometry/format')
    check(meta['byte_order']==order,'wrong GevSCPSBigEndian after stream setup')
    ts=(folder/'received.raw.time').read_text().strip()
    source=scene/f'source-{ts}.bgra'
    full=np.fromfile(source,np.uint8).reshape(p.sensor[1],p.sensor[0],4)
    b,g,r=(full[y:y+h,x:x+w,i] for i in range(3))
    if fmt=='RGB8':
        ref=np.stack((r,g,b),axis=-1)
    elif fmt.startswith('Mono'):
        ref=((r.astype('uint16')*77+g.astype('uint16')*150+b.astype('uint16')*29+128)//256).astype(np.uint8)
    else:
        ref=g.copy()
        ref[0::2,0::2]=r[0::2,0::2]
        ref[1::2,1::2]=b[1::2,1::2]
    if fmt.endswith(('10','12')):
        top=(1<<int(fmt[-2:]))-1
        ref=np.rint(ref.astype(float)*(top/255.)).astype('>u2' if order=='big' else '<u2')
    data=(folder/'received.raw').read_bytes()
    check(len(data)==meta['payload']==ref.nbytes,'payload size')
    check(data==ref.tobytes(),f'{fmt} payload differs from source, timestamp={ts}')
    preview(folder)
    return len(data)


def verify_little_endian(scene,host,p):
    fmt=next(f for f in p.formats if f.endswith('12'))
    folder=scene/'little-endian'
    folder.mkdir()
    c=Control(host)
    try:
        c.exchange(0xa00,2)
        c.exchange(0xd04,8192)
        c.exchange(0xa00,0)
    finally:
        c.close()
    (scene/'save-next').touch()
    tool(folder,[OUT/'CameraProbe.exe','--shot',host,'10000','0',fmt])
    compare(scene,folder,p,fmt,'little')
    print('PASS little-endian',fmt,flush=True)


def test_gain(scene,host,p):
    folder=scene/'gain20'
    folder.mkdir()
    ret=subprocess.run([OUT/'CameraProbe.exe','--shot',host,'500','20'],cwd=folder,env=ENV,
                       capture_output=True,timeout=30)
    log=ret.stdout+ret.stderr
    (folder/'result.log').write_bytes(log)
    supported=p.limit(p.formats[0])>=20
    if supported:
        check(ret.returncode==0 and b'gain_db=20' in log,log.decode(errors='replace'))
        preview(folder)
    else:
        check(ret.returncode!=0 and b'gain out of range' in log and not (folder/'received.raw').exists(),
              '20 dB should have been rejected')
    ctrl=Control(host)
    try:
        check(ctrl.exchange(0x2018)==(20*p.gain_units_per_db if supported else 0),'gain raw readback')
    finally:
        ctrl.close()
    return 'accepted' if supported else 'rejected'


def test_model(p,count,host):
    with camera(model=p.name,slot=6,host=host,test=True) as (d,sim):
        check(discover(True,host)==('VisionStation',p.identity,p.serial),'wrong discovery fields')
        verify_registers(host,p)
        stats=vendor_test(d,host)
        preview_frames=int(re.search(r'n_completed_buffers\s*=\s*(\d+)',stats)[1])
        limits=tool(d,[SDK/'bin/arv-tool-0.8.exe','-a',host,'control','ReferenceBrand','ReferenceModel',
                       'SensorWidth','SensorHeight','OffsetX','OffsetY','GainUnitsPerDb','GainRaw',
                       'RatedFrameRate','PixelPitchUm'],logfile='features.log')
        check('ReferenceBrand = '+p.brand in limits and 'ReferenceModel = '+p.name in limits,
              'reference identity')
        measured={}
        for i,fmt in enumerate(p.formats):
            folder=d/fmt
            folder.mkdir()
            (d/'save-next').touch()
            tool(folder,[OUT/'CameraProbe.exe','--shot',host,'10000','0',fmt if i else 'auto',
                         str(1 if i else count)],timeout=45+count*2)
            measured[fmt]=compare(d,folder,p,fmt)
            print(f'PASS {fmt} {measured[fmt]} bytes identical to sensor conversion',flush=True)
        verify_little_endian(d,host,p)
        outcome=test_gain(d,host,p)
    with (d/'frames.csv').open(newline='') as f:
        frames=list(csv.DictReader(f))
    by_time={r['simulation_ns']:r for r in frames}
    check(len(by_time)==len(frames),'duplicate image timestamp')
    for i,fmt in enumerate(p.formats):
        with (d/fmt/'shot.csv').open(newline='') as f:
            shots=list(csv.DictReader(f))
        check(len(shots)==(1 if i else count),'incorrect trigger count')
        for shot in shots:
            data=by_time[shot['simulation_ns']]
            check(data['frame']==shot['frame'] and data['sent']=='1' and
                  int(data['capture_latency_us'])>0,'frame/sample mismatch')
    events=(d/'camera.log').read_text()
    check('SENSOR_TIMEOUT' not in events and 'SEND_ERROR' not in events and 'STOP requests' in events,events)
    report=dict(model=p.name,serial=p.serial,scene=d.name,output=p.output,origin=p.origin,
                default=p.formats[0],formats_checked=measured,stream_frames=preview_frames,
                matched_triggers=count,gain_20_db=outcome,missing_packets=0,byte_orders=['big','little'])
    (d/'profile-result.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    return report


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--model',choices=[m for m in MODELS if m!=DEFAULT_MODEL],action='append')
    parser.add_argument('--count',type=int,default=100)
    parser.add_argument('--address',default=HOST)
    args=parser.parse_args()
    if not 1<=args.count<=10000: parser.error('count must be 1..10000')
    path=OUT/(datetime.now().strftime('profiles-%Y%m%d-%H%M%S-')+uuid.uuid4().hex[:6]+'.json')
    summary={}
    print('Profile summary:',path,flush=True)
    for key in args.model or [k for k in MODELS if k!=DEFAULT_MODEL]:
        print('Testing',key,flush=True)
        try:
            summary[key]=test_model(MODELS[key],args.count,args.address)
        except Exception as exc:
            import traceback
            traceback.print_exc()
            summary[key]=dict(error=str(exc))
        path.write_text(json.dumps(summary,indent=2),encoding='utf-8')
    failed=[k for k,v in summary.items() if 'error' in v]
    if failed:
        raise SystemExit('Failed: '+', '.join(failed))
    print('PASS',len(summary),'profiles')
