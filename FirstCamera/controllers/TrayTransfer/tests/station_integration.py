"""仅对独立测试工位运行。执行手动搬盘、批次和故障注入，不使用默认端口。"""
import argparse
import socket
import struct
import time
from pathlib import Path


class Client:
    def __init__(self, port):
        self.socket = socket.create_connection(("127.0.0.1", port), 4)
        self.seq = 0

    def receive(self, size):
        data = bytearray()
        while len(data) < size:
            part = self.socket.recv(size - len(data))
            assert part, "PLC disconnected"
            data.extend(part)
        return data

    def query(self, pdu):
        self.seq = (self.seq + 1) & 65535
        packet = struct.pack(">HHHB", self.seq, 0, len(pdu)+1, 1) + pdu
        self.socket.sendall(packet)
        tx, protocol, size, unit = struct.unpack(">HHHB", self.receive(7))
        assert (tx, protocol, unit) == (self.seq, 0, 1)
        return self.receive(size - 1)

    def read(self, count=30):
        data = self.query(struct.pack(">BHH", 3, 0, count))
        assert data[:2] == bytes([3, 2*count]), data.hex()
        return struct.unpack(">" + str(count) + "H", data[2:])

    def write(self, address, op, number, param, error=0):
        reply = self.query(struct.pack(">BHHBHIH", 16, address, 4, 8, op, number, param))
        expected = bytes([144, error]) if error else struct.pack(">BHH", 16, address, 4)
        assert reply == expected, (reply.hex(), expected.hex(), self.read())

    def wait(self, predicate, seconds=70):
        end = time.monotonic()+seconds
        while time.monotonic() < end:
            r = self.read()
            if predicate(r):
                return r
            time.sleep(.025)
        raise AssertionError(("timeout", r))


def test(plc, root):
    r = plc.read()
    assert r[:12] == plc.read(12)
    assert r[4] in (0, 2, 4) and r[11:14] == (2, 1, 0) and r[19:22] == (1, 1, 1)
    batch = r[1:6]
    number = (r[16] << 16) | r[17]
    shots = set((root/"manual").glob("*.png"))

    def send(action=0, op=20, reject=0):
        nonlocal number
        number = number % 0xffffffff + 1
        plc.write(12, op, number, action)
        result = plc.wait(lambda v: ((v[16] << 16) | v[17]) == number and v[14] != 1, 15)
        assert result[14:16] == ((3, reject) if reject else (2, 0)), (op, action, result)
        assert result[1:6] == batch, result
        return result

    send(11, reject=1)
    send(op=11)
    plc.write(0, 1, 1000, 1, 6)
    plc.write(12, 20, number+1, 99, 3)
    send(10, reject=7)
    send(2)
    send(11, reject=5)
    send(op=10, reject=2)
    send(3, reject=10)
    send(7)
    send(1)
    send(6, reject=11)
    for action in [3, 4, 6, 3, 5]:
        send(action)
    assert send(14)[22:24] == (4, 11)
    send(10, reject=9)
    send(3, reject=4)
    assert send(18)[22:24] == (0, 15)
    assert send(8)[8:10] == (4, 0)
    send(10)
    plc.write(12, 20, number, 10)
    plc.write(12, 20, number, 11, 3)
    assert len(set((root/"manual").glob("*.png")) - shots) == 1
    for action in [9, 3, 4, 7, 3, 1, 2, 6, 1]:
        send(action)
    before = plc.read()[25]
    assert send(11)[25] == before + 1
    plc.write(12, 20, number, 11)
    assert plc.read()[14] == 2 and plc.read()[25] == before + 1
    send(op=10)
    print("PASS manual pickup, single cylinder, capture, return, feed, rejection and replay", flush=True)

    task = int(time.time()) & 0x7fffffff
    plc.write(0, 1, task, 2)
    plc.write(0, 1, task, 2)
    plc.write(12, 11, number+1, 0, 6)
    plc.write(0, 1, task+1, 1, 6)
    plc.write(0, 2, task, 2)
    wait_for_photo(plc, task, 1)
    plc.write(0, 4, task, 1)
    v = plc.wait(lambda x: x[4] == 4)
    assert v[28] == 3 and v[25] == 6, v
    assert v[5] == 1 and v[9] == 4
    plc.write(0, 1, task, 2)
    assert plc.read()[4] == 4
    print("PASS mode exclusion, stop at end of tray, no restart", flush=True)
    # Qt 测试已用 A/B/C，手动送出 D，停止测试又用 E。保留最后的 F 验证故障。
    # 在新建的测试批次目录中占用临时文件名，检验保存异常和故障锁存。
    plc.write(0, 1, task+2, 1)
    (root/("batch_"+str(task+2))/"writing.png").mkdir()
    v = plc.wait(lambda x: x[4] == 3)
    assert v[5:8] == (0, 10, 1), v
    plc.write(0, 1, task+3, 1, 6)
    plc.write(12, 11, number+1, 0, 6)
    assert plc.read()[7] == 1
    print("PASS storage failure, readable latched alarm, no new motion", flush=True)


