"""使用独立的 Webots 世界、独立本地端口和真实 Qt 窗口，核对扫描时序及载盘终点。"""
from pathlib import Path
import argparse
import csv
import json
import os
import re
import socket
import sqlite3
import shutil
import subprocess
import sys
import time
import uuid

CTRL = Path(__file__).resolve().parents[1]
PROJECT = CTRL.parents[1]
SIMULATION = PROJECT.parent
STATION = SIMULATION.parent / "apps/VisionStation"
WEBOTS = Path(os.environ.get("WEBOTS_HOME") or SIMULATION.parent / "Webots").resolve()
BIN = WEBOTS / "msys64/ucrt64/bin"
GUARD = CTRL.parent / "TrayTransfer/tests"
sys.path.insert(0, str(GUARD))
sys.dont_write_bytecode = True
from station_integration import Client

PRODUCTS = {"pico": (1, 2), "charger": (2, 4), "soic16": (3, 16), "lqfp48": (4, 12)}


def hidden(command, cwd, env, name, root):
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    with (root/(name+".log")).open("w") as out, (root/(name+".err")).open("w") as err:
        return subprocess.Popen(command, cwd=cwd, env=env, startupinfo=startup, stdout=out,
                                stderr=err, creationflags=subprocess.CREATE_NO_WINDOW)


