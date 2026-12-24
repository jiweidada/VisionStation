"""Independent 5 FPS continuous acquisition, using the installed Aravis test tool."""
import argparse
import csv
import json
import re
import subprocess
import time
from paths import SDK, ENV
from run import camera, HOST

def soak(seconds):
    with camera(test=True) as (scene,sim):
        command=[SDK/'bin/arv-camera-test-0.8.exe','-n',HOST,'-i','8192','-j','never',
                 '-a','-m','500',f'--duration={seconds}']
        start=time.monotonic()
        output=scene/'continuous.log'
        with output.open('wb') as report:
            subprocess.run(command,cwd=scene,env=ENV,stdout=report,stderr=subprocess.STDOUT,
                           timeout=seconds+40,check=True)
        elapsed=time.monotonic()-start
    raw=output.read_text('utf-8')
    counters={k:int(v) for k,v in re.findall(r'^(n_\w+)\s*=\s*(\d+)',raw,re.M)}
    with (scene/'frames.csv').open(newline='') as f:
        frames=list(csv.DictReader(f))
    checks=('n_failures','n_underruns','n_timeouts','n_missing_frames','n_missing_packets',
            'n_size_mismatch_errors','n_error_packets','n_aborted')
    bad=[k for k in checks if counters.get(k)!=0]
    if counters.get('n_completed_buffers',0) < seconds*5*0.98: bad.append('fps')
    if not frames or any(r['sent']!='1' for r in frames): bad.append('send')
    if any(int(a['simulation_ns'])>=int(b['simulation_ns']) for a,b in zip(frames,frames[1:])):
        bad.append('timestamps')
    if 'SENSOR_TIMEOUT' in (scene/'camera.log').read_text(): bad.append('sensor')
    report=dict(duration=seconds,wall_seconds=round(elapsed,3),frames_sent=len(frames),
                average_fps=round(counters.get('n_completed_buffers',0)/seconds,3),
                failed_checks=bad,**counters)
    summary=json.dumps(report,indent=2)
    print(summary,flush=True)
    (scene/'continuous.json').write_text(summary,encoding='utf-8')
    if bad: raise RuntimeError('Continuous test failed: '+str(bad))
    return scene

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seconds',type=int,default=600)
    args=parser.parse_args()
    if args.seconds < 5: parser.error('Minimum duration is 5 seconds')
    soak(args.seconds)
