"""Exercise the real GigE client through missing frames, shutdown and device replacement."""
import argparse
import csv
import json
import subprocess
import time
from fixture import camera, stage, call, client_env

def wait_marker(p,run,file,seconds=45):
    until=time.monotonic()+seconds
    while not (run/file).exists():
        if p.poll() is not None or time.monotonic()>until:
            raise RuntimeError(f'Waiting for {file}: '+(run/'recovery.log').read_text(errors='replace'))
        time.sleep(.04)

def test_faults(run,ip):
    with camera(serial='VS-FAULT',test=True,host=ip) as (d,_):
        call(d,[run/'CameraTests.exe','faults',ip])
    with (d/'frames.csv').open(newline='') as f:
        frames=list(csv.DictReader(f))
    # Request 3 timed out. It must not be delivered to the next caller.
    assert [r['request'] for r in frames]==['1','2','4']
    assert frames[-1]['simulation_ns']==(d/'recovered.time').read_text()
    return str(d)

def test_recovery(run,ip):
    with (run/'recovery.log').open('wb') as stream:
        client=None
        try:
            with camera(serial='VS-RECOVER',host=ip,test=True,slot=5) as (original,_):
                client=subprocess.Popen([run/'CameraTests.exe','recover',ip],cwd=run,
                                        env=client_env(),stdout=stream,stderr=subprocess.STDOUT)
                wait_marker(client,run,'ready')
            (run/'unplugged').touch()
            wait_marker(client,run,'lost')
            with camera(serial='VS-OTHER',host=ip,test=True,slot=6) as (other,_):
                (run/'changed').touch()
                wait_marker(client,run,'rejected')
            assert 'OPEN port=' not in (other/'camera.log').read_text()
            (run/'restoring').touch()
            with camera(serial='VS-RECOVER',host=ip,test=True,slot=5) as (restored,_):
                rc=client.wait(timeout=40)
                text=(run/'recovery.log').read_text(errors='replace')
                print(text,flush=True)
                assert rc==0 and 'PASS restarted' in text
            with (restored/'frames.csv').open(newline='') as f:
                frames=list(csv.DictReader(f))
            assert len(frames)>=2
            assert all(r['exposure_us']=='3200' and float(r['gain_db'])==3 for r in frames)
            return [str(d) for d in (original,other,restored)]
        finally:
            if client and client.poll() is None:
                client.terminate()
                client.wait(timeout=10)

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('--address',default='127.0.0.3')
    cli.add_argument('--only',choices=['faults','recovery'])
    args=cli.parse_args()
    run=stage('faults')
    report={}
    if args.only!='recovery':
        report['faults']=test_faults(run,args.address)
    if args.only!='faults':
        report['recovery']=test_recovery(run,args.address)
    (run/'faults.json').write_text(json.dumps(report,indent=2))
    print('PASS',', '.join(report))
