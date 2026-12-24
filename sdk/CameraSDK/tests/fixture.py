"""Integration fixtures. Only these tests use the Webots simulation."""
from datetime import datetime
from pathlib import Path
import os
import shutil
import subprocess
import sys
import uuid

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT.parents[1]/'simulation/VirtualCameraLab'))
from run import camera, check_host

def stage(label,src='build/tests/Release'):
    run=ROOT/'build'/(label+'-'+datetime.now().strftime('%Y%m%d-%H%M%S')+'-'+uuid.uuid4().hex[:6])
    run.mkdir(parents=True)
    for pattern in ('*.dll','*.exe'):
        for f in (ROOT/src).glob(pattern):
            shutil.copy2(f,run/f.name)
    print('Report directory:',run,flush=True)
    return run

# No lab, Python, Qt, compiler or developer DLL directories in the client's search path.
def client_env():
    windows=os.environ['SystemRoot']
    return dict(SystemRoot=windows, SystemDrive=os.environ['SystemDrive'], TEMP=os.environ['TEMP'],
                TMP=os.environ['TMP'], USERPROFILE=os.environ['USERPROFILE'],
                PATH=os.pathsep.join([windows+'\\System32',windows]))

def call(folder,args,log='sdk.log',timeout=180):
    with (folder/log).open('wb') as out:
        result=subprocess.run(args,cwd=folder,env=client_env(),stdout=out,
                              stderr=subprocess.STDOUT,timeout=timeout)
    text=(folder/log).read_text(errors='replace')
    print(text[-1000:],flush=True)
    result.check_returncode()
    return text
