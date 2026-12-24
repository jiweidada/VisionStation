"""在项目自己的 build 目录中准备 MSYS2 Aravis，不安装系统驱动。"""
import hashlib
from pathlib import Path
import subprocess
import tarfile
import urllib.request

from paths import ROOT, OUT, WB, BIN, SDK, ENV

# SHA-256 来自 MSYS2 UCRT64 的包页面，版本固定。只解开匹配构建所需的普通文件。
PACKAGES = [
    ('libusb','1.0.30-1','20106e6ff31b4581bb111b28a68b6b79a50dc3e5fc3033944e1c4b3ff8cd812e'),
    ('libxml2','2.15.4-3','e774c85139c004ce9b4085474d6b3450526c718d2e8c555a87e47adc11f376b1'),
    ('glib2','2.90.3-1','4ac92b7196ad96467ce4606133bcc116dc22de52035bba3f1979ed9780105701'),
    ('aravis','0.8.36-1','b8d1a5fa77ce4ee0ca89f92895cead0575eb02980a46e82ad37bfe920831c474')]

def install(name, version, sha):
    import zstandard
    package = OUT / 'packages' / (name + '.tar.zst')
    if not package.exists():
        url = f'https://repo.msys2.org/mingw/ucrt64/mingw-w64-ucrt-x86_64-{name}-{version}-any.pkg.tar.zst'
        with urllib.request.urlopen(url, timeout=90) as download:
            data = download.read()
        if hashlib.sha256(data).hexdigest() != sha:
            raise ValueError('下载包校验失败 ' + name)
        package.write_bytes(data)
    if hashlib.sha256(package.read_bytes()).hexdigest() != sha:
        raise ValueError('缓存包校验失败 ' + name)
    with package.open('rb') as f, zstandard.ZstdDecompressor().stream_reader(f) as dec:
        with tarfile.open(fileobj=dec, mode='r|') as tar:
            for item in tar:
                p = Path(item.name)
                if not item.isfile() or p.is_absolute() or '..' in p.parts or p.parts[0] != 'ucrt64':
                    continue
                target = OUT / p
                if not target.resolve().is_relative_to(SDK.resolve()):
                    raise ValueError(item.name)
                target.parent.mkdir(exist_ok=True, parents=True)
                target.write_bytes(tar.extractfile(item).read())

def build(server):
    inc = SDK / 'include'
    headers = [inc/'aravis-0.8', inc/'glib-2.0', SDK/'lib/glib-2.0/include', inc/'libxml2',
               WB/'include/controller/c']
    libs = [f'-L{SDK}/lib', '-laravis-0.8', '-lgobject-2.0', '-lglib-2.0', '-lgio-2.0', '-lws2_32']
    flags = ['-std=c++17', '-O2', '-Wall', '-Wextra'] + ['-I'+str(p) for p in headers]
    if server:
        simulator = ROOT / 'simulator'
        shared = (simulator / 'device-sources.txt').read_text('utf-8').splitlines()
        sources = [simulator / 'VirtualCamera.cpp', *(simulator / name for name in shared)]
        sources.append(WB/'lib/controller/Controller.dll')
        target = OUT / 'VirtualCamera.exe'
    else:
        sources = [ROOT/'tests/CameraProbe.cpp']
        target = OUT / 'CameraProbe.exe'
    subprocess.run([BIN/'g++.exe', *flags, *sources, *libs, '-o', target], env=ENV, check=True)
    print('Built',target,flush=True)

if __name__ == '__main__':
    import argparse
    args = argparse.ArgumentParser()
    args.add_argument('--only', choices=['client','server'])
    opt = args.parse_args()
    (OUT/'packages').mkdir(parents=True, exist_ok=True)
    if not (SDK/'bin/libaravis-0.8-0.dll').is_file() or not (SDK/'include/aravis-0.8/arv.h').is_file():
        for pkg in PACKAGES:
            install(*pkg)
    if opt.only != 'client':
        build(True)
    if opt.only != 'server':
        build(False)
