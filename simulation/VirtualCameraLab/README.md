# Webots 虚拟工业相机

在本机启动一台独立的 GigE Vision 虚拟相机，使用 Webots 中的 SOIC-16 工位作为图像源。VisionStation 和 MySQL 都可以保持关闭。

## 第二阶段 · 选择相机型号

双击 [SelectCamera.cmd](SelectCamera.cmd) 选择型号。等终端显示 `GVCP ready`，再双击 [TakePhoto.cmd](TakePhoto.cmd)。选 0 或直接回车使用原来的通用相机。切换型号时，先用 Ctrl+C 关闭当前实例，再选新型号。也可以指定不同的本机回环地址并行运行。

| 编号 | 参考厂商 | 参考型号 | 默认输出 | 默认格式 | 手动增益 |
| --- | --- | --- | --- | --- | --- |
| 1 / 2 | 海康机器人 | MV-CA013-A0GM / MV-CA013-A0GC | 1280 × 1024 | Mono8 / BayerRG8 | 0～16 dB |
| 3 / 4 | 大恒图像 | MER2-503-23GM / MER2-503-23GC | 2448 × 2048 | Mono8 / BayerRG8 | 0～24 dB |
| 5 / 6 | Basler | acA2440-20gm / acA2440-20gc | 2448 × 2048 | Mono8 / BayerRG8 | 8 位 0～36 dB，12 位 0～24 dB |

上表按黑白、彩色的顺序列出各系列。所有型号都保留 VisionStation 虚拟设备标识。型号参数、官方资料和仿真范围见[型号库说明](models/README.md)。

例如，在第一个 PowerShell 窗口启动大恒彩色型号。

```powershell
Set-Location D:\AutomationLab\simulation\VirtualCameraLab
python run.py --models
python run.py --model MER2-503-23GC --tray A --slot 6 --visible
```

在第二个窗口发起一次 12 位软件触发。

```powershell
Set-Location D:\AutomationLab\simulation\VirtualCameraLab
python run.py --list
python capture.py --format BayerRG12 --exposure 500 --gain 20
```

每张图保存在独立目录中。`received.raw` 是收到的原始像素，`frame.json` 记录宽高、偏移、格式、字节序和参数，`capture.png` 是方便查看的 8 位图。Bayer 数据在输出 PNG 时才做双线性插值。使用黑白相机时选择 Mono 格式，或者省略 `--format` 直接使用该型号的默认格式。

## 先试着拍一张

1. 双击 [StartCamera.cmd](StartCamera.cmd)。等待终端显示 `GVCP ready`。Webots 打开独立的产线副本，默认对准 A 盘第 1 槽。
2. 保持仿真运行，双击 [TakePhoto.cmd](TakePhoto.cmd)。独立客户端会打开相机，发送一次软件触发，保存一张 PNG，再释放设备。终端会打印图片位置，默认在 `build\shots\本次时间和编号\capture.png`。
3. 点击 Webots 的三维视图，用左右方向键切换槽位，再拍一张。切换到不同槽位时，标准 A 盘的合格芯片可能长得一样。需要明显的对照时，试试下方的 D 盘第 6 槽。
4. 在启动终端按 Ctrl+C 结束，或关闭这个 Webots 副本。启动脚本默认持续运行，没有原试验里的 9 分钟退出限制。

**每次只能有一个控制端。** 已有程序正在取流时，先让它关闭相机，再用独立拍照工具。广播查询不占控制权。

## 用 PowerShell 调参和选择载盘

第一个终端启动相机，观察 D 盘第 6 槽装反的芯片。

```powershell
Set-Location D:\AutomationLab\simulation\VirtualCameraLab
python run.py --visible --tray D --slot 6
```

第二个终端搜索设备、调曝光和增益，分别拍三张图。

```powershell
Set-Location D:\AutomationLab\simulation\VirtualCameraLab
python run.py --list
python capture.py
python capture.py --exposure 2500
python capture.py --exposure 2500 --gain 6
```

每次运行 `capture.py` 都会从设备读取默认区域和格式，再配置软件触发。曝光参数单位为微秒，增益单位为 dB。按顺序对比三张图，第二张应变暗，第三张应比第二张亮。

第二台设备可使用独立的本机地址和序列号。在另一个终端运行 `python run.py --address 127.0.0.2 --serial VS-SOIC16-02`，拍照时指定 `python capture.py --address 127.0.0.2`。省略 `--visible` 时 Webots 在后台运行。

## 第一阶段通用相机的默认能力

