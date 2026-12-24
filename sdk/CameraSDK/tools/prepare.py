"""Stage a private x64 Aravis developer bundle. Only the bootstrap uses the existing lab cache."""
from argparse import ArgumentParser
from pathlib import Path
import os
import shutil

ROOT = Path(__file__).resolve().parents[1]
STAGE = ROOT / '.deps' / 'aravis'
DLLS = ('libaravis-0.8-0', 'libgio-2.0-0', 'libglib-2.0-0', 'libgobject-2.0-0',
        'libgmodule-2.0-0', 'libusb-1.0', 'libxml2-16', 'libintl-8', 'libpcre2-8-0',
        'libiconv-2', 'libffi-8', 'libz-1', 'zlib1')


def prepare(aravis, support):
    (STAGE/'bin').mkdir(exist_ok=True, parents=True)
    for name in DLLS:
        filename=name+'.dll'
        src=next((d/'bin'/filename for d in [aravis,support] if (d/'bin'/filename).is_file()),None)
        if src is None:
            raise FileNotFoundError(f'{filename} was not found. Supply --aravis and --support UCRT64 roots.')
        shutil.copy2(src,STAGE/'bin'/filename)
    for part in ('include/aravis-0.8','include/glib-2.0','lib/glib-2.0/include','include/libxml2'):
        shutil.copytree(aravis/part, STAGE/part, dirs_exist_ok=True)
    for root,parts in [(aravis,('glib2','libusb','libxml2')),(support,('libiconv','gettext-runtime','zlib','libffi','pcre2'))]:
        for name in parts:
            src=root/'share/licenses'/name
            if src.exists():
                shutil.copytree(src,STAGE/'licenses'/name,dirs_exist_ok=True)
    shutil.copy2(aravis/'include/aravis-0.8/arvapi.h',STAGE/'licenses'/'Aravis-header.txt')
    print('Private dependency bundle:',STAGE)


if __name__=='__main__':
    parser=ArgumentParser(description=__doc__)
    parser.add_argument('--aravis',type=Path,default=ROOT.parents[1]/'simulation/VirtualCameraLab/build/ucrt64')
    parser.add_argument('--support',type=Path,default=Path(os.environ.get('WEBOTS_HOME') or ROOT.parents[1]/'Webots')/'msys64/ucrt64')
    args=parser.parse_args()
    prepare(args.aravis,args.support)
