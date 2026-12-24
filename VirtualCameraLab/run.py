"""Launch a private copy of the SOIC-16 world. No changes to the PLC project or system PATH."""
import argparse
import ipaddress
from contextlib import contextmanager
from datetime import datetime
import os
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import sys
import time
import uuid

from features import write_description
from catalog import DEFAULT_MODEL, MODELS
from paths import OUT, ENV, BIN, PROJECT, LAB, SDK

HOST = '127.0.0.1'
DEFAULT_SERIAL = MODELS[DEFAULT_MODEL].serial

def find_devices(address='127.255.255.255'):
    if address!='127.255.255.255':
        check_host(address)
    found={}
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind((HOST,0))
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, int(address=='127.255.255.255'))
        s.sendto(struct.pack('!BBHHH',0x42,1,2,0,0xffff), (address,3956))
        deadline=time.monotonic()+.5
        while time.monotonic()<deadline:
            s.settimeout(max(.001,deadline-time.monotonic()))
            try:
                data,(host,port)=s.recvfrom(512)
            except socket.timeout:
                break
            if port!=3956 or len(data)!=256 or struct.unpack('!HHHH',data[:8])!=(0,3,248,0xffff):
                continue
            if socket.inet_ntoa(data[44:48])!=host or not ipaddress.IPv4Address(host).is_loopback:
                continue
            def string(offset,size):
                return data[8+offset:8+offset+size].split(b'\0')[0].decode('ascii','replace')
            found[host]=(string(72,32), string(104,32), string(216,16))
            if host==address:
                break
    return found

def discover(broadcast=False,host=HOST):
    check_host(host)
    found=find_devices('127.255.255.255' if broadcast else host)
    if host not in found:
        raise RuntimeError('No GVCP discovery reply from '+host)
    return found[host]

def stage(scene, serial, slot, test, host, tray, model):
    (scene/'worlds').mkdir(parents=True)
    camera = scene/'controllers/VirtualCamera'
    camera.mkdir(parents=True)
    shutil.copy2(OUT/'VirtualCamera.exe',camera)
    write_description(camera/'camera.xml',model)
    model.write_device(camera/'camera.ini')
    for dll in (SDK/'bin').glob('*.dll'):
        shutil.copy2(dll,camera/dll.name)
    for dll in ('libgcc_s_seh-1.dll','libstdc++-6.dll','libwinpthread-1.dll'):
        shutil.copy2(BIN/'cpp'/dll,camera/dll)
    for dll in ('libintl-8.dll','libpcre2-8-0.dll','libffi-8.dll','libz-1.dll','libiconv-2.dll'):
        shutil.copy2(BIN/dll,camera/dll)
    for mesh in ('diffuser.obj','light_housing.obj'):
        local = Path('meshes/pocket_tray') / mesh
        (scene/local).parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(PROJECT/local,scene/local)
    text = (PROJECT/'worlds/soic16_line.wbt').read_text(encoding='utf-8')
    proto = Path(os.path.relpath(LAB/'ElectronicsTray',scene/'worlds')).as_posix() + '/'
    if text.count('controller "ElectronicsLine"') != 1 or '../../ElectronicsTray/' not in text:
        raise ValueError('Unexpected scene layout')
    text = text.replace('../../ElectronicsTray/',proto).replace('controller "ElectronicsLine"','controller "VirtualCamera"')
    # Swap the two tray inserts in the copied world. The controller always positions
    # the first carrier. Keep the original insert identifiers for inspection.
    if tray!='A':
        inserts={m[1]:m[0] for m in re.finditer(r'DEF INSERT_([A-F]) Soic16ScanTray \{[^{}]*\}',text)}
        if set(inserts)!=set('ABCDEF'):
            raise ValueError('Unexpected SOIC-16 tray definitions')
        text=text.replace(inserts['A'],'__TRAY_A__').replace(inserts[tray],inserts['A']).replace('__TRAY_A__',inserts[tray])
    def sensor(match):
        block=match[0]
        for field,value in zip(('width','height'),model.sensor):
            block,n=re.subn(r'\b'+field+r'\s+\d+',f'{field} {value}',block)
            if n!=1: raise ValueError(f'Unexpected Webots camera {field}')
        block,n=re.subn(r'\bfieldOfView\s+([0-9.]+)',
                        lambda m: 'fieldOfView '+str(model.fov(float(m[1]))),block)
        if n!=1: raise ValueError('Missing fieldOfView')
        return block
    text,n=re.subn(r'DEF TOP_CAMERA Camera \{[^{}]*\}',sensor,text)
    if n!=1: raise ValueError('Expected one top camera')
    text = re.sub(r'  title "SOIC-16 .*?"',f'  title "VisionStation | {model.brand} {model.identity} | simulation"',text)
    text = re.sub(r'  info \[ "XY scan .*?" \]','  info [ "Standalone camera. Left/Right: select slot." ]',text)
    mode = 'test' if test else 'serve'
    args = f' "{host}" "{serial}" "{slot}" "{mode}"'
    text, changed = re.subn(r'(controllerArgs \[ "soic16"[^\]]+)\]',lambda m: m[1]+args+' ]',text)
    if changed != 1:
        raise ValueError('Expected a single SOIC-16 controller')
    world = scene/'worlds/virtual_camera.wbt'
    world.write_text(text,encoding='utf-8')
    shutil.copyfile(PROJECT/'worlds/.soic16_line.wbproj',scene/'worlds/.virtual_camera.wbproj')
    return world

