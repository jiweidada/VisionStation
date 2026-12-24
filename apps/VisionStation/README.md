# VisionStation · 载盘视觉检测与分拣

**上位机界面**　主窗口、看图工具和历史复盘使用浅色主题。红框提示 NG，琥珀色提示异常，图像内容与判定保持原样。[配色、图标与界面复测](docs/appearance.md)

**V2.0 稳定性优化**　上位机会核对分拣反馈，等数据提交后再发布 CSV。复检前会检查原图是否被换过。历史查询可按配方名称和版本筛选，操作日志可以直接搜「启动检测」。[七项改动和复测方法](docs/stability.md)

**V2.0 第五、六阶段**　从「报警与日志」查看异常发生时间、处理经过和关联批次。进入「配方管理」新建、对比或恢复版本。在「历史查询」中打开本机已完成批次，点「换配方复检」，用同一批原图查看哪些细节和判定发生了变化。[操作步骤与数据库升级说明](docs/management.md)

**V2.0 第四阶段**　点击上位机右下角的「历史查询」，按批次、产品、时间、配方版本、缺陷等条件筛选。双击批次，查看哪一盘、哪个槽位出了问题，切换原图和标注图，再核对量测与分拣回执。[历史查询和复盘方法](docs/history.md)

**V2.0 第三阶段**　联机断线时保留当前任务并尝试重连。重新打开上位机时，使用「任务恢复」核对上次未结束的批次。确认状态一致后可以接续原批次。设备重置、盘号不符或证据不足时交给操作员处理。[恢复操作和复验方法](docs/recovery.md)

C++17、Qt 6 Widgets 和 OpenCV 实现的工业视觉上位机。保留四孔圆件的整盘单拍，新增四款电子件的逐槽拍照、整盘检测和分拣。离线和联机共用检测代码。联机时每盘只回传一次判定。

**Camera SDK 联机采集**　新版电子件工位通过 Modbus 报告槽位，通过 GigE Vision 发图。上位机在槽位停稳后触发相机。每保存一张原图并记录帧信息，平台才能移动到下一槽。超时时请先核对工位，再从「任务恢复」继续。[使用、编译和故障试验](docs/camera-line.md)

Qt 上位机默认连接 **MySQL 8.4 社区版**。每盘结果提交后才回传判定，放盘回执单独保存。原图、标注图和 CSV 保留在磁盘上。旧版 SQLite 文件仍可从「历史查询」只读打开。[安装、查库与迁移旧数据](docs/mysql.md)

![4056 充电板实测，D 盘 02 槽芯片装反，整盘进入 NG 台 03 位](docs/images/charger-inspection.png)

## 四款电子件

| 配方 | 每盘张数 | 典型缺陷 | 量测项 | PLC 端口 |
|---|---:|---|---|---:|
| Pico 开发板 | 2 | USB 漏装或偏位、BOOTSEL 键漏装 | 安装孔横纵中心距 | 1511 |
| 4056 充电板 | 4 | 电容漏装、充电芯片装反或漏装 | 安装孔横纵中心距 | 1512 |
| SOIC-16 | 16 | 缺脚、弯脚、方向反转 | 引脚外跨距、相邻脚距 | 1513 |
| LQFP-48 | 12 | 缺脚、弯脚、旋转错装 | X/Y 外跨距、相邻脚距 | 1514 |

