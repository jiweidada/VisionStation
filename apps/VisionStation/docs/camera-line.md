# 在 VisionStation 里逐槽拍照

打开 `simulation/ProductionLine/worlds/soic16_line.wbt`，运行仿真。启动 VisionStation，选「SOIC-16」「Webots 联机分拣」，盘数设为 1，点击启动。如果之前已经打开世界，先重新加载，让 Webots 运行新的控制器。

平台每停稳一次，上位机就调用一次自研 Camera SDK。勾选「跟随最新」可以看到刚拍的原图、槽号和帧号。16 张拍齐，载台回零，才会显示整盘的检测结果。此时可以点选任一槽位回看。历史查询的工位事件里也能查看每张图的相机和帧号。

## 相机在哪儿

使用生产世界里的顶视相机。PLC 和相机随同一个 Webots 控制器启动。上位机通过 Modbus TCP 读位置、写确认，通过 Camera SDK 连接工位的 GigE Vision 端点并接收像素。无需另开 VirtualCameraLab 的独立演示场景。联机期间请释放 CameraViewer 对这台相机的控制权。

| 工位 | 每盘张数 | PLC 端口 | 相机地址 | 序列号 | 全幅尺寸 |
|---|---:|---:|---|---|---:|
| Pico | 2 | 1511 | 127.0.0.11 | VS-LINE-1 | 1440 × 600 |
| 4056 充电板 | 4 | 1512 | 127.0.0.12 | VS-LINE-2 | 1280 × 960 |
| SOIC-16 | 16 | 1513 | 127.0.0.13 | VS-LINE-3 | 1280 × 800 |
| LQFP-48 | 12 | 1514 | 127.0.0.14 | VS-LINE-4 | 1024 × 1024 |

工位按现有标定使用全幅 RGB8、10 000 µs、0 dB。图像来自仿真，工位只在 PLC 允许曝光时响应生产触发。需要实时预览、调参或试不同型号时，使用独立虚拟相机和 CameraViewer。四孔圆件、手动调试和 D 键演示沿用原流程。

## 一张图如何对应一个槽

```text
PLC 移位、夹紧、停稳
  → 上位机核对批号、盘序、实物盘和槽位
  → PLC 准备曝光 → SDK 软件触发一次
  → Webots 取新帧 → GigE Vision 传回上位机
  → 暂存原图 → 写入 SLOT_SAVED → 再读工位
  → PLC 核对相机时间戳 → 允许移动

最后一槽确认 → 回零 → 核对所有原图 → 发布整盘
  → 检测结果入库 → 回传一次判定 → 确认放盘
```

原图默认保存在 `simulation/ProductionLine/captures/electronics/<产品>/batch_<批号>/`。拍照时写入 `tray_001.collecting/slot_01.png`。整盘核验通过后将目录改名为 `tray_001`。上位机可以单独配置 `VISION_CAPTURE_ROOT`。新协议下 PLC 端无需共享该目录。

拍照记录保存在 `station_events`。尚未建立整盘记录时，`tray_sequence` 留空，盘序保存在 `payload_json.sequence`。64 位帧号、会话号和纳秒时间戳用十进制字符串保存。需要核对原图时查看同一事件中的 `sha256`。详细寄存器见[协议 v4](webots-modbus.md)。

## 第 5 槽超时怎么办

1. 先看载台是否还停在第 5 槽，核对批号、实物盘、夹紧状态和已确认张数。确认 Webots 正在运行，相机可连接，磁盘和数据库可写。
2. 保留原目录和批次。不要重置仿真或另开一批。点击「任务恢复」，选择原批次，再点「核对并继续」。
3. 核对通过后，已确认的 1 到 4 槽继续沿用。尚未确认的第 5 槽重新准备曝光并拍照。旧请求的迟到图不会推进载台。已确认原图丢失或校验失败时，必须先找回正确原图。
4. 如果设备已经换盘、批号改变或设备被重置，先人工核对。关闭批次记录不会指挥设备运动。

## 编译和复验

使用 Windows x64、VS 2022、Qt 6.5、OpenCV 和项目原有的 MySQL 开发环境。从 VisionStation 目录执行。第一次准备设备依赖时，先在仓库内的 `simulation/VirtualCameraLab` 运行 `python build.py`，在 `sdk/CameraSDK` 运行 `python tools/build.py`。上位机默认查找 `../../sdk/CameraSDK/dist`，也可以通过 `CameraSDK_DIR` 指定安装包的 `lib/cmake/CameraSDK` 目录。

```powershell
& ../../simulation/ProductionLine/controllers/ElectronicsLine/build.ps1
cmake --preset msvc-debug
cmake --build --preset msvc-debug
ctest --preset msvc-debug
```

以下联调需要 Python 和 Pillow。测试使用独立世界、地址、临时目录和测试数据库。带故障注入的控制器只放在测试目录。

```powershell
& ../../simulation/ProductionLine/controllers/ElectronicsLine/build.ps1 -Acceptance -Output "$PWD/build/camera-line/ElectronicsLine.exe"
python tests/camera_line.py --build build/msvc-debug --count 2
python tests/camera_line.py --build build/msvc-debug --delay --tamper
python tests/camera_line.py --build build/msvc-debug --missing-camera --fail-event
python ../../simulation/ProductionLine/controllers/ElectronicsLine/tests/verify_line.py --product pico --ui build/msvc-debug/VisionStation.exe --recover
```

`camera_line.py` 默认用临时 SQLite 测试库。验证 MySQL 时，让 `VISION_MYSQL_TEST_CONFIG` 指向由 `tools/Setup-MySql.ps1 -TestInstance` 准备的全新隔离测试库。每轮新建一个库。脚本逐像素比较 Webots 的 BGRA 采样和上位机的 PNG，检查采样与确认时间戳、判定次数、数据库提交顺序和放盘回执。仅在测试世界给第 5、6 槽添加红绿标记。

`--missing-camera` 先让测试上位机连接一个没有相机的地址，确认 PLC 仍然空闲。`--fail-event` 只在临时 SQLite 测试库里拒绝第 5 条拍照记录。此时已有 5 个原图文件，PLC 确认数必须为 4。解除故障后重拍第 5 槽，再核对整盘。

兼容旧工位时，可在启动 Webots 前设置 `VISION_LEGACY_CAPTURE=1`，让控制器报告 v3。v4 下相机不可用会停止开批或中断本批，不会自动切换为读目录。联调需要更改相机地址时，两端使用同一个 `VISION_LINE_CAMERA_IP` 回环地址。