def check_host(host):
    ip = ipaddress.IPv4Address(host)
    if not ip.is_loopback or (int(ip) & 255) in (0,255):
        raise ValueError('Specify a local loopback address such as 127.0.0.1')

def choose_model():
    profiles=list(MODELS.values())
    print('请选择虚拟工业相机的参考型号。回车保留第一阶段的通用相机。')
    for i,profile in enumerate(profiles):
        w,h=profile.output
        print(f'  {i}   {profile.brand:14} {profile.name:17} {w} x {h}    {profile.formats[0]}')
    while True:
        option=input('输入编号，或按 Q 退出 > ').strip()
        if option.lower()=='q':
            raise SystemExit(0)
        if not option:
            return DEFAULT_MODEL
        if option in [str(i) for i in range(len(profiles))]:
            return profiles[int(option)].name
        print('编号无效，请重新输入。')

@contextmanager
def camera(serial=None,slot=1,visible=False,test=False,host=HOST,tray='A',model=DEFAULT_MODEL):
    profile=MODELS[model]
    if serial is None:
        serial=profile.serial
    check_host(host)
    if tray not in tuple('ABCDEF'):
        raise ValueError('Choose tray A through F')
    if not re.fullmatch(r'[a-zA-Z0-9_-]{1,15}',serial) or not 1 <= slot <= 16:
        raise ValueError('Serial requires 1..15 letters, digits, hyphens or underscores; slot must be 1..16')
    if not (OUT/'VirtualCamera.exe').is_file():
        raise RuntimeError('Build first: python build.py')
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as check:
        check.setsockopt(socket.SOL_SOCKET,socket.SO_EXCLUSIVEADDRUSE,1)
        check.bind((host,3956))
    with socket.socket() as check:
        check.bind((HOST,0))
        port=check.getsockname()[1]
    scene = OUT/(datetime.now().strftime('run-%Y%m%d-%H%M%S-')+uuid.uuid4().hex[:6])
    world = stage(scene,serial,slot,test,host,tray,profile)
    print('Output:',scene,flush=True)
    cmd=[BIN/'webots.exe','--batch','--mode='+('fast' if test else 'realtime'),
         '--stdout','--stderr',f'--port={port}']
    startup=subprocess.STARTUPINFO()
    if not visible:
        cmd.append('--minimize')
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
    with (scene/'webots.log').open('w') as log:
        sim=subprocess.Popen([*cmd,world],cwd=scene,stdout=log,stderr=log,
                             creationflags=subprocess.CREATE_NO_WINDOW,startupinfo=startup)
        try:
            deadline=time.monotonic()+60
            while not (scene/'ready').exists():
                if (scene/'error.txt').exists():
                    raise RuntimeError((scene/'error.txt').read_text())
                if sim.poll() is not None or time.monotonic()>deadline:
                    raise RuntimeError('Webots camera startup failed, see '+str(scene/'webots.log'))
                time.sleep(.1)
            device=discover(host=host)
            if device!=('VisionStation',profile.identity,serial):
                raise RuntimeError('Unexpected device '+repr(device))
            print('GVCP ready:',device,host,flush=True)
            yield scene,sim
        finally:
            (scene/'done').touch()
            try:
                sim.wait(timeout=12)
            except subprocess.TimeoutExpired:
                # A paused simulator cannot consume the stop marker. Restrict to our own process.
                if sim.poll() is None:
                    subprocess.run(['taskkill.exe','/PID',str(sim.pid),'/T','/F'],
                                   creationflags=subprocess.CREATE_NO_WINDOW,check=False)
                sim.wait(timeout=10)
                raise RuntimeError('Webots did not consume the stop marker')

