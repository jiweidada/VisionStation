"""Click real Qt widgets with an isolated Webots world. Only the test harness imports the lab."""
import argparse
import csv
from datetime import datetime
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import uuid

from PIL import Image
import numpy as np

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT.parents[1]/'simulation/VirtualCameraLab'))
from catalog import MODELS, DEFAULT_MODEL
from run import camera
from capture import demosaic_rg

def stage():
    dest=ROOT/'build'/('test-'+datetime.now().strftime('%Y%m%d-%H%M%S-')+uuid.uuid4().hex[:6])
    dest.mkdir()
    qt=ROOT/'build/msvc/Release'
    for f in qt.glob('*.dll'):
        shutil.copy2(f,dest/f.name)
    shutil.copy2(qt/'ViewerTests.exe',dest/'ViewerTests.exe')
    shutil.copytree(qt/'platforms',dest/'platforms')
    print('Report',dest,flush=True)
    return dest

def environment(folder,scene,profile,ip):
    env={k:os.environ[k] for k in ('SystemRoot','SystemDrive','USERPROFILE','TEMP','TMP','APPDATA','LOCALAPPDATA')}
    windows=Path(env['SystemRoot'])
    env.update(PATH=os.pathsep.join([str(windows/'System32'),str(windows)]),
               QT_QPA_PLATFORM='windows',QT_SCALE_FACTOR='1',VIEWER_RESULT=str(folder),
               VIEWER_SCENE=str(scene),VIEWER_IP=ip,VIEWER_SERIAL=profile.serial,
               VIEWER_GAIN=str(profile.gain_max_db))
    return env

def caller(run,folder,env,case):
    with (folder/'stderr.log').open('wb') as log:
        return subprocess.Popen([run/'ViewerTests.exe',case,'-o','ui.log,txt'],cwd=folder,
                                env=env,stdout=log,stderr=subprocess.STDOUT)

def finish(client,folder):
    try:
        code=client.wait(timeout=90)
    finally:
        if client.poll() is None:
            client.terminate()
            client.wait(timeout=15)
    output=(folder/'ui.log').read_text(encoding='utf8',errors='replace')
    if code or '0 failed' not in output:
        raise RuntimeError(f'ViewerTests exit {code} '+output[-1600:])
    print(output.split('Totals:')[-1].splitlines()[0],flush=True)

