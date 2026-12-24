# CameraSDK 1.0.0

在 Windows x64 上用 C 或 C++ 连接独立的 GigE Vision 虚拟相机。应用程序只需要接入 CameraSDK。设备端运行 Webots 和 VirtualCamera，客户端通过网络直接收图。VisionStation、PLC 和数据库都可以保持关闭。

## 先拍一张

1. 在相机端双击 `D:\AutomationLab\simulation\VirtualCameraLab\SelectCamera.cmd`，选择一个型号，等终端显示 `GVCP ready`。
2. 双击 SDK 目录里的 `TakePhoto.cmd`。默认连接 `127.0.0.1`，照片保存在同目录的 `captures` 文件夹。
3. 想看每秒收了几帧，在解压目录打开 PowerShell，运行下面的命令。用源码目录时，先进入 `dist`。

```powershell
.\bin\CameraSample.exe list
.\bin\CameraSample.exe shot 127.0.0.1 chip.bmp
.\bin\CameraSample.exe preview 127.0.0.1 10
```

`shot` 保存 24 位 BMP，指定同名文件会覆盖旧图。`preview` 在终端输出连续取流计数和异常统计。应用要显示画面时，可以逐帧取出 RGB 像素。一次只能有一个程序控制同一台相机。

## 在自己的项目里用

保留整个 SDK 目录。公共头文件位于 `include/camera_sdk`，导入库位于 `lib`，动态库在 `bin`。应用无需安装 Aravis、Webots、Qt、Python 或 OpenCV。示例程序使用 MSVC x64 运行库，适用于已装 Visual C++ 2015–2022 x64 运行库的 Windows 机器。

```cmake
cmake_minimum_required(VERSION 3.21)
project(MyApp LANGUAGES CXX)
find_package(CameraSDK 1 CONFIG REQUIRED)
add_executable(MyApp main.cpp)
target_link_libraries(MyApp PRIVATE CameraSDK::CameraSDK)
camerasdk_copy_runtime(MyApp)
```

配置项目时传入 `-DCMAKE_PREFIX_PATH=D:/AutomationLab/sdk/CameraSDK/dist`，或者替换成解压后的目录。最后一行把运行需要的 DLL 放到应用程序旁边。也可以进入随包提供的 `examples` 单独编译示例。使用全新的工程生成目录可避免加载旧版本。

```powershell
cmake -S examples -B build-example -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$PWD"
cmake --build build-example --config Release
```

## C++17 拍照示例

```cpp
#include <camera_sdk/Camera.hpp>
#include <iostream>
using namespace camerasdk;
using namespace std::chrono_literals;

int main() try {
    auto devices = CameraManager::discover(400ms, "127.0.0.1");
    if (devices.size() != 1) return 1;
    auto camera = CameraManager::open(devices.front());
    auto limits = camera->capabilities();
    auto p = camera->parameters();
    p.exposureUs = 10000;
    if (limits.gainInDb) p.gainDb = 0;
    auto actual = camera->setParameters(p);
    auto frame = camera->captureOne(2500ms);
    camera->close();

    auto rgb = toRgb8(*frame);
    std::cout << frame->serial << "  " << frame->width << "x" << frame->height
              << "  " << actual.exposureUs << " us  " << rgb.size() << " bytes\n";
    return 0;
} catch (const CameraError& e) {
    std::cerr << e.code() << "  " << e.what() << '\n';
    return 1;
}
```

## 调试时常用的接口

| 需要做什么 | 调用方式 | 注意事项 |
| --- | --- | --- |
| 找到设备 | `CameraManager::discover()` | 默认只在本机回环网络枚举。指定数字 IPv4 地址可定向查询。 |
| 防止连错设备 | `open(ip, serial)`、`openBySerial(serial)` | 按序列号打开要求枚举结果唯一。两台相机序列号相同时，指定 IP 和序列号。 |
| 读取能力 | `capabilities()` | 返回传感器尺寸、区域对齐步长、像素格式、曝光、增益、帧率和软件触发能力。步长为 0 表示没有可靠步长。 |
| 调曝光、增益和区域 | `parameters()`、`setParameters(p)` | 先读当前值，再改所需字段。曝光单位为微秒。增益单位不明时 `gainInDb=0`，保留原来的 NaN。 |
| 拍单张 | `captureOne(2500ms)` | 每次调用发一次软件触发，返回完整的一帧。请求失败后不会自行再次触发。 |
| 连续取流 | `startStream()`、`readFrame(2s)`、`stopStream()` | 预览时先停流再拍照或改参数。可在采集线程调用，避免阻塞界面。 |
| 读取统计 | `stats()` | 交付帧、软件触发、超时、坏帧、旧帧、重连次数和底层流统计在同一对象上累计。 |
| 断线后恢复 | `reconnect(5s)` | 核对原地址、厂商、型号和序列号，恢复上次有效配置，创建新会话。恢复后处于空闲状态。 |
| 只为预览自动恢复 | `readFrameWithRecovery(2s, 5s)` | 遇到断线时尝试重连、重新开流并读一帧。普通读超时会直接报错。 |
| 释放相机 | `close()` | 可打断等待中的取帧，可重复关闭。其他线程退出后再销毁对象。 |

