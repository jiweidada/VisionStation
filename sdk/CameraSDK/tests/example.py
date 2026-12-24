"""Validate an independently rebuilt sample and the packaged Windows shortcut."""
import argparse
import csv
import re
import subprocess
from pathlib import Path
from PIL import Image
from fixture import camera, call, client_env

def verify():
    parser=argparse.ArgumentParser()
    parser.add_argument('verify',type=Path,help='Consumer test directory printed by tools/package.py')
    args=parser.parse_args()
    run=args.verify.resolve()
    sample=run/'app/Release/CameraSample.exe'
    sdk=run/'standalone'
    ip='127.0.0.1'
    with camera(serial='VS-DEMO',host=ip,test=True,slot=6) as (d,_):
        (d/'save-next').touch()
        result=call(run,[sample,'shot',ip,'from-cpp.bmp'],'cpp.log')
        timestamp=re.search(r'timestamp_ns=(\d+)',result).group(1)
        previous=set((sdk/'captures').glob('*.bmp'))
        (d/'save-next').touch()
        proc=subprocess.run(['cmd.exe','/d','/c','TakePhoto.cmd'],cwd=sdk,env=client_env(),
                            capture_output=True,input=b'\r\n',timeout=30)
        (run/'shortcut.log').write_bytes(proc.stdout+proc.stderr)
        proc.check_returncode()
        saved,=set((sdk/'captures').glob('*.bmp'))-previous
    with (d/'frames.csv').open(newline='') as f:
        frames=list(csv.DictReader(f))
    assert len(frames)==2 and frames[0]['simulation_ns']==timestamp
    for ref,file in zip(frames,[run/'from-cpp.bmp',saved]):
        data=(d/f"source-{ref['simulation_ns']}.bgra").read_bytes()
        with Image.open(file) as image:
            assert image.size==(1280,800)
            assert image.tobytes()==Image.frombytes('RGB',image.size,data,'raw','BGRX').tobytes()
        print('PASS BMP equals sensor',file)
    (run/'example-scene.txt').write_text(str(d))

if __name__=='__main__':
    verify()
