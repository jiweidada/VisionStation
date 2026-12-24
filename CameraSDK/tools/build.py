"""Build an installed SDK and verify it from an independent C++ project."""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import sys

root=Path(__file__).resolve().parents[1]

def cmake():
    cmd=shutil.which('cmake')
    if cmd:
        return Path(cmd)
    vswhere=Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
    where=subprocess.check_output([vswhere,'-latest','-products','*','-requires',
              'Microsoft.VisualStudio.Component.VC.Tools.x86.x64','-property','installationPath',
              '-utf8']).decode('utf8').strip()
    return Path(where)/'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'


def build(consumer=True):
    exe=cmake()
    prefix=root/'dist'
    def run(*args):
        subprocess.run([exe,*args],cwd=root,check=True)
    if not (root/'.deps/aravis/include/aravis-0.8/arv.h').exists():
        subprocess.run([sys.executable,root/'tools/prepare.py'],check=True)
    binary=root/'build/msvc'
    run('-S',root,'-B',binary,'-G','Visual Studio 17 2022','-A','x64',
        '-DPython3_EXECUTABLE='+sys.executable)
    run('--build',binary,'--config','Release','--parallel','4')
    run('--install',binary,'--config','Release','--prefix',prefix)
    if consumer:
        for src,name in [(prefix/'examples','example'),(root/'tests','tests')]:
            dest=root/'build'/name
            run('-S',src,'-B',dest,'-G','Visual Studio 17 2022','-A','x64',
                '-DCameraSDK_DIR='+str(prefix/'lib/cmake/CameraSDK'))
            run('--build',dest,'--config','Release','--parallel','4')
        shutil.copy2(root/'build/example/Release/CameraSample.exe',prefix/'bin/CameraSample.exe')
        subprocess.run([root/'build/tests/Release/CameraTests.exe','offline'],cwd=root,check=True)


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--library-only',action='store_true')
    build(not parser.parse_args().library_only)