def stage(root, key, controller):
    for directory in ["worlds", "controllers/ElectronicsLine", "controllers/TestGuard",
                      "meshes/pocket_tray", "captures"]:
        (root/directory).mkdir(parents=True)
    env = os.environ.copy()
    env["PATH"] = f"{BIN}/cpp;{BIN};{WEBOTS}/msys64/usr/bin;" + env["PATH"]
    subprocess.run([BIN/"gcc.exe", "-I"+str(WEBOTS/"include/controller/c"),
                    GUARD/"TestGuard.c", WEBOTS/"lib/controller/Controller.dll",
                    "-o", root/"controllers/TestGuard/TestGuard.exe"], check=True, env=env,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    shutil.copyfile(controller, root/"controllers/ElectronicsLine/ElectronicsLine.exe")
    for pattern in ("*.dll", key+".ini", key+".xml"):
        for asset in controller.parent.glob(pattern):
            shutil.copy2(asset,root/"controllers/ElectronicsLine"/asset.name)
    for mesh in ("diffuser", "light_housing"):
        path = Path("meshes/pocket_tray",mesh+".obj")
        shutil.copyfile(PROJECT/path, root/path)
    world = (PROJECT/f"worlds/{key}_line.wbt").read_text("utf-8")
    relative = Path(os.path.relpath(SIMULATION/"ElectronicsTray",root/"worlds")).as_posix()+"/"
    world = world.replace("../../ElectronicsTray/", relative)
    world += '\nRobot { name "guard" supervisor TRUE controller "TestGuard" }\n'
    (root/"worlds/test.wbt").write_text(world, encoding="utf-8")
    shutil.copyfile(PROJECT/f"worlds/.{key}_line.wbproj", root/"worlds/.test.wbproj")
    return world


def wait_for(predicate, timeout=12):
    limit = time.monotonic()+timeout
    while time.monotonic()<limit:
        result = predicate()
        if result:
            return result
        time.sleep(.04)
    raise TimeoutError(str(predicate))


def positions(root, world, rejected):
    (root/"snapshot").touch()
    wait_for((root/"positions.txt").exists)
    poses = (root/"positions.txt").read_text().splitlines()
    points = re.findall(r'DEF NG_SLOT_\d+ Pose\s*\{\s*translation ([^\r\n]+)',world)
    assert len(points) == len(poses) == 6
    used = 0
    for i,line in enumerate(poses):
        key,*xyz = line.split()
        if key in rejected:
            expected = list(map(float,points[used].split()))
            used += 1
        else:
            expected = [0,(i-6)*.120,0]
        assert len(expected)==3 and max(abs(float(a)-b) for a,b in zip(xyz,expected)) < .00001,(line,expected)
    assert used == len(rejected)


def recovery_snapshot(args, root, env):
    """只读核对验收库，MySQL 连接凭据由上位机的 Qt 工具处理。"""
    config = env.get("VISION_MYSQL_TEST_CONFIG")
    if config:
        tool = args.ui.with_name("StationData.exe")
        return json.loads(subprocess.check_output([tool, "--summary", config], env=env,
                                                  creationflags=subprocess.CREATE_NO_WINDOW, timeout=30))
    dbfile, = (root / "results").rglob("visionstation.db")
    db = sqlite3.connect(dbfile.as_uri() + "?mode=ro", uri=True)
    try:
        assert db.execute("PRAGMA integrity_check").fetchone() == ("ok",)
        return {
            "batches": [list(row) for row in db.execute(
                "SELECT plc_batch,status,processed,confirmed_count FROM v_batch_summary")],
            "events": dict(db.execute("SELECT event_type,count(*) FROM station_events GROUP BY event_type")),
            "slots": db.execute("SELECT count(*) FROM slots").fetchone()[0]
        }
    finally:
        db.close()


def run_link(args, root, client, env, world):
    code, count = PRODUCTS[args.product]
    ui = hidden([args.ui, "--plc-test", "--six", "--product", args.product, "--mode", args.mode],
                args.ui.parent, env, "qt", root)
    waiting, progress, decisions = set(), set(), {}
    recovered_batch = None
    last = None
    start = time.monotonic()
    with (root/"trace.csv").open("w",newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["seconds","waiting","state","published","step","fault","clamps","decision",
                         "ng_count","remaining","product","capacity","frames","phase","slot"])
        while ui.poll() is None:
            r=client.read(35)
            assert r[11]==(3 if args.legacy else 4) and r[30:32]==(code,count),r
            if r!=last:
                writer.writerow([round(time.monotonic()-start,3),r[0], *r[4:9], *r[27:35]])
                stream.flush()
                last=r
            if r[0]:
                # 发出判定请求时必须回零、夹紧、停带，且本盘每个槽位均有正式原图。
                assert r[6]==11 and r[8]==4 and r[21:23]==(3,15) and not r[26]
                assert r[32:]==(count,0,0) and r[0]==r[5] and not r[27], r
                directory=root/"captures"/f"batch_{(r[1]<<16)|r[2]}"/f"tray_{r[0]:03}"
                # v4 回零时上位机才可核验并发布。目录可能在两次文件系统调用间完成改名。
                try:
                    files={f.name for f in directory.with_suffix(".collecting").iterdir()} if not args.legacy else set()
                except FileNotFoundError:
                    files=set()
                if not files: files={f.name for f in directory.iterdir()}
                assert files=={f"slot_{i+1:02}.png" for i in range(count)}
                waiting.add(r[0])
            if r[6]==10 and r[33] in (1,2,3,4):
                assert not r[0] and r[8]==4 and r[21]==3 and not r[26], r
                if 0<r[32]<count: progress.add(r[5]+1)
            if r[27]:
                assert decisions.setdefault(r[5],r[27])==r[27]
            # 仅中断本测试启动的 Qt 子进程。PLC 保持运行，完成 B 盘进给后再打开窗口。
            if args.recover and recovered_batch is None and r[5]==2 and r[27] and r[29]==5:
                recovered_batch=(r[1]<<16)|r[2]
                ui.terminate()
                ui.wait(timeout=10)
                snapshot=recovery_snapshot(args,root,env)
                assert snapshot["batches"]==[[recovered_batch,"RUNNING",2,1]],snapshot
                wait_for(lambda:client.read(35)[29]==4,40)
                print(f"Interrupted Qt after B verdict. PLC advanced, resuming batch {recovered_batch}", flush=True)
                ui=hidden([args.ui,"--plc-test","--six","--product",args.product,"--mode",args.mode,"--resume-test"],
                          args.ui.parent,env,"qt-resumed",root)
            if time.monotonic()-start>330:
                raise TimeoutError("Qt link not finished")
            time.sleep(.028)
    assert ui.returncode==0,(ui.returncode,root/"qt.err",last)
    r=client.read(35)
    ng="BCDEF" if args.mode=="both" else "BCDF" if args.mode=="defect" else "BE" if code<=2 else "BCEF"
    assert r[4:6]==(2,6) and r[28:30]==(len(ng),0),r
    assert progress==waiting==set(range(1,7)),(progress, waiting)
    assert decisions=={i:4 if chr(64+i) in ng else 3 for i in range(1,7)},decisions
    positions(root,world,ng)
    if args.recover:
        assert recovered_batch and recovered_batch==(r[1]<<16)|r[2]
        snapshot=recovery_snapshot(args,root,env)
        assert snapshot["batches"]==[[recovered_batch,"COMPLETED",6,6]],snapshot
        events=snapshot["events"]
        assert all(events[k]==1 for k in ("START_REQUESTED","RESUME_REQUESTED","RECONCILED")),events
        assert all(events[k]==6 for k in ("TRAY_READY","VERDICT_PENDING","FEED_CONFIRMED")),events
        assert snapshot["slots"]==count*6
        print("PASS original batch, one startup, six unique trays and six placements", flush=True)
    # 核对上位机收到的实际放盘反馈、PLC 的最终状态和工位真实坐标。
    placements,=list((root/"results").rglob("placements.csv"))
    with placements.open(encoding="utf-8-sig",newline="") as f:
        rows=list(csv.DictReader(f))
    assert len(rows)==6
    for sequence,row in enumerate(rows,1):
        key=chr(64+sequence)
        assert row["plc_batch"]==str((r[1]<<16)|r[2]) and row["tray"]==f"tray_{sequence:03}"
        assert row["carrier"]==key
        assert row["destination"]==("NG" if key in ng else "BELT")
        assert row["ng_slot"]==(str(ng.index(key)+1) if key in ng else "")
    assert len(list((root/"captures").glob("batch_*/tray_*/slot_*.png")))==count*6
    assert not list((root/"captures").rglob("*.collecting"))
    assert len(list((root/"results").rglob("slot_*_marked.png")))==count*6
    print(f"PASS {args.product} {args.mode}: {count*6} frames / 6 handoffs / NG = {ng} / 6 positions checked",flush=True)


def run_partial(args, root, client, env):
    """模拟共享目录少传最后一张。只改验收副本，工位自己的采集目录保持完整。"""
    _, count = PRODUCTS[args.product]
    mirror = root/"incomplete"
    ui = hidden([args.ui, "--plc-test", "--product", args.product, "--mode", args.mode],
                args.ui.parent, dict(env, VISION_CAPTURE_ROOT=str(mirror)), "qt", root)
    try:
        def started():
            r = client.read(35)
            return (r[1]<<16)|r[2] if r[4]==1 else 0
        batch = wait_for(started, 35)
        folder = Path(f"batch_{batch}", "tray_001")
        (mirror/folder).mkdir(parents=True)
        sample = STATION/"tests/samples/electronics"/args.product/"tray_001"
        for slot in range(1,count):
            name = f"slot_{slot:02}.png"
            shutil.copyfile(sample/name,mirror/folder/name)
        # 正常验收入口用 2 表示有运行异常。下面必须核实是指定的读图故障。
        assert ui.wait(timeout=120)==2
        r = client.read(35)
        assert r[4:6]==(3,1) and r[7:9]==(7,4) and r[21:23]==(3,15), r
        assert r[25:30]==(1,0,5,0,6) and r[32:]==(count,0,0),r
        assert len(list((root/"captures"/folder).glob("slot_*.png")))==count
        result, = (root/"results").rglob("results.csv")
        with result.open(encoding="utf-8-sig",newline="") as f:
            rows = list(csv.DictReader(f))
        assert rows[0]["verdict"]=="ERROR" and rows[0]["read"]=="failed"
        assert rows[0]["inspect"]==rows[0]["save"]=="skipped"
        assert f"slot_{count:02}.png" in rows[0]["error"]
        assert all(row["verdict"]=="SKIPPED" for row in rows[1:])
        assert not list(result.parent.rglob("*_marked.png")) and not (result.parent/"placements.csv").exists()
        (root/"snapshot").touch()
        wait_for((root/"positions.txt").exists)
        _, x, y, z = (root/"positions.txt").read_text().splitlines()[0].split()
        assert abs(float(x)-.156)<1e-5 and abs(float(y))<1e-5 and float(z)>0
        print(f"PASS {args.product}: PLC captured {count}, Qt received {count-1}, ERROR sent, tray held, no sorting")
    finally:
        if ui.poll() is None:
            ui.terminate()
            ui.wait(timeout=10)


def run_guards(args, root, client):
    """只在本脚本创建的仿真副本执行。覆盖手动、提前答复、停止、分批与无法判定。"""
    code,count=PRODUCTS[args.product]
    def observe(predicate,timeout=55):
        def read():
            r=client.read(35)
            assert r[30:32]==(code,count)
            if r[7] and not predicate(r): raise RuntimeError(r)
            return r if predicate(r) else None
        return wait_for(read,timeout)
    request=0
    def manual(op,action=0):
        nonlocal request
        request+=1
        client.write(12,op,request,action)
        observe(lambda r:r[17]==request and r[14]==2)
    manual(11)
    for a in [2,7,1,3,4,6,3,5,8,10]:
        manual(20,a)
    shots=list((root/"captures/manual").glob("shot_*"))
    assert len(shots)==1 and len(list(shots[0].glob("slot_*.png")))==count
    for a in [9,3,4,7,3,1,2,6,1]:
        manual(20,a)
    manual(10)
    client.write(0,1,450,3)
    observe(lambda r:r[6]==10 and r[33]==1 and r[34]==1)
    client.write(0,3,450,1,error=3)  # 禁止扫描中提前确认
    client.write(0,2,450,3)         # 停止只影响后续盘
    r=observe(lambda r:r[0]==1)
    assert r[4]==5 and r[32:]==(count,0,0) and r[8]==4
    client.write(0,4,449,1,error=3)
    client.write(0,4,450,2,error=3)
    client.write(0,4,450,1)
    client.write(0,4,450,1)          # 重试不重复分拣
    client.write(0,3,450,1,error=3)
    r=observe(lambda r:r[4]==4)
    assert r[28:30]==(1,5) and r[5]==1 and r[25]==2
    client.write(0,1,451,1)
    r=observe(lambda r:r[0]==1)
    assert r[25]==2 and r[32]==count
    client.write(0,5,451,1)
    r=observe(lambda r:r[4]==3)
    assert r[7:9]==(7,4) and r[21:23]==(3,15) and r[28:30]==(1,5) and not r[26]
    client.write(0,3,451,1,error=6)
    print("PASS manual scan, early/repeated/wrong replies, stop, next batch and ERROR hold",flush=True)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--product",choices=PRODUCTS,required=True)
    parser.add_argument("--mode",choices=["both","defect","measure"],default="both")
    parser.add_argument("--port",type=int,default=16511)
    parser.add_argument("--legacy",action="store_true",help="Exercise the old v3 file handoff")
    test = parser.add_mutually_exclusive_group()
    test.add_argument("--guards", action="store_true")
    test.add_argument("--recover", action="store_true", help="Close this test's Qt process during B sorting and resume via the recovery dialog")
    test.add_argument("--partial", action="store_true", help="Withhold the last frame in a separate Qt input folder")
    parser.add_argument("--ui",type=Path,default=STATION/"build/release/VisionStation.exe")
    parser.add_argument("--controller",type=Path,default=CTRL/"ElectronicsLine.exe")
    args=parser.parse_args()
    args.ui=args.ui.resolve(strict=True)
    args.controller=args.controller.resolve(strict=True)
    if not 10000<=args.port<=63000 or not __debug__: raise ValueError("Use a private test port and enable assertions")
    for port in (args.port,args.port+2000):
        with socket.socket() as check:
            check.bind(("127.0.0.1",port))
    scenario = "partial" if args.partial else "guards" if args.guards else "recover" if args.recover else args.mode
    root=STATION/"build"/f"line-{args.product}-{scenario}-{uuid.uuid4().hex[:8]}"
    print(root,flush=True)
    world=stage(root,args.product,args.controller)
    env=dict(os.environ,VISION_CAPTURE_ROOT=str(root/"captures"),VISION_PLC_PORT=str(args.port),
             VISION_TEST_DIR=str(root/"results"))
    env.pop("ELECTRONICS_LINE_CHECK",None)
    env["VISION_LEGACY_CAPTURE"]="1" if args.legacy or args.partial or args.guards else "0"
    sim=hidden([BIN/"webots.exe","--batch","--mode=fast","--minimize","--stdout","--stderr",
                f"--port={args.port+2000}",root/"worlds/test.wbt"],root,env,"webots",root)
    def connect():
        try: return Client(args.port)
        except OSError: return None
    try:
        client=wait_for(connect,45)
        try:
            if args.partial: run_partial(args,root,client,env)
            elif args.guards: run_guards(args,root,client)
            else: run_link(args,root,client,env,world)
        finally:
            client.socket.close()
    finally:
        (root/"done").touch()
        sim.wait(timeout=25)


if __name__ == "__main__":
    main()
