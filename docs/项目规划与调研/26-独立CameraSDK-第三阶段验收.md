# 独立 Camera SDK · 第三阶段验收

2026 年 12 月 23 日　·　Windows x64　·　[SDK 开发包](../../sdk/CameraSDK/CameraSDK-1.0.0-win64.zip)　·　[接口使用说明](../../sdk/CameraSDK/README.md)　·　[原设计](23-自研CameraSDK-首版设计与验收方案.html)

**现在可以关掉 VisionStation，单独用我们自己的 SDK 连接 Webots 相机，调参数、取流和拍照。** 通用相机和 6 款参考型号各连续触发 100 次，700 张图都找到了对应的设备采样记录。

## 一、先试着拍一张

1. 双击 [选择虚拟相机](../../simulation/VirtualCameraLab/SelectCamera.cmd)，选一个型号，等窗口出现 `GVCP ready`。
2. 双击 [SDK 拍照示例](../../sdk/CameraSDK/TakePhoto.cmd)。示例会连接 `127.0.0.1`，发出一次软件触发。
3. 打开 `D:\AutomationLab\sdk\CameraSDK\captures`。每次拍照保存一张新的 BMP。

[![独立示例从 Webots 收到的 SOIC-16 图片](26-CameraSDK验收/from-cpp.bmp)](26-CameraSDK验收/from-cpp.bmp)

这是从开发包重新编译的 C++ 示例拍到的 A 盘第 6 槽。分辨率 1280 × 800，曝光 10000 µs，增益 0 dB。测试按相机时间戳找回同一次 Webots 原图，逐像素核对了保存的 BMP，结果一致。

## 二、SDK 在项目的什么位置？

```text
应用端     拍照示例    以后做的 CameraViewer    以后接入的上位机
               └───────────┬────────────┘
                   CameraSDK.dll
              搜索、调参、触发、接收、重连
                           │
                   Aravis + GigE Vision
                   GVCP 控制  /  GVSP 图像
                           │
设备端            VirtualCamera 虚拟相机
                           │
                       Webots 画面
```

海康、大恒和 Basler 的模拟参数放在设备端。SDK 连接后向设备查询能力。应用可以用同样的代码控制不同相机。动态库内部调用 Aravis 0.8.36，应用的公共头文件只用 C 和 C++ 标准类型。

拿到压缩包以后，`include` 里是头文件，`lib` 里是导入库和 CMake 配置，`bin` 里是运行所需的 DLL 与示例程序。我们把包解压到一个新目录，只用其中的文件编译了 [CameraSample.cpp](../../sdk/CameraSDK/examples/CameraSample.cpp)。运行时把编译器、Webots 和第三方工具目录从测试进程的 PATH 中移除，示例仍然能拍照。

## 三、上位机以后怎么调用？

下面是一次拍照的关键几行。保存图片时相机已经关闭，拿到的照片还可以正常读取。

```cpp
using namespace camerasdk;
using namespace std::chrono_literals;

auto camera = CameraManager::open("127.0.0.1", "VS-D503GC-01");
auto limits = camera->capabilities();
auto p = camera->parameters();
p.exposureUs = 10000;
if (limits.gainInDb) p.gainDb = 0;
auto actual = camera->setParameters(p);
auto frame = camera->captureOne(2500ms);
camera->close();
auto rgb = toRgb8(*frame);
```

这里选的是大恒彩色虚拟相机。换设备时可以先调用 `CameraManager::discover()`，让用户选择，再用选中设备的地址和序列号连接。

预览时调用 `startStream()`，循环执行 `readFrame()`。准备拍照时先 `stopStream()`，再 `captureOne()`。预览期间直接要求拍照会收到模式错误，避免把预览画面当成检测照片。

## 四、换相机后，程序能不能识别差异？

同一个程序给所有相机设置 20 dB 增益，再按各自的默认格式连续拍 100 张。