def wait_for_photo(plc, task, index):
    v = plc.wait(lambda r: r[0] != 0 or r[4] == 3)
    assert (v[1] << 16 | v[2]) == task and v[0] == v[5] == index, v
    assert v[6:10] == (11, 0, 4, 0) and v[21] == 3 and v[26] == 0, v


def verify_placement(plc, root, all_ng):
    v = plc.read()
    assert v[4:6] == (2, 6) and v[28:30] == ((6 if all_ng else 3), 0), v
    (root.parent/"snapshot").touch()
    positions = root.parent/"positions.txt"
    for _ in range(100):
        if positions.is_file():
            break
        time.sleep(.05)
    actual = {name: tuple(map(float, pt)) for name, *pt in
              (line.split() for line in positions.read_text().splitlines())}
    expected = {name: ([-.221,-.409,-.597][i//2], [.69,.21][i%2], .041)
                for i,name in enumerate("ABCDEF" if all_ng else "ACE")}
    if not all_ng:
        # 已进料罩的 OK 盘隐藏在出料方向，保留节点以便重置仿真。
        expected.update(B=(0, -2.4, 0), D=(0, -1.44, 0), F=(0, -.48, 0))
    assert actual == expected, (actual, expected)
    print("PASS measured Webots tray positions", actual, flush=True)


def check_reset(plc, root, port):
    plc.socket.close()
    (root.parent/"reset").touch()
    end = time.monotonic() + 10
    state = None
    error = None
    while time.monotonic() < end:
        time.sleep(.25)
        try:
            client = Client(port)
            try:
                state = client.read()
                if state[4] == 0 and state[25] == 1 and state[28:] == (0, 6):
                    print("PASS reset: six trays, NG clear, idle", flush=True)
                    return
            finally:
                client.socket.close()
        except (OSError, AssertionError) as e:
            error = str(e)
    raise AssertionError(("Station not restored after Webots reset",state,error))


def finite_load(plc, root):
    assert plc.read()[25] == 1
    task = int(time.time()) & 0x7fffffff
    plc.write(0, 1, task, 7, 3)
    folder = root / ("batch_" + str(task))
    assert not folder.exists()
    plc.write(0, 1, task, 6)
    plc.write(0, 4, task, 1, 3)  # 拍照前回传
    for i in range(1, 7):
        wait_for_photo(plc, task, i)
        plc.write(0, 4, task+1, i, 3)  # 错批
        plc.write(0, 4, task, i+1, 3)  # 错盘
        assert plc.read()[0] == i
        plc.write(0, 4, task, i)  # 强制所有盘 NG，验证最远端和容量上限
        plc.write(0, 4, task, i)
        plc.write(0, 3, task, i, 3)
    v = plc.wait(lambda x: x[4] in (2, 3))
    assert v[4:6] == (2, 6) and v[19:22] == (1, 1, 0) and v[25:27] == (0, 0), v
    assert sorted(p.name for p in folder.glob("*.png")) == [f"tray_{i:03d}.png" for i in range(1,7)]
    plc.write(0, 1, task, 6)
    plc.write(0, 1, task+1, 1, 3)
    assert not (root / ("batch_" + str(task+1))).exists()
    assert plc.read()[4:6] == (2, 6)
    verify_placement(plc, root, True)
    print("PASS A-F one way, 6 images, no extra tray, no new batch when empty",flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, required=True)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--cylinder-timeout", action="store_true")
    parser.add_argument("--finite-load", action="store_true")
    parser.add_argument("--sorted", action="store_true")
    parser.add_argument("--reset-only", action="store_true")
    parser.add_argument("--vision-fault", choices=("timeout","error"))
    args = parser.parse_args()
    if args.port == 1502 or not (args.root.parent/"controllers/TestGuard/TestGuard.exe").is_file():
        parser.error("use a dedicated test world with TestGuard and an isolated capture root")
    plc = Client(args.port)
    if args.reset_only:
        plc.write(12, 11, 1, 0)
        plc.write(12, 20, 2, 11)
        plc.wait(lambda r: r[25] == 2)
        check_reset(plc, args.root, args.port)
    elif args.sorted:
        verify_placement(plc, args.root, False)
        check_reset(plc, args.root, args.port)
    elif args.vision_fault:
        plc.write(0, 1, 7007, 2)
        wait_for_photo(plc, 7007, 1)
        if args.vision_fault == "error":
            plc.write(0, 5, 7007, 1)
        v = plc.wait(lambda r: r[4]==3, 110)
        assert v[5:10]==(1, 11, 7 if args.vision_fault=="error" else 6, 4, 0), v
        assert v[21]==3 and v[25:27]==(1,0) and v[28:]==(0,6), v
        plc.write(0, 3, 7007, 1, 6)
        print("PASS failed/missing verdict: stopped on clamped nest",flush=True)
    elif args.finite_load:
        finite_load(plc, args.root)
    elif args.cylinder_timeout:
        plc.write(0, 1, 12012026, 1)
        status = plc.wait(lambda x: x[4] in (2, 3))
        assert status[4:9] == (3, 0, 9, 3, 3) and status[24] == 5, status
        plc.write(0, 1, 12012027, 1, 6)
        print("PASS step 9 timeout with 3/4 clamps, no image, new batch blocked")
    else:
        test(plc, args.root)
