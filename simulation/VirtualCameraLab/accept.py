"""Repeatable end-to-end tests on a new Webots copy. No installed camera SDK is needed."""
import argparse
import csv
import json
import socket
import struct
import time

from PIL import Image
from paths import OUT
from run import HOST, DEFAULT_SERIAL, camera, discover, tool


def check(ok,message):
    if not ok:
        raise RuntimeError(message)


class Control:
    """Send individual register operations for cases the high-level Aravis client prevents."""
    def __init__(self,host):
        self.sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        self.sock.bind((HOST,0))
        self.sock.connect((host,3956))
        self.sock.settimeout(2)
        self.request_id=300

    def exchange(self,addr,value=None,expected=0):
        self.request_id+=1
        cmd=0x80 if value is None else 0x82
        body=struct.pack('!I',addr) if value is None else struct.pack('!II',addr,value)
        self.sock.send(struct.pack('!BBHHH',0x42,1,cmd,len(body),self.request_id)+body)
        packet=self.sock.recv(1024)
        status,ack,n,request_id=struct.unpack('!HHHH',packet[:8])
        check((status,ack,n,request_id)==(expected,cmd+1,len(packet)-8,self.request_id),
              f'Control register {addr:#x}: unexpected response {packet.hex()}')
        if value is None:
            return struct.unpack('!I',packet[8:])[0]

    def close(self):
        self.sock.close()


def check_ownership(scene,host):
    a,b=Control(host),Control(host)
    try:
        a.exchange(0xa00,2)
        b.exchange(0xa00,2,0x8006)
        b.exchange(0x2018,6,0x8006)
        a.exchange(0x2018,11,0x8002)
        a.exchange(0x2014,0,0x8002)
        a.exchange(0x2000,1281,0x8002)
        a.exchange(0x2010,0,0x8002)
        a.exchange(0xd04,36,0x8002)
        a.exchange(0x48,0,0x8004)
        a.exchange(0x202c,1,0x800f)
        check(a.exchange(0x2018)==0 and a.exchange(0x2014)==10000 and a.exchange(0x2000)==1280,
              'invalid parameter changed active settings')
        a.exchange(0x938,700)
        a.exchange(0xd18,0x7f000001)
        a.exchange(0xd00,a.sock.getsockname()[1])
        a.exchange(0x2028,1)
        a.exchange(0x2020,1)
        a.exchange(0x2000,100,0x8007)
        # Lose the client during an exposure, before the sensor can supply its frame.
        (scene/'hold-sensor').touch()
        a.exchange(0x202c,1)
        a.exchange(0x202c,1,0x8007)
        a.close()
        deadline=time.monotonic()+3
        while b.exchange(0xa00)!=0:
            check(time.monotonic()<deadline,'ownership was not released after lost heartbeat')
            time.sleep(.08)
        b.exchange(0xa00,2)
        check(all(b.exchange(r)==0 for r in (0x2020,0xd00,0xd18)), 'stale capture or route survived')
        b.exchange(0x2028,0)
        b.exchange(0xa00,0)
        check('RELEASE heartbeat timeout' in (scene/'camera.log').read_text(),'missing timeout event')
        print('PASS exclusive control, ranges, busy trigger, interrupted exposure, heartbeat recovery')
    finally:
        a.close()
        b.close()
        (scene/'hold-sensor').unlink(missing_ok=True)


def pixels(scene):
    for name in ['received.rgb','low-exposure.rgb','gain-6.rgb','region.mono']:
        raw=(scene/name).read_bytes()
        mono=name=='region.mono'
        received=Image.frombytes('L' if mono else 'RGB',(320,240) if mono else (1280,800),raw)
        received.save(scene/(name+'.png'))
        if name not in ('received.rgb','region.mono'):
            continue
        stamp=(scene/(name+'.time')).read_text().strip()
        source=(scene/f'source-{stamp}.bgra').read_bytes()
        original=Image.frombytes('RGB',(1280,800),source,'raw','BGRX')
        original.save(scene/(name+'.source.png'))
        if mono:
            colors=original.crop((96,64,416,304)).getdata()
            expected=bytes((77*r+150*g+29*b+128)>>8 for r,g,b in colors)
        else:
            expected=original.tobytes()
        check(raw==expected,f'{name} does not match sensor at simulation time {stamp}')
        print(f'PASS {name} matched {len(raw)} bytes at {stamp} ns')


def verify(scene, n):
    pixels(scene)
    with (scene/'trigger.csv').open(newline='') as f:
        captures=list(csv.DictReader(f))
    with (scene/'frames.csv').open(newline='') as f:
        frames=list(csv.DictReader(f))
    check(len(captures)==n,'incorrect trigger count')
    reference={r['simulation_ns']:r for r in frames}
    check(len(reference)==len(frames),'duplicate sensor timestamp')
    for i,r in enumerate(captures,1):
        sample=reference[r['simulation_ns']]
        check(int(r['index'])==i and sample['frame']==r['frame'] and int(sample['capture_latency_us'])>0
              and sample['sent']=='1','stale or mismatched sample')
    events=(scene/'camera.log').read_text()
    check(events.count('SENSOR_TIMEOUT')==1 and 'SEND_ERROR' not in events,'fault handling mismatch')
    check('STOP requests=' in events,'missing clean shutdown')
    check(len(frames)==n+11,'unexpected number of images, including those from cancelled requests')
    check('PASS' in (scene/'CameraProbe.log').read_text(encoding='utf-8'),'probe failed')
    report=dict(software_triggers=n,matched_samples=n,total_frames=len(frames),rgb_byte_differences=0,
                mono_byte_differences=0,expected_sensor_timeouts=1,unexpected_frames=0,heartbeat_recovered=True)
    (scene/'acceptance.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print('PASS frame ids, timestamps, no duplicates or unexpected frames, clean shutdown',flush=True)


def functional(host=HOST,count=100):
    if not (OUT/'CameraProbe.exe').is_file():
        raise RuntimeError('Build both programs first with python build.py')
    with camera(slot=6,test=True,host=host) as (scene,sim):
        if host==HOST:
            check(discover(True)==('VisionStation','VS-GIGE-1280',DEFAULT_SERIAL),'loopback broadcast')
            print('PASS directed and loopback broadcast discovery')
        check_ownership(scene,host)
        tool(scene,[OUT/'CameraProbe.exe',host,str(count)],timeout=60+count*2)
    verify(scene,count)
    return scene


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--count',type=int,default=100)
    parser.add_argument('--address',default=HOST)
    args=parser.parse_args()
    if not 1<=args.count<=10000:
        parser.error('expected 1..10000 triggers')
    functional(args.address,args.count)