def verify(folder,scene,model):
    files=sorted(folder.glob('*/frame.json'))
    assert len(files)==2
    with (scene/'frames.csv').open(newline='') as f:
        frames=list(csv.DictReader(f))
    timestamps={r['simulation_ns']:r for r in frames}
    assert len(timestamps)==len(frames)
    assert all(r['sent']=='1' for r in frames)
    formats=[]
    for i,path in enumerate(files):
        meta=json.loads(path.read_text(encoding='utf-8'))
        stamp=meta['deviceTimeNs']
        sample=timestamps[stamp]
        fmt=meta['pixelFormat']
        formats.append(fmt)
        w,h=meta['width'],meta['height']
        x,y=meta['x'],meta['y']
        assert (w,h,x,y)==((640,480,40,24) if i else model.output+model.origin)
        assert meta['source']=='trigger' and meta['serial']==model.serial
        assert meta['frameId']==sample['frame']
        assert int(sample['exposure_us'])==meta['exposureUs']==(5000 if i else 10000)
        assert float(sample['gain_db'])==meta['gainDb']==(2 if i else 0)
        raw=(path.parent/'image.raw').read_bytes()
        assert len(raw)==meta['strideBytes']*h==meta['payloadBytes']
        if i==0:
            assert fmt==model.formats[0]
            sensor=np.fromfile(scene/f'source-{stamp}.bgra',np.uint8).reshape(model.sensor[1],model.sensor[0],4)
            b,g,r=(sensor[y:y+h,x:x+w,j] for j in range(3))
            if fmt=='RGB8':
                expected=np.stack([r,g,b],axis=-1)
            elif fmt=='Mono8':
                expected=((r.astype('uint16')*77+g.astype('uint16')*150+b.astype('uint16')*29+128)//256).astype('uint8')
            elif fmt=='BayerRG8':
                expected=g.copy()
                expected[0::2,0::2]=r[0::2,0::2]
                expected[1::2,1::2]=b[1::2,1::2]
            else:
                raise ValueError(fmt)
            assert raw==expected.tobytes()
        if fmt=='RGB8':
            rgb=raw
        else:
            if fmt.endswith('12'):
                words=np.frombuffer(raw,'>u2' if meta['byteOrder']=='big' else '<u2').reshape(h,w)
                pixels=((words.astype(np.uint32)*255+2047)//4095).astype('uint8')
            else:
                pixels=np.frombuffer(raw,'uint8').reshape(h,w)
            rgb=(demosaic_rg(pixels) if fmt.startswith('Bayer') else np.repeat(pixels[:,:,None],3,axis=2)).tobytes()
        with Image.open(path.parent/'image.png') as image:
            assert image.size==(w,h)
            assert image.convert('RGB').tobytes()==rgb
    return dict(model=model.name,serial=model.serial,scene=str(scene),frames=len(frames),
                saved=2,formats=formats,raw_matches_source=True,png_matches_raw=True)

def test(run,case,ip):
    key=case if case in MODELS else DEFAULT_MODEL
    model=MODELS[key]
    folder=run/case
    folder.mkdir()
    with camera(test=True,host=ip,slot=6,model=key) as (scene,_):
        client=caller(run,folder,environment(folder,scene,model,ip),'profile' if case in MODELS else case)
        finish(client,folder)
    if case in MODELS:
        return verify(folder,scene,model)
    with (scene/'frames.csv').open(newline='') as f:
        rows=list(csv.DictReader(f))
    assert [row['request'] for row in rows]==['1','3']
    return dict(scene=str(scene),timeout=1,successful_requests=[1,3])

def wait_marker(client,folder,marker):
    until=time.monotonic()+65
    while not (folder/marker).exists():
        if client.poll() is not None or time.monotonic()>until:
            raise RuntimeError(marker+': '+(folder/'ui.log').read_text(encoding='utf8',errors='replace')[-1200:])
        time.sleep(.08)

def recovery(run,ip,swap):
    folder=run/('swap' if swap else 'recover')
    folder.mkdir()
    client=None
    try:
        with camera(test=True,host=ip,serial='VS-VIEWER') as (scene,_):
            env=environment(folder,scene,MODELS[DEFAULT_MODEL],ip)
            if swap: env.update(VIEWER_SWAP='1')
            client=caller(run,folder,env,'recover')
            wait_marker(client,folder,'ready')
        wait_marker(client,folder,'lost')
        if swap:
            with camera(test=True,host=ip,serial='VS-OTHER') as (other,_):
                wait_marker(client,folder,'refused')
            assert 'OPEN port=' not in (other/'camera.log').read_text()
        with camera(test=True,host=ip,serial='VS-VIEWER') as (restored,_):
            (folder/'retry').touch()
            finish(client,folder)
        with (restored/'frames.csv').open(newline='') as f:
            rows=list(csv.DictReader(f))
        assert rows and all(row['exposure_us']=='3800' and float(row['gain_db'])==3 for row in rows)
        return dict(original=str(scene),restored=str(restored),rejected_swap=swap,automatic=not swap)
    finally:
        if client and client.poll() is None:
            client.terminate()
            client.wait(timeout=10)

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    cases=list(MODELS)+['timeout','recover','swap']
    parser.add_argument('--case',action='append',choices=cases)
    parser.add_argument('--address',default='127.0.0.1')
    parser.add_argument('--fail-fast',action='store_true')
    args=parser.parse_args()
    run=stage()
    results={}
    for case in args.case or cases:
        print('Testing',case,flush=True)
        try:
            if case in ['recover','swap']:
                results[case]=recovery(run,args.address,case=='swap')
            else:
                results[case]=test(run,case,args.address)
            print('PASS',case,flush=True)
        except Exception as exc:
            import traceback
            traceback.print_exc()
            results[case]=dict(error=repr(exc))
            if args.fail_fast: raise
        finally:
            (run/'results.json').write_text(json.dumps(results,ensure_ascii=False,indent=2),encoding='utf-8')
    failed=[k for k,r in results.items() if 'error' in r]
    if failed: raise SystemExit('Failed: '+', '.join(failed))
    print('PASS',len(results),'live tests')
