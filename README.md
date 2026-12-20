# VisionStation · 四工位载盘缺件检测上位机

使用 C++17、Qt 6 Widgets 和 OpenCV 实现。操作员可以批量检查一个文件夹，也可以通过 Modbus TCP 与 Webots 模拟 PLC 逐盘拍照、检测并分拣。两种入口共用同一套缺件检测、逐图状态记录和结果保存逻辑。

![Qt 上位机联调实测，第三盘缺少一、三号零件](docs/images/online.png)

**仓库范围**　本仓库包含上位机源码、16 张离线样本、载台标定参考图、协议说明和测试。离线检测和默认测试可独立运行。联机采集与设备调试另需配套的 FirstCamera 仿真工程和 TrayTransfer 控制器。

## 离线运行

1. 在 CLion 打开项目根目录，选择 Visual Studio x64 工具链和 Ninja。
2. 配置下方依赖，编译并运行 `VisionStation`。命令行程序的目标名为 `VisionStationCli`。
3. 保留默认样本目录和四工位标准配方，点击“启动检测”。程序用满盘参考图 `tray_001.png` 标定一次，再按文件名顺序处理整批图片。
4. 预期结果为 1 盘合格、15 盘缺件、0 张处理异常。选择第 4 行，应看到 1、3 号槽标红，2、4 号槽标绿。

点击“打开结果目录”可查看本批标注图和 `results.csv`。每次运行在可执行文件旁的 `results/` 下新建目录。缺件判为 NG，离线读图或检测失败记为 ERROR 并继续下一张，联机时该盘留在载台并报警。存图失败单独记录，保留已有判定。

## Webots 联机分拣

1. 用 Webots 打开同级工程 `FirstCamera/worlds/tray_pockets.wbt` 并运行仿真。若升级前已打开旧控制器，需要先重新加载世界。看到 `PLC ready` 后可启动采集。
2. 在上位机顶部选择“Webots 联机分拣”。默认选用“气缸载台”满盘参考图，输入本批盘数，点击“启动检测”。
3. 上位机通过本机 Modbus TCP 下发任务。控制器在每盘拍照后保持夹紧，上位机读取本盘原图，完成 OpenCV 检测并回传批次号、照片序号和判定。机械臂将 OK 盘放回输送带，NG 盘放入下一个空位。机械臂退回、输送完成后才处理下一盘。
4. 刚加载场景时选 3 盘，依次应为缺 3 号、满盘、缺 1 和 3 号。从初始场景连续检测 6 盘时，A、C、E 依次放到 NG 台 01、02、03，B、D、F 回线。分批运行时余料和暂存位延续，重置仿真后恢复六盘。

点击停止会等当前盘完成检测和分拣，保留已处理的结果。选择「设备调试 → 进入手动」可单独操作机械臂、夹爪、气缸、相机和输送带。控制器执行互锁检查，界面显示拒绝原因。退出调试前请先恢复工位并切回自动。

默认端口为 `127.0.0.1:1502`。命令和状态走 Modbus TCP，原图通过本机批次目录交接。端口、目录配置和互锁复现见[联机协议与故障处理](docs/webots-modbus.md)。

## Windows 构建

本地验证环境使用 Visual Studio 2022 x64、CMake 3.21 以上、Ninja、Qt 6.5.3 MSVC（Widgets、Network、Serial Bus 和 Serial Port）和 OpenCV 4.12.0。仓库不包含 Qt 和 OpenCV 二进制文件。

从 [OpenCV 4.12.0 官方发布页](https://github.com/opencv/opencv/releases/tag/4.12.0) 下载 Windows 包，解压后按下表放置依赖。保留对应的许可证文件。

| 官方包中的文件 | 工程内的目录 |
| --- | --- |
| `opencv/build/include/opencv2/` | `third_party/opencv/include/opencv2/` |
| `opencv/build/x64/vc16/lib/opencv_world4120*.lib` | `third_party/opencv/lib/x64-win64/` |
| `opencv/build/x64/vc16/bin/opencv_world4120*.dll` | `third_party/opencv/bin/x64-win64/` |

也可将 `OpenCV_DIR` 指向含有 `OpenCVConfig.cmake` 的目录，并确保运行时能找到对应 DLL。使用自定义 Qt 路径时，通过 `CMAKE_PREFIX_PATH` 指定 MSVC 套件目录。

在已加载 MSVC x64 环境且可使用 Ninja 的 PowerShell 中运行以下命令。请按本机修改 Qt 路径。

```powershell
cmake --preset msvc-debug -DCMAKE_PREFIX_PATH="D:/Qt6/6.5.3/msvc2019_64"
cmake --build --preset msvc-debug
ctest --preset msvc-debug
.\build\msvc-debug\VisionStation.exe
```

仅构建控制台与算法测试时，可在配置命令中加入 `-DBUILD_UI=OFF`。批量检测命令示例为

```powershell
.\build\msvc-debug\VisionStationCli.exe --batch .\tests\samples\tray_missing_parts
```

## 代码与验证

| 目录 | 职责 |
| --- | --- |
| [StationWindow](src/ui/StationWindow.cpp) · [BatchWorker](src/ui/BatchWorker.cpp) | Qt 主线程处理交互，工作线程串行处理图片，通过信号通知界面 |
| [PlcProtocol](src/ui/PlcProtocol.cpp) · [PlcClient](src/ui/PlcClient.cpp) | 编解码寄存器、提交批次、轮询逐盘请求、回传判定并等待分拣完成 |
| [ManualDialog](src/ui/ManualDialog.cpp) | 模式切换、19 个手动动作、设备位置与互锁提示 |
| [src/batch](src/batch) | 固定任务清单、串行调度、记录每张图的读图、检测和保存状态 |
| [src/execution](src/execution) | 图像读写、批次目录和 CSV 明细 |
| [algorithms/tray_missing_parts](algorithms/tray_missing_parts) | 定位零件、匹配槽位、标注缺件 |
| [tests](tests) | 样本、槽位匹配、批次异常、协议和界面测试 |

默认配置包含 9 项 CTest 测试，覆盖四槽 16 种有无组合、坏图与中途停止、文件读写、Qt 批次流程及 PLC 报文校验。协议测试在内存中构造寄存器，无需连接 Webots。涉及实际仿真动作的手动调试测试需在独立工位运行。

当前算法从满盘参考图标定槽位，用亮度和连通域中心匹配零件。样本只覆盖固定机位下的功能验证。更换机位、图像尺寸或照明后需要重新标定，并复核灰度阈值、匹配距离和标注半径。
