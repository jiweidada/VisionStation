"""Launch our packaged GUI with a clean DLL search path and close its own window normally."""
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import subprocess
import time
import uuid
import zipfile

root=Path(__file__).resolve().parents[1]
archive=root/'CameraViewer-1.0.0-win64.zip'
dest=root/'build'/('package-'+uuid.uuid4().hex[:8])
with zipfile.ZipFile(archive) as z:
    assert z.testzip() is None
    assert 'CameraViewer.exe' in z.namelist() and 'ViewerTests.exe' not in z.namelist()
    for name in z.namelist():
        assert z.read(name)==(root/'dist'/name).read_bytes()
    z.extractall(dest)
env={k:os.environ[k] for k in ('SystemRoot','SystemDrive','USERPROFILE','TEMP','TMP','APPDATA','LOCALAPPDATA')}
windows=Path(env['SystemRoot'])
env.update(PATH=os.pathsep.join([str(windows/'System32'),str(windows)]))
ui=ctypes.windll.user32
ui.GetWindowTextW.argtypes=[wintypes.HWND,wintypes.LPWSTR,ctypes.c_int]
ui.GetWindowThreadProcessId.argtypes=[wintypes.HWND,ctypes.POINTER(wintypes.DWORD)]
ui.PostMessageW.argtypes=[wintypes.HWND,wintypes.UINT,wintypes.WPARAM,wintypes.LPARAM]
startup=subprocess.STARTUPINFO()
startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
startup.wShowWindow=subprocess.SW_HIDE
with subprocess.Popen([dest/'CameraViewer.exe'],env=env,cwd=dest,startupinfo=startup) as app:
    try:
        own=[]
        @ctypes.WINFUNCTYPE(wintypes.BOOL,wintypes.HWND,wintypes.LPARAM)
        def match(hwnd,_):
            pid=wintypes.DWORD()
            ui.GetWindowThreadProcessId(hwnd,ctypes.byref(pid))
            if pid.value==app.pid:
                title=ctypes.create_unicode_buffer(256)
                ui.GetWindowTextW(hwnd,title,len(title))
                if title.value.startswith('CameraViewer') and '工业相机调试' in title.value:
                    own.append(hwnd)
            return True
        deadline=time.monotonic()+20
        while not own and time.monotonic()<deadline and app.poll() is None:
            ui.EnumWindows(match,0)
            time.sleep(.08)
        if not own:
            raise RuntimeError('Viewer main window not found, process exit '+str(app.poll()))
        time.sleep(1.2)
        pid=wintypes.DWORD()
        ui.GetWindowThreadProcessId(own[0],ctypes.byref(pid))
        if app.poll() is not None or pid.value!=app.pid or not ui.PostMessageW(own[0],0x0010,0,0):
            raise RuntimeError('Packaged viewer did not remain available')
        if app.wait(timeout=15)!=0:
            raise RuntimeError('Nonzero application exit')
    finally:
        if app.poll() is None:
            app.terminate()
            app.wait(timeout=10)
result=dict(package=archive.name,bytes=archive.stat().st_size,
            sha256=hashlib.sha256(archive.read_bytes()).hexdigest(),started=True,exit_code=0)
(dest/'smoke.json').write_text(json.dumps(result,indent=2))
print('PASS',dest,result)