| 参考型号 | 默认输出 | 增益 20 dB | 连续触发 | 已核对格式数 |
| --- | --- | --- | --- | --- |
| 通用 VS-GIGE-1280 | RGB8 | 拒绝，保留原值 | 100 / 100 | 2 |
| 海康 MV-CA013-A0GM | Mono8 | 拒绝，保留原值 | 100 / 100 | 3 |
| 海康 MV-CA013-A0GC | BayerRG8 | 拒绝，保留原值 | 100 / 100 | 7 |
| 大恒 MER2-503-23GM | Mono8 | 读回 20 dB | 100 / 100 | 2 |
| 大恒 MER2-503-23GC | BayerRG8 | 读回 20 dB | 100 / 100 | 2 |
| Basler acA2440-20gm | Mono8 | 读回 20 dB | 100 / 100 | 2 |
| Basler acA2440-20gc | BayerRG8 | 读回 20 dB | 100 / 100 | 3 |

**Basler 还验证了一个容易忽略的问题。** 8 位时能设置 36 dB，切到 12 位后上限变成 24 dB。如果仍要求 36 dB，SDK 会提示超出范围，并恢复原来的 8 位格式和 36 dB 增益。

700 次连续拍照逐帧核对了帧号和采样时间。另按 **21 个型号与格式组合** 各取一张，对照 Webots 同次采样核对原始字节，再与独立计算的 RGB 像素对比，结果全部一致。覆盖 RGB8、Mono8/10/12、BayerRG8/10/12。

## 五、相机出问题时会怎样？

### 拍照超时

我们故意让第 3 次拍照时的传感器停止供图，等 SDK 报超时再恢复供图。设备日志里的请求编号和成功交付的帧号如下。

| 请求编号 | SDK 的结果 | 收到的帧号 |
| --- | --- | --- |
| 1 | 正常 | 1 |
| 2 | 正常 | 2 |
| 3 | 等待 140 ms 后超时，停流并清理旧队列 | 无 |
| 4 | 调用方明确要求再拍一次 | 3 |

第 3 帧来自第 4 次请求。这也是为什么单看帧号递增还不够。测试用第 4 次请求对应的采样时间确认了图像归属。正式接入工位后，是否允许重拍要由工位决定。

### 设备断线和替换

```text
关闭虚拟相机进程
        ↓
SDK 检测到断线，停止交图
        ↓
同一 IP 换成其他序列号 → 拒绝接管
        ↓
原设备重新启动 → 校验身份 → 恢复参数 → 开始新的预览会话
```

恢复后，会话编号从 1 变为 2。曝光 3200 µs、增益 3 dB、640 × 480 取图区域和偏移 (40, 24) 全部恢复。恢复预览期间软件触发次数保持为 0。

另外验证了同序列号设备冲突、两个客户端争用同一设备、读图期间再次拍照，以及关闭相机打断等待。已交付的帧在释放相机后仍可读取。

## 六、编译和连续取流结果

使用 VS 2022、MSVC x64、C++17 和 Release 配置编译。DLL、独立示例、纯 C 接口检查及 C++ 测试均通过。离线用例覆盖非法参数、短缓冲区、行填充、Bayer 转色、大小端及位深校验。

通用相机以 5 FPS 为目标，连续取流 **600.04 秒**，收到 **2985 张完整图像**，平均 **4.975 FPS**。相机发送记录与客户端收帧数一致。丢包、接收失败、缓冲区不足、坏帧、旧帧和等待超时均为 0。

| 想复核的内容 | 从 CameraSDK 源码目录执行 |
| --- | --- |
| 编译、安装、离线测试 | `python tools/build.py` |
| 七台虚拟相机的触发与图像核对 | `python tests/profiles.py` |
| 超时、占用、断线与恢复 | `python tests/faults.py` |
| 10 分钟连续取流 | `python tests/soak.py` |
| 解压到新目录并编译示例 | `python tools/package.py` |

[本轮测试数据](26-CameraSDK验收/results.json)　·　[700 次触发明细](26-CameraSDK验收/triggers.csv)　·　[连续取流记录](26-CameraSDK验收/preview.log)　·　[独立示例输出](26-CameraSDK验收/from-cpp.bmp)

本轮验收范围是 Windows x64 和本机 Webots 虚拟相机。真实厂商设备、硬件触发、CameraViewer 图形界面和 PLC 逐槽联动留给后续阶段。VisionStation V2.0 现有流程保持不变。
