# AutomationLab

在 Webots 中运行一条电子件检测线，用 C++ 和 Qt 上位机完成拍照、检测、分拣和历史追溯。

**第一次体验建议从 SOIC-16 的一盘开始。** 载台把 16 个槽位依次送到镜头下方。上位机确认每一张原图保存成功后，PLC 才让载台移往下一槽。整盘拍齐并回零后，上位机提交检测结果，工位再把合格盘送回输送带，或把不合格盘放到 NG 暂存台。

[第五阶段实测记录](docs/项目规划与调研/28-CameraSDK接入VisionStation-第五阶段验收.md) · [版本记录](CHANGELOG.md) · [相机接入说明](apps/VisionStation/docs/camera-line.md) · [通信协议](apps/VisionStation/docs/webots-modbus.md)

![Pico 开发板六盘联机检测结果](docs/项目规划与调研/28-CameraSDK接入验收/pico.png)

## 目录导航

`apps/` 存放上位机和独立调试软件，`sdk/` 存放可独立安装的设备接口库，`simulation/` 存放 Webots 产线、虚拟设备与工件模型。设计和验收资料集中在 `docs/`。从旧版升级时请先看[目录迁移说明](CHANGELOG.md#v211)。

## 各模块如何配合

```text
                      VisionStation
                工位调度、检测、任务恢复
               /          |             \
        Modbus TCP    CameraSDK        MySQL
        位置与确认     软件触发和取图     结果与追溯
             |             |
         模拟 PLC      GigE Vision
             |             |
       Webots 产线 ── 固定顶视相机
           XY 载台、夹具、机械臂、输送带

    CameraViewer ── CameraSDK ── 独立虚拟相机
```

| 目录 | 用途 |
|---|---|
| [VisionStation](apps/VisionStation/README.md) | Qt 上位机、OpenCV 检测与量测、Modbus 通信、MySQL 追溯 |
| [CameraSDK](sdk/CameraSDK/README.md) | 独立相机库，包含 C 接口、C++ 封装、示例和测试 |
| [CameraViewer](apps/CameraViewer/README.md) | 独立相机调试程序，支持预览、触发、参数调整和存图 |
| [VirtualCameraLab](simulation/VirtualCameraLab/README.md) | 虚拟 GigE Vision 设备、参考型号库、取流与故障试验 |
| [ProductionLine](simulation/ProductionLine/电子件产线.md) | Webots 世界、模拟 PLC 和产线控制器 |
| [ElectronicsTray](simulation/ElectronicsTray/README.md) | 载盘、工件网格、槽位坐标及模型生成工具 |
| [项目规划与调研](docs/项目规划与调研/) | 设计、试验及各阶段验收证据 |
| [项目知识库](docs/项目知识库/VisionStation-项目知识库.md) | 项目背景与早期设计说明 |

这些目录共同使用相对路径。请克隆整个仓库，并在根目录执行下文命令。历史资料保留编写时的版本、机器路径和实验记录，当前构建以本页及各模块源码为准。

## 从干净的 Windows 工作区构建

验证环境为 Windows x64、Visual Studio 2022 C++ 桌面工具、CMake 3.21 以上、Ninja、PowerShell 7.2 以上和 Python 3.11。请使用已经加载 MSVC x64 环境的 PowerShell，并让 `cmake`、`ctest`、`ninja`、`python` 可从命令行找到。

| 外部组件 | 准备方法 |
|---|---|
| Webots R2027a | 通过 `WEBOTS_HOME` 指向本机的完整安装目录，未设置时默认使用仓库根目录的 `Webots/`，含 `msys64/ucrt64`、`include/controller` 和 `lib/controller`。 |
| Qt 6.5.3 MSVC x64 | 需要 Widgets、Concurrent、Test、Network、Serial Bus、Serial Port、SQL、SVG、对应插件和同版本 Qt Sources。后者用于构建 MySQL 驱动。 |
| OpenCV 4.12.0 | 按 [上位机构建说明](apps/VisionStation/README.md#windows-构建) 放入 `apps/VisionStation/third_party/opencv/`。 |
| MySQL 8.4 | 构建只需要客户端开发文件。可执行 `pwsh -File apps/VisionStation/tools/Setup-MySql.ps1 -SdkOnly` 准备项目指定的开发包。实际生产配置详见 [MySQL 指南](apps/VisionStation/docs/mysql.md)。 |
| Aravis 与 Python 库 | 按下方顺序构建。虚拟相机脚本优先使用本地缓存，首次缺包时按固定版本获取并校验。 |

### 1. 构建虚拟相机、SDK 和调试软件

把 Qt 路径改成本机 MSVC 套件目录。已经具备 Python 依赖时可以跳过安装命令。

```powershell
$env:QT_ROOT = 'D:/Qt6/6.5.3/msvc2019_64'
if (!$env:WEBOTS_HOME) { $env:WEBOTS_HOME = (Resolve-Path ./Webots).Path }
python -m pip install -r simulation/VirtualCameraLab/requirements.txt
python simulation/VirtualCameraLab/build.py
python sdk/CameraSDK/tools/build.py
python apps/CameraViewer/tools/build.py --qt "$env:QT_ROOT"
```

编译 SDK 后得到 `sdk/CameraSDK/dist`，上位机和 CameraViewer 共用这个安装目录。SDK 构建会另行编译示例并执行离线测试。Viewer 也会在构建后运行自己的 Qt 测试。

### 2. 编译产线控制器和上位机

```powershell
pwsh -File simulation/ProductionLine/controllers/ElectronicsLine/build.ps1
cmake -S apps/VisionStation -B apps/VisionStation/build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON "-DCMAKE_PREFIX_PATH=$env:QT_ROOT"
cmake --build apps/VisionStation/build/release --parallel 5
ctest --test-dir apps/VisionStation/build/release -C Release --output-on-failure
```

使用其他独立世界时，在 Webots 的控制器编辑器中编译对应的 Makefile 工程。例如四孔圆件使用 `simulation/ProductionLine/controllers/TrayTransfer`，电子件载盘预览使用 `simulation/ElectronicsTray/controllers/TrayView` 或 `TraySet`。

### 3. 启动工位

1. 首次使用正式上位机时，按 [MySQL 指南](apps/VisionStation/docs/mysql.md) 配置本机工位数据库。仅运行下方自动化测试时无需启动正式数据库。
2. 在 Webots 打开 [SOIC-16 生产世界](simulation/ProductionLine/worlds/soic16_line.wbt) 并运行。更新控制器后需要重载世界。
3. 启动 `apps/VisionStation/build/release/VisionStation.exe`，选择「Webots 联机分拣」「SOIC-16」和 1 盘，点击「启动检测」。
4. 勾选「跟随最新」查看逐槽原图。最后一槽确认后等待回零，再查看整盘结论和放盘回执。

工位相机随生产世界启动。不要同时占用同一相机。要单独试不同型号，可以运行 [选择相机型号](simulation/VirtualCameraLab/SelectCamera.cmd)，再启动 `apps/CameraViewer/dist/CameraViewer.exe`。

## 如何复验异常恢复

以下命令在仓库根目录执行。测试为每次运行准备独立的世界与采集目录。保持 `VISION_MYSQL_TEST_CONFIG` 未设置时，逐槽联调用临时 SQLite 测试库。MySQL 联调需单独创建隔离测试库，见[复测方法](apps/VisionStation/docs/camera-line.md)。

```powershell
Push-Location simulation/VirtualCameraLab
try { python -m unittest discover -s tests } finally { Pop-Location }
python simulation/VirtualCameraLab/accept.py --count 5
pwsh -File simulation/ProductionLine/controllers/ElectronicsLine/build.ps1 -Acceptance -Output "$PWD/apps/VisionStation/build/camera-line/ElectronicsLine.exe"
python apps/VisionStation/tests/camera_line.py --build apps/VisionStation/build/release --delay --tamper
python apps/VisionStation/tests/camera_line.py --build apps/VisionStation/build/release --missing-camera --fail-event
python simulation/ProductionLine/controllers/ElectronicsLine/tests/verify_line.py --product pico --ui apps/VisionStation/build/release/VisionStation.exe --recover
```

第 5 槽超时时，确认张数应保持为 4。恢复前替换第 2 张原图，系统应拒绝继续。还原后，只重拍未确认的当前槽。测试再核对采集时间戳、原图像素和整盘判定次数。

## 版本管理约定

- 一次联动修改涉及控制器、SDK 和上位机时，将配套代码、必要模型和测试一同提交。用版本标签定位完整组合。
- 仿真场景依赖两个 `meshes/` 目录下的 Wavefront OBJ 网格和隐藏的 `.wbproj` 文件。上位机回归还依赖 `apps/VisionStation/tests/samples/`。这些都是输入文件。
- 本地安装环境、依赖缓存、构建产物、工位配置与密码、运行数据库和新产生的采集结果由各机器管理。验收目录只保留设计资料和固定的测试证据。
- 设计文档的 PDF 打印版和同名 Markdown、HTML 放在一起。临时克隆、渲染中间文件和验收日志放在仓库外的临时目录。
- 设备型号是仿真参考配置。本次验证覆盖 Webots 和本机回环网络，实物相机、硬件触发和现场网络还需要单独验收。
