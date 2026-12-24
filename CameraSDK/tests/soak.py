"""Ten-minute preview run using only the installed C++ example."""
import argparse
import csv
import json
import re
from fixture import stage, camera, call

def main(ip,seconds):
    run=stage('soak','dist/bin')
    app=run/'CameraSample.exe'
    with camera(test=True,slot=6,host=ip) as (d,_):
        call(run,[app,'list',ip],'list.log')
        call(run,[app,'shot',ip,'capture.bmp'],'shot.log')
        text=call(run,[app,'preview',ip,str(seconds)],'preview.log',seconds+45)
    values=dict(re.findall(r'([a-z]+)=([\d.]+)',text.splitlines()[-1]))
    with (d/'frames.csv').open(newline='') as source:
        frames=list(csv.DictReader(source))
    assert 4.8<=float(values['fps'])<=5.2 and float(values['seconds'])>=seconds
    assert len(frames)>=int(values['frames'])+1 and all(f['sent']=='1' for f in frames)
    assert all(int(a['simulation_ns'])<int(b['simulation_ns']) for a,b in zip(frames,frames[1:]))
    assert all(int(values[k])==0 for k in ('failed','missing','underruns','bad','stale','timeouts'))
    values.update(scene=str(d),device_frames=len(frames))
    (run/'soak.json').write_text(json.dumps(values,indent=2))
    print('PASS preview',values,flush=True)

if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('--address',default='127.0.0.2')
    cli.add_argument('--seconds',type=int,default=600)
    args=cli.parse_args()
    main(args.address,args.seconds)