切换位深可能改变可用增益范围。一次提交像素格式和目标增益，SDK 会按新格式检查上限，写入后读回。写入中途失败会尝试恢复旧配置。若恢复也失败，设备进入断线状态，须重新连接。

## 图像归谁保管

`CameraFrame` 是只读共享指针。SDK 复制已完成的帧再归还接收缓冲区。相机关闭后，只要还持有帧对象，`data` 指针就有效。原始数据按 `size` 字节保留，行距为 `strideBytes`。记录图像时一并保存 `serial`、`sessionId`、`frameId`、`deviceTimeNs`、偏移、宽高、PFNC 格式和 `bigEndian`。会话编号在当前进程内递增，设备重启后时间戳可能从头开始。

`toRgb8(*frame)` 生成紧凑的 RGB 字节，支持 RGB8、Mono8/10/12、BayerRG8/10/12。10 位和 12 位按每像素 16 位非打包格式处理。需要保留量测精度时，请用原始数据。

纯 C 项目包含 `<camera_sdk/camera.h>`，先核对 `vsc_abi_version()`。调用失败后在同一线程读取 `vsc_last_error()`。成功收到的每帧用 `vsc_release_frame` 释放一次，关闭设备后调用 `vsc_destroy` 释放句柄。不要用应用端的 free 或 delete 释放 SDK 内存。

## 接到工位前要注意什么

同一相机对象一次只执行一个采集或参数操作。并发调用会返回 `VSC_BUSY`。`stopStream` 和 `close` 可以中断等待。超时参数为 1～600000 毫秒，限定的是等帧或重连搜索的时间。首次建流、底层控制命令、超时后的在线探测和关闭流另需时间。

| 错误 | 建议处理 |
| --- | --- |
| `VSC_OUT_OF_RANGE` / `VSC_UNSUPPORTED` | 按相机实际能力修正参数，特别注意格式对应的增益上限。 |
| `VSC_WRONG_MODE` / `VSC_BUSY` | 停止预览或等待本次操作结束，确认没有其他客户端占用设备。 |
| `VSC_TIMEOUT` / `VSC_BAD_FRAME` / `VSC_STALE_FRAME` | 本次拍照没有交付可用图片。保持当前槽位，由工位决定是否重拍。 |
| `VSC_DISCONNECTED` | 先恢复设备，再确认工位状态。不要把预览恢复逻辑用于生产补拍。 |
| `VSC_IDENTITY_MISMATCH` | 核对相机身份和地址，避免把替换设备当成原设备。 |
| `VSC_CANCELLED` / `VSC_CLOSED` | 停止当前采集循环，等待线程结束再释放句柄。 |

本版已对 Webots 虚拟设备设计并测试。设备侧负责型号模拟。真实工业相机、厂商私有功能、外部硬件触发及 PLC 逐槽联动需要单独验证。

## 从源码编译和测试

以下命令在源码根目录执行。开发环境使用 VS 2022 的 C++ 桌面开发工具、CMake 和 Python 3.11。首次构建从仓库内的 `simulation/VirtualCameraLab` 的 UCRT64 缓存和 Webots 目录提取开发依赖到 `.deps`。也可运行 `python tools/prepare.py --aravis <UCRT64目录> --support <补充运行库目录>` 准备。后续独立构建使用本地依赖。

```powershell
python tools/build.py
python tests/profiles.py
python tests/faults.py
python tests/soak.py
```

第一条编译 DLL、安装到 `dist`，再用安装包编译独立示例和 C/C++ 测试并执行离线检查。后三条需要已构建好的仓库内的 `simulation/VirtualCameraLab`、Webots、NumPy 和 Pillow。测试程序会启动独立测试场景，请确保相应回环地址的 3956 端口空闲。默认分别使用 127.0.0.1、127.0.0.3 和 127.0.0.2。测试记录保存在 `build` 下各自的运行目录。

SDK 内部动态调用 Aravis 0.8.36，并随包附带对应 UCRT64 运行库和本机可用的第三方许可文件。请保留 `bin` 和 `licenses` 的内容。