def tool(scene,cmd,timeout=45,logfile=None):
    res=subprocess.run(cmd,cwd=scene,env=ENV,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
    (scene/(logfile or Path(cmd[0]).stem+'.log')).write_bytes(res.stdout)
    text=res.stdout.decode('utf8',errors='replace').replace('\r\n','\n')
    print(text.encode(sys.stdout.encoding or 'utf8','replace').decode(sys.stdout.encoding or 'utf8'),flush=True)
    res.check_returncode()
    return text

def vendor_test(scene,host=HOST):
    if host==HOST:
        print('GVCP loopback broadcast:',discover(True),flush=True)
    tool(scene,[SDK/'bin/arv-tool-0.8.exe','-a',host,'control','DeviceVendorName','DeviceModelName',
                'DeviceSerialNumber','Width','Height','ExposureTime','Gain','PixelFormat','AcquisitionFrameRate'])
    output=tool(scene,[SDK/'bin/arv-camera-test-0.8.exe','-n',host,'-i','8192','-j','never',
                       '-a','-m','500','--duration=5'])
    stats={k:int(v) for k,v in re.findall(r'^(n_\w+)\s*=\s*(\d+)',output,re.M)}
    if stats.get('n_completed_buffers',0)<1 or any(stats.get(k)!=0 for k in
        ('n_failures','n_timeouts','n_missing_packets','n_missing_frames','n_underruns')):
        raise RuntimeError('Aravis reported a stream failure, see '+str(scene))
    return output

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial',help='Override the selected profile serial')
    selection=parser.add_mutually_exclusive_group()
    selection.add_argument('--model',default=DEFAULT_MODEL,choices=list(MODELS))
    selection.add_argument('--choose',action='store_true',help='Choose a camera profile interactively')
    parser.add_argument('--models',action='store_true',help='List available profiles without launching Webots')
    parser.add_argument('--address',default=HOST,help='Local IPv4 loopback address')
    parser.add_argument('--list',action='store_true',help='List running devices by loopback broadcast')
    parser.add_argument('--tray',default='A',choices=list('ABCDEF'))
    parser.add_argument('--slot',type=int,default=1)
    parser.add_argument('--visible',action='store_true',help='Show the Webots world and allow tray movement')
    parser.add_argument('--hidden',dest='visible',action='store_false',help=argparse.SUPPRESS)
    parser.set_defaults(visible=False)
    parser.add_argument('--duration',type=int,default=0,help='Stop after N seconds. Default: run until Ctrl+C')
    parser.add_argument('--vendor-test',action='store_true',help='Run Aravis tools, then stop')
    args=parser.parse_args()
    if args.models:
        for p in MODELS.values():
            print(f'{p.brand:14} {p.name:17} {p.output[0]}x{p.output[1]}  {p.rated_fps:5} Hz  '+', '.join(p.formats))
        raise SystemExit(0)
    if args.list:
        devices=find_devices()
        for host,device in sorted(devices.items()):
            print(host,*device)
        if not devices:
            print('No local camera replied')
        raise SystemExit(0)
    if args.duration<0:
        parser.error('duration must be non-negative')
    try:
        if args.choose:
            args.model=choose_model()
        with camera(args.serial,args.slot,args.visible,args.vendor_test,args.address,args.tray,args.model) as (scene,sim):
            if args.vendor_test:
                vendor_test(scene,args.address)
            else:
                print(f'Ready for a client at {args.address}. Ctrl+C to stop.',flush=True)
                start=time.monotonic()
                while sim.poll() is None and (not args.duration or time.monotonic()-start<args.duration):
                    time.sleep(.2)
                if sim.poll() not in (0,None) or (scene/'error.txt').exists():
                    raise RuntimeError('Camera stopped unexpectedly, check '+str(scene))
    except KeyboardInterrupt:
        print('Stopped')
