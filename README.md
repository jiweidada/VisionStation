# VisionStation

用 C++17、Qt Widgets 和 OpenCV 实现的四工位载盘缺件检测上位机。第一版支持离线批量检测，仓库包含 16 张 Webots 仿真图片，覆盖四个槽位的全部有件、缺件组合。

![第 4 张待检样本，1、3 号槽缺件](tests/samples/tray_missing_parts/tray_004.png)

## 运行第一批样本

1. 在 CLion 打开项目根目录，选择 Visual Studio x64 工具链和 Ninja。
2. 配置下方依赖，编译并运行 `VisionStation`。命令行程序的目标名为 `VisionStationCli`。
3. 保留默认样本目录和四工位标准配方，点击“启动检测”。程序用满盘参考图 `tray_001.png` 标定一次，再按文件名顺序处理整批图片。
4. 预期结果为 1 盘合格、15 盘缺件、0 张处理异常。选择第 4 行，应看到 1、3 号槽标红，2、4 号槽标绿。

点击“打开结果目录”可查看本批标注图和 `results.csv`。每次运行使用单独目录。读取或检测失败时记录原因并继续下一张，存图失败单独记录，保留已有判定。

## Windows 构建

本地验证环境使用 Visual Studio 2022 x64、CMake 3.21 以上、Ninja、Qt 6.5.3 MSVC 和 OpenCV 4.12.0。仓库不包含 Qt 和 OpenCV 二进制文件。

从 [OpenCV 4.12.0 官方发布页](https://github.com/opencv/opencv/releases/tag/4.12.0) 下载 Windows 包，解压后按下表放置依赖。保留对应的许可证文件。

| 官方包中的文件 | 工程内的目录 |
| --- | --- |
| `opencv/build/include/opencv2/` | `third_party/opencv/include/opencv2/` |
| `opencv/build/x64/vc16/lib/opencv_world4120*.lib` | `third_party/opencv/lib/x64-win64/` |
| `opencv/build/x64/vc16/bin/opencv_world4120*.dll` | `third_party/opencv/bin/x64-win64/` |

也可将 `OpenCV_DIR` 指向含有 `OpenCVConfig.cmake` 的目录，并确保运行时能找到对应 DLL。使用自定义 Qt 路径时，通过 `CMAKE_PREFIX_PATH` 指定 MSVC 套件目录。

在已加载 MSVC x64 环境且可使用 Ninja 的终端中运行以下命令。请按本机修改 Qt 路径。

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

## 代码导航

| 目录 | 职责 |
| --- | --- |
| [src/ui](src/ui) | Qt 主窗口、后台线程和界面通知 |
| [src/batch](src/batch) | 固定任务清单、串行调度、记录每张图的读图、检测和保存状态 |
| [src/execution](src/execution) | 图像读写、批次目录和 CSV 明细 |
| [algorithms/tray_missing_parts](algorithms/tray_missing_parts) | 定位零件、匹配槽位、标注缺件 |
| [tests](tests) | 样本、槽位匹配和批次异常处理测试 |

当前检测参数适用于固定机位和这组仿真图片。更换机位、图像尺寸或照明后需要重新标定，并复核灰度阈值、匹配距离和标注半径。
