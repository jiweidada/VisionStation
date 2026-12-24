"""Webots + CameraSDK + StationController. Use the acceptance build of ElectronicsLine."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import socket
import sqlite3
import struct
import sys
import uuid

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT.parents[1] / 'simulation/ProductionLine/controllers/ElectronicsLine/tests'))
from verify_line import BIN, PRODUCTS, Client, hidden, stage, wait_for


def port():
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        return probe.getsockname()[1]


def mark_slots(world):
    # Separate red and green targets on the copied carrier. The production world stays untouched.
    targets = ''
    for y, rgb in [(0.02160, '1 0 0'), (0.00720, '0 1 0')]:
        targets += f'''Pose {{ translation 0.00505 {y} 0.008 children [
          Shape {{ appearance PBRAppearance {{ baseColor {rgb} emissiveColor {rgb} metalness 0 roughness 1 }}
              geometry Box {{ size 0.0007 0.0007 0.0001 }} }} ] }}
        '''
    text = world.read_text('utf-8')
    assert text.count('DEF INSERT_A ') == 1
    world.write_text(text.replace('DEF INSERT_A ', targets + 'DEF INSERT_A '), encoding='utf-8')


def verify_hold(scene, plc_port, capture):
    before = sorted(capture.rglob('slot_*.png'))
    assert len(before) == 4 and not (capture / 'tray_001').exists(), before
    stamp = int((scene/'delayed').read_text())
    client = Client(plc_port)
    try:
        r = client.read(35)
        assert r[4:7] == (1, 0, 10) and r[32:] == (4, 7, 5) and not r[0] and not r[27], r
        batch = r[1] << 16 | r[2]
        for number, ticket, timestamp in [(batch, 0x105, stamp+1), (batch, 0x106, stamp),
                                           (batch, 0x205, stamp), (batch ^ 1, 0x105, stamp)]:
            assert client.query(struct.pack('>BHHBHIHQ', 16, 0, 8, 16, 6, number, ticket, timestamp)) == b'\x90\x03'
        assert client.read(35) == r
    finally:
        client.socket.close()
    if (scene/'test.db').exists():
        with sqlite3.connect(scene/'test.db') as db:
            assert db.execute("SELECT status FROM batches").fetchone()[0] == "INTERRUPTED"
            assert db.execute("SELECT count(*) FROM station_events WHERE event_type='SLOT_SAVED'").fetchone()[0] == 4
            assert db.execute("SELECT count(*) FROM trays").fetchone()[0] == 0
            assert db.execute("SELECT count(*) FROM alarms WHERE code='CAMERA_TIMEOUT'").fetchone()[0] == 1
    return {p.name: p.read_bytes() for p in before}


def check_images(scene, capture, args, capacity, before):
    rows = [json.loads(line) for line in (scene/'frames.jsonl').read_text('utf-8').splitlines()]
    assert len(rows) == args.count * capacity
    expected = []
    last = 0
    for index, row in enumerate(rows):
        seq, i = divmod(index, capacity)
        assert (row['sequence'], row['slot'], row['carrier']) == (seq+1, i+1, seq+1)
        stamp = int(row['deviceTimeNs'])
        assert stamp > last
        last = stamp
        expected.append((i+1, stamp))
        path = capture/f'tray_{seq+1:03}'/f'slot_{i+1:02}.png'
        data = path.read_bytes()
        assert hashlib.sha256(data).hexdigest() == row['sha256']
        if path.name in before and seq == 0:
            assert data == before[path.name]
        raw = (scene/f'source-{stamp}.bgra').read_bytes()
        size = (row['width'], row['height'])
        source = Image.frombytes('RGB', size, raw, 'raw', 'BGRX')
        with Image.open(path) as result:
            assert result.size == size and result.convert('RGB').tobytes() == source.tobytes(), path
        if args.delay and seq == 0 and i in (4,5):
            color = source.getpixel((size[0]//2, size[1]//2))
            assert color[i-4] > color[5-i] + 80, color
    output = (scene/'handshake.log').read_text('utf-8')
    for event in ('SLOT_SAMPLE', 'SLOT_ACK'):
        actual = [(int(i),int(t)) for i,t in re.findall(event + r' (\d+) (\d+)', output)]
        if args.fail_event and event=='SLOT_SAMPLE':
            i, t = actual.pop(4)
            assert i==5 and expected[3][1]<t<expected[4][1]
        assert actual == expected, (event, actual, expected)
    assert not list((scene/'plc-only').rglob('*.png'))
    assert not list(capture.glob('*.collecting'))
    if args.delay:
        assert int((scene/'late-rejected').read_text()) == expected[4][1]
        assert int((scene/'delayed').read_text()) not in {t for i,t in expected}
    print('PASS', args.product, 'frames',len(rows),'verdicts',args.count,'late',args.delay,flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--product',choices=PRODUCTS,default='soic16')
    parser.add_argument('--count',type=int,choices=range(1,7),default=1)
    parser.add_argument('--delay', action='store_true')
    parser.add_argument('--tamper', action='store_true')
    parser.add_argument('--fail-event', action='store_true', help='Reject slot 5 metadata in the temporary SQLite database')
    parser.add_argument('--missing-camera', action='store_true', help='Verify camera preflight before opening a batch')
    parser.add_argument('--build', type=Path,default=ROOT/'build/sdk-line')
    parser.add_argument('--controller',type=Path,default=ROOT/'build/camera-line/ElectronicsLine.exe')
    args = parser.parse_args()
    if not __debug__ or (args.delay and args.product!='soic16') or (args.tamper and not args.delay):
        parser.error('Enable assertions. The delay scenario requires soic16 and --tamper requires --delay.')
    runner = (args.build/'CameraLineTest.exe').resolve(strict=True)
    scene = ROOT/'build'/('slot-'+args.product+'-'+uuid.uuid4().hex[:8])
    print(scene,flush=True)
    code, capacity = PRODUCTS[args.product]
    if args.fail_event and (capacity<5 or args.delay or 'VISION_MYSQL_TEST_CONFIG' in os.environ):
        parser.error('Use an isolated SQLite run with at least five slots and no delay.')
    if args.fail_event:
        scene.mkdir()
        (scene/'fail-event').touch()
    stage(scene, args.product, args.controller.resolve(strict=True))
    world = scene/'worlds/test.wbt'
    if args.delay:
        mark_slots(world)
        (scene/'delay-five').touch()
    plc_port = port()
    env = dict(os.environ, VISION_PLC_PORT=str(plc_port), VISION_LEGACY_CAPTURE='0',
               VISION_LINE_CAMERA_IP=f'127.0.0.{100+code}', VISION_SLOT_TEST=str(scene))
    env.pop('ELECTRONICS_LINE_CHECK',None)
    sim = hidden([BIN/'webots.exe','--batch','--mode=fast','--minimize','--stdout','--stderr',
                  f'--port={port()}',world], scene, dict(env,VISION_CAPTURE_ROOT=str(scene/'plc-only')), 'webots',scene)
    def ready():
        try:
            conn = Client(plc_port)
        except OSError:
            return False
        try:
            return conn.read(35)[11] == 4
        finally:
            conn.socket.close()
    def run(key, name, expected):
        process = hidden([runner,scene,args.product,str(args.count),key],runner.parent,
                         dict(env,VISION_CAPTURE_ROOT=str(scene/'captures')),name,scene)
        status = process.wait(timeout=240)
        log = (scene/(name+'.log')).read_text('utf-8',errors='replace')
        print(log[-500:],flush=True)
        assert status == expected, (name, status, scene)
        return (scene/'state.txt').read_text('utf-8').splitlines()
    before = {}
    try:
        wait_for(ready,60)
        if args.missing_camera:
            missing = scene/'preflight'
            missing.mkdir()
            no_camera = dict(env,VISION_LINE_CAMERA_IP='127.0.0.245',VISION_CAPTURE_ROOT=str(missing/'captures'))
            no_camera.pop('VISION_MYSQL_TEST_CONFIG',None)
            probe = hidden([runner,missing,args.product,'1','start'],runner.parent,no_camera,'probe',missing)
            assert probe.wait(timeout=40) == 3
            client = Client(plc_port)
            try:
                assert client.read(35)[1:6] == (0,0,0,0,0)
            finally:
                client.socket.close()
            with sqlite3.connect(missing/'test.db') as db:
                assert db.execute("SELECT count(*) FROM alarms WHERE code='CAMERA_SDK'").fetchone()[0] == 1
            print('PASS missing camera, no PLC movement',flush=True)
        key, folder = run('start','station',10 if args.delay else 3 if args.fail_event else 0)
        capture = Path(folder)
        if args.fail_event:
            client = Client(plc_port)
            try:
                r = client.read(35)
                assert r[32:] == (4,7,5) and not r[0] and not r[27],r
            finally:
                client.socket.close()
            assert len(list(capture.rglob('slot_*.png'))) == 5 and not (capture/'tray_001').exists()
            with sqlite3.connect(scene/'test.db') as db:
                assert db.execute("SELECT count(*) FROM station_events WHERE event_type='SLOT_SAVED'").fetchone()[0] == 4
                assert db.execute("SELECT count(*) FROM trays").fetchone()[0] == 0
                db.execute('DROP TRIGGER fail_photo')
            print('PASS slot 5 DB failure, no ACK or verdict', flush=True)
            run(key,'resumed',0)
        if args.delay:
            before = verify_hold(scene, plc_port, capture)
            if args.tamper:
                photo = capture/'tray_001.collecting/slot_02.png'
                photo.write_bytes(before['slot_01.png'])
                run(key,'tamper',10)
                assert not (scene/'late-rejected').exists()
                photo.write_bytes(before[photo.name])
            run(key,'resumed',0)
    finally:
        (scene/'done').touch()
        sim.wait(timeout=25)
    check_images(scene,capture,args,capacity,before)


if __name__=='__main__':
    main()