1. 运行 `VisionStation`，选择电子件配方。离线测试直接使用仓库内的 [Webots 原图](tests/samples/electronics)。每个产品目录含六个 `tray_###` 子目录，也可单选其中一盘。
2. 默认同时做缺陷检测与量测，也可分别运行。选“公差”可调整当前参数。完整测试每款产品均为 A 盘合格、B 至 F 盘 NG。展开右侧载盘行可查看有问题的槽号和原因。单击子项可在整盘缩略图中定位，双击子项或单击任一缩略图可打开大图。滚轮缩放、左键拖动、双击复位。详见[逐槽回看](docs/electronics.md#逐槽回看)。
3. 联机另需 `simulation/` 下的 `ProductionLine` 与 `ElectronicsTray` 仿真工程。打开 `simulation/ProductionLine/worlds/<产品键>_line.wbt`，产品键依次是 `pico`、`charger`、`soic16` 和 `lqfp48`。运行仿真，选择相同配方和“Webots 联机分拣”，设置盘数并启动。控制器升级后需要先重载世界。工位自带相机，无需另开相机演示程序或按 D 键。
4. 机械臂放盘，气缸夹紧，XY 载台移到每个槽位拍照。空槽保留一张图。拍齐、回零并发布目录后，上位机一次读完整盘，再逐槽检测。任何一槽 NG 就整盘暂存，全部合格才回输送带。损坏或缺失的图片触发异常，工位保持夹紧。确认进给和暂存计数后再记录去向。

命令行可独立复测，例子使用 SOIC-16，可将 `both` 改为 `defect` 或 `measure`。

```powershell
.\build\msvc-debug\VisionStationCli.exe --electronics soic16 both .\tests\samples\electronics\soic16
```

每次检测生成独立的结果目录。`results.csv` 按盘汇总，`slots.csv` 关联各槽的原图和标注，`findings.csv` 记录缺陷与位置，`measurements.csv` 给出毫米值和上下限。电子件联机时 `placements.csv` 另记 PLC 批次、实物盘号和确认去向。参见[电子件实测与复验指南](docs/electronics.md)和[通信协议](docs/webots-modbus.md)。样本来自固定机位的仿真，量测公差仅用于这些模型。

## 四孔圆件 · 离线运行

![四孔圆件联机实测，第三盘缺少一、三号零件](docs/images/online.png)

1. 在 CLion 打开项目根目录，选择 Visual Studio x64 工具链和 Ninja。
2. 配置下方依赖，编译并运行 `VisionStation`。命令行程序的目标名为 `VisionStationCli`。
3. 保留默认样本目录和四工位标准配方，点击“启动检测”。程序用满盘参考图 `tray_001.png` 标定一次，再按文件名顺序处理整批图片。
4. 预期结果为 1 盘合格、15 盘缺件、0 张处理异常。选择第 4 行，应看到 1、3 号槽标红，2、4 号槽标绿。

点击“打开结果目录”可查看本批标注图和 `results.csv`。每次运行在可执行文件旁的 `results/` 下新建目录。缺件判为 NG，离线读图或检测失败记为 ERROR 并继续下一张，联机时该盘留在载台并报警。存图失败单独记录，保留已有判定。

## 四孔圆件 · Webots 联机分拣

1. 用 Webots 打开仿真工程 `simulation/ProductionLine/worlds/tray_pockets.wbt` 并运行仿真。若升级前已打开旧控制器，需要先重新加载世界。看到 `PLC ready` 后可启动采集。
2. 在上位机顶部选择“Webots 联机分拣”。默认选用“气缸载台”满盘参考图，输入本批盘数，点击“启动检测”。
3. 上位机通过本机 Modbus TCP 下发任务。控制器在每盘拍照后保持夹紧，上位机读取本盘原图，完成 OpenCV 检测并回传批次号、照片序号和判定。机械臂将 OK 盘放回输送带，NG 盘放入下一个空位。机械臂退回、输送完成后才处理下一盘。
4. 刚加载场景时选 3 盘，依次应为缺 3 号、满盘、缺 1 和 3 号。从初始场景连续检测 6 盘时，A、C、E 依次放到 NG 台 01、02、03，B、D、F 回线。分批运行时余料和暂存位延续，重置仿真后恢复六盘。

点击停止会等当前盘完成检测和分拣，保留已处理的结果。选择「设备调试 → 进入手动」可单独操作机械臂、夹爪、气缸、相机和输送带。控制器执行互锁检查，界面显示拒绝原因。退出调试前请先恢复工位并切回自动。

默认端口为 `127.0.0.1:1502`。命令和状态走 Modbus TCP，原图通过本机批次目录交接。端口、目录配置和互锁复现见[联机协议与故障处理](docs/webots-modbus.md)。

## Windows 构建

本地验证环境使用 Visual Studio 2022 x64、CMake 3.21 以上、Ninja、Qt 6.5.3 MSVC（Widgets、Network、Serial Bus、Serial Port、SQL、SVG、QSQLITE 和 QSvg 插件及同版本 Qt Sources）、MySQL 8.4 和 OpenCV 4.12.0。Windows 构建会编译 QMYSQL 并复制驱动及客户端运行库。仓库不包含这些第三方二进制文件。

从 [OpenCV 4.12.0 官方发布页](https://github.com/opencv/opencv/releases/tag/4.12.0) 下载 Windows 包，解压后按下表放置依赖。保留对应的许可证文件。

| 官方包中的文件 | 工程内的目录 |
| --- | --- |
| `opencv/build/include/opencv2/` | `third_party/opencv/include/opencv2/` |
| `opencv/build/x64/vc16/lib/opencv_world4120*.lib` | `third_party/opencv/lib/x64-win64/` |
| `opencv/build/x64/vc16/bin/opencv_world4120*.dll` | `third_party/opencv/bin/x64-win64/` |

也可将 `OpenCV_DIR` 指向含有 `OpenCVConfig.cmake` 的目录，并确保运行时能找到对应 DLL。使用自定义 Qt 路径时，通过 `CMAKE_PREFIX_PATH` 指定 MSVC 套件目录。

在已加载 MSVC x64 环境且可使用 Ninja 的 PowerShell 7.2 以上版本运行以下命令。请按本机修改 Qt 路径。首次执行安装脚本会下载 MySQL 社区版、创建本机实例和独立工位账号。仅编译时可用 `-SdkOnly`。

```powershell
pwsh -File .\tools\Setup-MySql.ps1
cmake --preset msvc-debug -DCMAKE_PREFIX_PATH="D:/Qt6/6.5.3/msvc2019_64"
cmake --build --preset msvc-debug
ctest --preset msvc-debug
.\build\msvc-debug\VisionStation.exe --check-database | Out-Host
.\build\msvc-debug\VisionStation.exe
```

仅构建控制台与算法测试时，可在配置命令中加入 `-DBUILD_UI=OFF`。批量检测命令示例为

```powershell
.\build\msvc-debug\VisionStationCli.exe --batch .\tests\samples\tray_missing_parts
```

### 单独编译和测试 PLC 通信

`StationLink` 负责设备通信。只调试协议时，可以在独立目录构建通信库和寄存器测试，无需安装 OpenCV、Qt Widgets 或启动 Webots。

```powershell
cmake -S . -B build/communication -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_COMMUNICATION_ONLY=ON -DCMAKE_PREFIX_PATH="D:/Qt6/6.5.3/msvc2019_64"
cmake --build build/communication
ctest --test-dir build/communication --output-on-failure
```

## 代码与验证

想从一次实际操作了解上位机，可以从[按下启动后，一盘产品是怎么完成分拣的](docs/station-controller.md)开始。文中给出断点位置和联机复测方法。

| 目录 | 职责 |
| --- | --- |
| [StationWindow](src/ui/StationWindow.cpp) · [StationLayout](src/ui/StationLayout.cpp) | 接收操作，显示检测进度、图片和分拣去向，组织窗口布局 |
| [StationController](src/application/StationController.cpp) | 协调启动、停止和收尾，等检测与联机任务都结束后才允许启动下一批 |
| [StationBatch](src/application/StationBatch.cpp) · [BatchWorker](src/application/BatchWorker.cpp) | 控制器接收每盘结果并统计，工作线程串行读图、检测和保存 |
| [StationSorting](src/application/StationSorting.cpp) | 控制器接收拍照通知、回传整盘判定，按放盘回执保存电子件分拣记录 |
| [StationPersistence](src/application/StationPersistence.cpp) · [src/database](src/database) | 独立写入线程、MySQL 连接、配方快照、逐盘事务和回执保存 |
| [HistoryRepository](src/database/HistoryRepository.cpp) · [历史界面](src/ui/history) | 独立只读查询、统计、CSV 导出、逐盘逐槽复盘和缺陷定位 |
| [StationManagement](src/ui/StationManagement.cpp) · [日志与配方界面](src/ui/management) | 主窗口入口、报警处置、版本对比与复检结果展示 |
| [Journal](src/database/Journal.cpp) · [RecipeStore](src/database/RecipeStore.cpp) · [Recheck](src/application/Recheck.cpp) | 三类记录的保存与检索、配方版本管理、按原盘序离线复检 |
| [RecoveryManager](src/recovery/RecoveryManager.cpp) · [StationRecovery](src/application/StationRecovery.cpp) · [RecoveryStore](src/database/RecoveryStore.cpp) | 重连后核对现场、还原原批次、保护中断进度 |
| [PlcProtocol](src/communication/PlcProtocol.cpp) · [PlcClient](src/communication/PlcClient.cpp) | 编解码寄存器、提交批次、轮询逐盘请求、回传判定并等待分拣完成 |
| [ProductCatalog](shared/Product.cpp) | 通信和检测共用产品编号、目录名、每盘槽位数和图像规格 |
| [ManualDialog](src/ui/ManualDialog.cpp) | 模式切换、19 个手动动作、设备位置与互锁提示 |
| [src/batch](src/batch) | 逐盘调度，校验整组输入，维护整盘和单槽的状态 |
| [src/execution](src/execution) | 图像读写、批次目录和 CSV 明细 |
| [algorithms/tray_missing_parts](algorithms/tray_missing_parts) | 定位零件、匹配槽位、标注缺件 |
| [algorithms/electronics](algorithms/electronics) | 电子件缺陷检测、尺寸量测、位置标注 |
| [ElectronicPanel](src/ui/ElectronicPanel.cpp) · [TrayMap](src/ui/TrayMap.cpp) | 配方、公差、载盘缺陷树、整盘缩略图和槽位联动 |
| [ImageViewer](src/ui/ImageViewer.cpp) · [ProductDialog](src/ui/ProductDialog.cpp) | 图像缩放、平移、缺陷定位和单件大图 |
| [tests](tests) | 样本、槽位匹配、批次异常、协议和界面测试 |

默认配置包含 29 项 CTest 测试，覆盖四槽 16 种有无组合、电子件 204 张图片的三种检测配置、不完整载盘、坏图与中途停止、Qt 批次流程、逐槽回看及 PLC 报文校验。[控制器测试](tests/StationControllerTest.cpp)验证开批和判定前的提交、断线与写入失败。[SQLite 重开测试](tests/StationDatabaseTest.cpp)让子进程在第 3 盘提交后直接退出，再由父进程独立查库。[恢复测试](tests/RecoveryTest.cpp)覆盖断线、进程重启、设备重置和核对时写库失败。[历史测试](tests/HistoryTest.cpp)覆盖跨页查询、同名批次、缺图和历史库只读保护。[管理测试](tests/ManagementTest.cpp)覆盖报警处置、日志查询、旧库升级、配方版本及原图复检。测试使用独立目录和本机临时端口，无需启动 Webots。涉及仿真动作的手动调试测试在独立工位运行。

圆件算法从满盘参考图标定槽位，用亮度和连通域中心匹配零件。样本只覆盖固定机位下的功能验证。更换机位、图像尺寸或照明后需要重新标定，并复核灰度阈值、匹配距离和标注半径。
