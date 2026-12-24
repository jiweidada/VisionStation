"""Build using just the installed CameraSDK package and Qt, then test and stage the app."""
from pathlib import Path
from argparse import ArgumentParser
import os
import subprocess
import shutil
import zipfile

root=Path(__file__).resolve().parents[1]
build=root/'build'
binary=build/'msvc'
release=binary/'Release'

def cmake():
    found=shutil.which('cmake')
    if found:
        return Path(found)
    where=Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
    vs=subprocess.check_output([where,'-latest','-products','*','-requires',
        'Microsoft.VisualStudio.Component.VC.Tools.x86.x64','-property','installationPath','-utf8'])
    return Path(vs.decode().strip())/'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'

def configure(qt,sdk):
    subprocess.run([cmake(),'-S',root,'-B',binary,'-G','Visual Studio 17 2022','-A','x64',
        '-DQt6_DIR='+str(qt/'lib/cmake/Qt6'),'-DCameraSDK_DIR='+str(sdk/'lib/cmake/CameraSDK'),
        '-DBUILD_TESTING=ON'],check=True)

def copy(source,folder):
    folder.mkdir(exist_ok=True,parents=True)
    dest=folder/source.name
    if not dest.exists() or source.read_bytes()!=dest.read_bytes():
        shutil.copy2(source,dest)

def deploy(qt,sdk):
    # Minimal Qt Widgets runtime. No QML, web engine or IDE dependencies.
    dist=root/'dist'
    for folder in (release,dist):
        for lib in ['Core','Gui','Widgets','Concurrent']+(['Test'] if folder==release else []):
            copy(qt/f'bin/Qt6{lib}.dll',folder)
        for name in ['windows','offscreen']:
            copy(qt/f'plugins/platforms/q{name}.dll',folder/'platforms')
        for dep in (sdk/'bin').glob('*.dll'):
            copy(dep,folder)
    copy(release/'CameraViewer.exe',dist)
    copy(root/'README.md',dist)
    if (sdk/'licenses').exists():
        shutil.copytree(sdk/'licenses',dist/'licenses'/'SDK',dirs_exist_ok=True)
    for lic in (qt.parent/'Src/qtbase/LICENSES').glob('*GPL*'):
        if lic.is_file():
            copy(lic,dist/'licenses'/'Qt')
    return dist

def package(dist):
    archive=root/'CameraViewer-1.0.0-win64.zip'
    with zipfile.ZipFile(archive,'w',zipfile.ZIP_DEFLATED) as z:
        for f in sorted(dist.rglob('*')):
            if f.is_file() and (f.parent==dist and f.suffix in ['.dll','.exe','.md']
                               or f.relative_to(dist).parts[0] in ['platforms','licenses']):
                z.write(f,f.relative_to(dist))
    print('Packaged',archive)

if __name__=='__main__':
    parser=ArgumentParser()
    parser.add_argument('--qt',type=Path,default=os.environ.get('QT_ROOT','D:/Qt6/6.5.3/msvc2019_64'))
    parser.add_argument('--sdk',type=Path,default=root.parents[1]/'sdk/CameraSDK/dist')
    parser.add_argument('--package',action='store_true')
    args=parser.parse_args()
    configure(args.qt.resolve(),args.sdk.resolve())
    subprocess.run([cmake(),'--build',binary,'--config','Release','--parallel','4'],check=True)
    dist=deploy(args.qt,args.sdk)
    subprocess.run([cmake().with_name('ctest.exe'),'--test-dir',binary,'-C','Release',
                    '--output-on-failure'],check=True)
    if args.package:
        package(dist)
