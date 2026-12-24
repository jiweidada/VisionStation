"""Package only the installed SDK, then compile a new consumer from the extracted zip."""
from pathlib import Path
import hashlib
import subprocess
import uuid
import zipfile
from build import root, cmake

def package():
    dist=root/'dist'
    binary=dist/'bin'/'CameraSample.exe'
    if not binary.exists():
        raise RuntimeError('Run python tools/build.py first')
    name='CameraSDK-1.0.0-win64'
    dest=root/(name+'.zip')
    with zipfile.ZipFile(dest,'w',zipfile.ZIP_DEFLATED) as archive:
        for item in ['bin','lib','include','licenses','examples','README.md','TakePhoto.cmd']:
            src=dist/item
            if not src.exists():
                raise FileNotFoundError(src)
            for f in (sorted(src.rglob('*')) if src.is_dir() else [src]):
                if f.is_file():
                    archive.write(f,f.relative_to(dist))
    verify=root/'build'/('verify-'+uuid.uuid4().hex[:8])
    prefix=verify/'standalone'
    print('Consumer test:',verify,flush=True)
    with zipfile.ZipFile(dest) as archive:
        archive.extractall(prefix)
    exe=cmake()
    subprocess.run([exe,'-S',prefix/'examples','-B',verify/'app','-G','Visual Studio 17 2022',
                    '-A','x64','-DCMAKE_PREFIX_PATH='+str(prefix)],check=True)
    subprocess.run([exe,'--build',verify/'app','--config','Release'],check=True)
    deployed=verify/'app'/'Release'
    for source in (prefix/'bin').glob('*.dll'):
        if source.read_bytes()!=(deployed/source.name).read_bytes():
            raise RuntimeError('Runtime mismatch: '+source.name)
    print('PASS relocated package',dest,hashlib.sha256(dest.read_bytes()).hexdigest())

if __name__=='__main__':
    package()