| 项目 | 设备能力 |
| --- | --- |
| 设备信息 | VisionStation / VS-GIGE-1280，默认序列号 VS-SOIC16-01 |
| 网络 | 默认 127.0.0.1，GVCP 使用 UDP 3956，GVSP 发往当前控制端指定的端口 |
| 发现 | 指定地址，或向 127.255.255.255 发送本机回环广播。忽略回环接口的第三方软件可尝试直接输入 IP |
| 图像 | 原始分辨率 1280 × 800，支持 RGB8、Mono8、矩形 ROI 和偏移 |
| 采集 | 连续模式、单帧模式、FrameStart 软件触发。触发模式下先开始采集，再发送 TriggerSoftware |
| 帧率 | 默认 5 FPS，可请求 1～10 FPS。实际帧率受渲染、CPU 和网络调度影响 |
| 曝光 | 100～100000 µs，默认 10000 µs。用相对亮度模拟，未建模物理积分时间 |
| 增益 | 0～10 dB，整 dB 步进。对 8 位通道应用数字增益并限制在 0～255 |
| 故障处理 | 控制权独占，默认心跳超时 3 秒。丢失控制权会取消在途采样并清空旧流地址。单次采样等待满 1 秒就丢弃，保持触发模式等待下一条命令 |
| 边界 | 仅允许本机回环。未实现硬件触发、丢包重传或厂商私有功能，未做标准认证或跨厂商兼容验证 |

修改图像格式、ROI 或模式前应先停止采集。缩小尺寸后再增加偏移，恢复全幅前先将偏移归零。首版一台相机一次只处理一个触发请求，收到结果后再触发下一次。

## 图像是怎样到达客户端的？

```text
客户端发出 TriggerSoftware
          ↓
相机接收请求，记录曝光、增益、ROI、格式和请求编号
          ↓
Webots 控制器在后续仿真步读取相机 BGRA 像素
          ↓
设备核对请求编号，执行增益、裁剪和格式转换
          ↓
按 GVSP 发送帧头、像素数据和帧尾
          ↓
独立客户端核对帧号和时间戳，保存 PNG
```

- [控制器](simulator/VirtualCamera.cpp) 只在 Webots 主线程访问相机。交给网络线程的图像有独立内存。
- [设备控制](simulator/Device.cpp) 使用 Aravis 的 ArvFakeCamera 管理寄存器内存和 [GenICam XML](features.py)。本项目实现所需的 GVCP 命令、控制权、参数校验、触发和心跳。
- [图像发送](simulator/Transport.cpp) 将图像分包并控制发送节奏。回环测试使用 8192 字节包，建议客户端接收缓冲区至少能容纳一整帧，长测采用 Aravis 自动缓冲和 500 ms 帧保留时间。
- [独立验证客户端](tests/CameraProbe.cpp) 只使用 Aravis 客户端接口。收到的像素来自网络。测试保存的源图仅用于事后比对，停采标志只在测试副本中生效。

## 重新编译与复测

当前环境使用 Windows、Python 3.11、Webots R2027a 自带的 UCRT64 g++、Aravis 0.8.36。与 `ProductionLine` 和 `ElectronicsTray` 同在 `simulation/` 下。优先使用 `WEBOTS_HOME`，未设置时从仓库根目录的 `Webots/` 启动。初次编译时构建脚本会按固定版本下载并校验依赖，解压到本项目的 build 目录。

```powershell
Set-Location D:\AutomationLab\simulation\VirtualCameraLab
python -m pip install -r requirements.txt
python build.py
python -m unittest discover -s tests
python run.py --vendor-test
python accept.py
python accept_models.py
python soak.py --seconds 600
```

运行自动测试前，先关闭占用默认地址的其他实例。若地址已占用，启动脚本直接报错退出。每轮在 `build\run-日期-时间-编号` 下生成独立场景、程序副本和日志。

| 命令 | 核对内容 | 查看结果 |
| --- | --- | --- |
| `python run.py --vendor-test` | 原版 Aravis 命令行工具读参数、连续取流 5 秒 | arv-tool-0.8.log、arv-camera-test-0.8.log |
| `python accept.py` | 自动发现、控制权、越界、触发、故障恢复、ROI 和图像比对 | acceptance.json、CameraProbe.log、camera.log、frames.csv、trigger.csv |
| `python accept_models.py` | 6 种参考型号各跑 100 次触发，核对格式、曝光、增益、ROI、字节序、取流与源像素 | build/profiles-*.json，各运行目录里的 profile-result.json |
| `python soak.py` | 连续取流 600 秒，检查丢包、超时、失败、时间戳与帧率 | continuous.json、continuous.log |

长测以 5 FPS 为目标，平均帧率最低 4.9 FPS，要求失败、超时和丢包均为 0。不要把目标帧数减去实收帧数直接当作网络丢帧数。设备实际采样次数、客户端收齐帧数和传输错误分别记录。

## 与原工位的关系

启动时从 `simulation/ProductionLine/worlds/soic16_line.wbt` 生成副本，保留相机、芯片和场景，在副本内用 VirtualCamera 控制器接管相机。可选 A～F 盘直接使用世界文件中的静态托盘配置，原 PLC 控制器运行时额外施加的故障不随副本执行。

原有 V2.0 产线、视觉算法、整盘目录交接、数据库和分拣流程均保持原样。后续独立 Camera SDK 可以在此设备上验证，接入工位时再加入逐槽到位与拍照确认。
