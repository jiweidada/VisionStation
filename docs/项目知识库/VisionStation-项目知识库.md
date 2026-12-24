# VisionStation 项目知识库

**载盘视觉检测与整盘分拣**　|　AutomationLab · 2026-12-22 · 上位机 `0b8aaa3`

固定相机逐槽拍照，上位机用 OpenCV 检查外观和尺寸，Webots 模拟 PLC 根据整盘判定驱动机械臂分拣。每盘只交接一次，即使只有一个槽不合格，整盘也要暂存。

> 四款电子件在默认全检下共 24 盘、204 张原图，4 盘回线，20 盘暂存。该结果来自固定机位的仿真样本，不能据此估计真实产线的良率或检测精度。

[图证 · LQFP-48 六盘分拣结束。B 至 F 盘占用 01 至 05 位，06 位空闲。](../项目规划与调研/14-联机实测/lqfp48/sorted.png)

**2026 年 12 月 23 日规划补记**　[15 · V2.0 上位机设计与验收方案](../项目规划与调研/15-VisionStation-V2.0-上位机设计与验收方案.html) · [可编辑源稿](../项目规划与调研/15-VisionStation-V2.0-上位机设计与验收方案.md) · [打印版](../项目规划与调研/15-VisionStation-V2.0-上位机设计与验收方案.pdf)

## 查阅目录

| 运行与配方 | 原理与控制 | 案例与验证 |
| --- | --- | --- |
| [01 项目范围与工程地图](#01-项目范围与工程地图) | [07 逐槽拍照与整盘发布](#07-逐槽拍照与整盘发布) | [13 空槽与缺图怎么区分](#13-空槽与缺图怎么区分) |
| [02 构建与离线复测](#02-构建与离线复测) | [08 Modbus 寄存器速查](#08-modbus-寄存器速查) | [14 从五张表追到实物盘](#14-从五张表追到实物盘) |
| [03 联机启动与缺陷回看](#03-联机启动与缺陷回看) | [09 一次分拣的通信时序](#09-一次分拣的通信时序) | [15 四款产品的六盘对照](#15-四款产品的六盘对照) |
| [04 产品配方与检测模式](#04-产品配方与检测模式) | [10 圆件与板卡检测](#10-圆件与板卡检测) | [16 故障定位与手动调试](#16-故障定位与手动调试) |
| [05 上位机的线程与任务](#05-上位机的线程与任务) | [11 引脚识别与尺寸量测](#11-引脚识别与尺寸量测) | [17 测试结果与证据边界](#17-测试结果与证据边界) |
| [06 下位机的动作与互锁](#06-下位机的动作与互锁) | [12 弯脚为何躲过平均值](#12-弯脚为何躲过平均值) | [18 项目答辩与改进方向](#18-项目答辩与改进方向) |

- **第一次运行**先用第 02 节的离线命令验证环境，再按第 03 节联机。只关心一盘的去向，直接看 09 和 14。
- **准备答辩**可用 12 的弯脚和 13 的缺图做对照，再看 17 的证据范围。
- **查源码**时从每节末的“依据”进入。链接按本文位于 `AutomationLab/项目知识库/` 编写，单独复制文档后仍可按文件名在工程中检索。

## 01 项目范围与工程地图

VisionStation 要解决两个问题。一是找出哪件产品、哪个位置出了什么问题，二是让工位把这盘产品送到正确位置，并留下能核对的记录。

### 沿一盘产品看系统

1. 操作员选产品、检查模式和盘数。Qt 发起批次，工位停带、搬盘、夹紧。
2. 电子件随 XY 载台逐槽移到镜头下。照片齐全且载台回零后，工位请求整盘判定。
3. 上位机读全原图，逐槽检测，返回一次 OK、NG 或 ERROR。
4. OK 回输送带，NG 进下一个空的暂存位。无法判定时工位保持夹紧并报警。放盘后还要等进给完成，才能确认去向。

### 在哪个工程里找

| 目录 | 职责和入口 |
| --- | --- |
| `VisionStation/` | C++17 上位机。`src/` 负责界面、批次和存储，`algorithms/` 放视觉算法。可单独离线运行。 |
| `FirstCamera/` | 动态产线。`worlds/` 内有圆件与四款电子件场景，`controllers/` 内有模拟 PLC 和扫描器。 |
| `ElectronicsTray/` | 专用载盘、工件网格、PROTO 和槽位坐标。单盘预览用来检查模型。 |
| `00-项目规划与调研/` | 设计演进和联机实测。查当前结果优先看 `14-联机实测/`。 |
| `CameraTest/`、`Webots/` | 前者是相机练习，后者是仿真运行环境。 |

> 上位机是独立 Git 仓库。只复制该仓库可以复测内置图片，联机还需同级仿真工程、模型和 Webots 环境。

依据　[项目总览](../项目规划与调研/00-选题与验收总览.md) · [上位机说明](../../apps/VisionStation/README.md) · [产线说明](../../simulation/ProductionLine/电子件产线.md) · [载盘模型](../../simulation/ElectronicsTray/README.md)

## 02 构建与离线复测

在 `AutomationLab` 根目录打开 PowerShell。已有程序和配套 DLL 时，先进入 `VisionStation` 目录，再从第二步运行。

### 1　需要重新构建时

使用已加载 MSVC x64 的开发者环境和 Ninja。项目使用 CMake 3.21 及以上、Qt 6.5.3 MSVC、OpenCV 4.12.0。Qt 组件含 Widgets、Network、Serial Bus 和 Serial Port。Qt 路径按实际安装位置调整。

```powershell
Set-Location .\VisionStation
$qt = 'D:/Qt6/6.5.3/msvc2019_64'
cmake --preset msvc-debug "-DCMAKE_PREFIX_PATH=$qt"
cmake --build --preset msvc-debug
ctest --preset msvc-debug
```

OpenCV 可按工程说明放在 `third_party/opencv/`，或设置 `OpenCV_DIR` 并让运行环境能找到相应 DLL。只构建命令行和核心测试时，可在配置命令末加入 `-DBUILD_UI=OFF`。

### 2　在 VisionStation 目录运行

```powershell
$cli = '.\build\msvc-debug\VisionStationCli.exe'
$src = '.\tests\samples\electronics\lqfp48'
& $cli --electronics lqfp48 both $src
& $cli --batch .\tests\samples\tray_missing_parts
```

| 输入 | 应看到的结果 |
| --- | --- |
| LQFP-48 六盘 | 1 OK、5 NG、0 ERROR。末盘 12 槽报告 `BENT_PIN#6`。 |
| 四孔圆件 16 张 | 1 OK、15 NG、0 ERROR。第 4 张缺 1 和 3 号。 |

只复查末盘时，把检测命令末尾的 `$src` 换成 `"$src\tray_006"`。默认结果在可执行文件旁的 `results/` 中，每次新建目录。CLI 返回 0 仍可能有 NG，质量结论要看报告。

依据　[构建参数](../../apps/VisionStation/CMakeLists.txt) · [预设](../../apps/VisionStation/CMakePresets.json) · [CLI 入口](../../apps/VisionStation/src/main.cpp) · [离线样本](../../apps/VisionStation/tests/samples/electronics)

## 03 联机启动与缺陷回看

第一次联机可以选 4056 充电板。D 盘 02 槽的安装孔距都在公差内，充电芯片却装反了，适合观察外观检测怎样改变整盘去向。

### 在新加载的工位跑六盘

1. 用 Webots 打开 `FirstCamera/worlds/charger_line.wbt`，运行仿真。更新控制器后需重载场景。
2. 打开 `VisionStation.exe`，选择“Webots 联机分拣”、4056 充电板和“缺陷 + 量测”，盘数填 6，点击“启动检测”。
3. 展开右侧 D 盘，选 02 槽。核对 `IC_REVERSED` 和四项孔距，等分拣栏显示 **NG 03**。双击问题槽可放大，切换原图和标注检查 1 脚圆点。
4. 回看旧盘时可以保持选择，点击“跟随最新”回到当前进度。整批结束后打开结果目录，核对 `placements.csv`。

[图证 · 4056 充电板 D 盘。02 槽芯片装反，整盘进入 NG 03 位。](../../apps/VisionStation/docs/images/charger-inspection.png)

> 联机由 Qt 启动。Webots 的 D 键用于本机像素比对演示，不生成正式量测报告。停止会收完当前盘，余料和暂存位跨批保留。六盘用完后重置仿真补料。

依据　[工位操作](../../simulation/ProductionLine/电子件产线.md) · [逐槽回看](../../apps/VisionStation/docs/electronics.md) · [4056 联机片段](../项目规划与调研/14-联机实测/4056-逐槽拍照与分拣.mp4)

## 04 产品配方与检测模式

场景、产品键和配方要对应。电子件世界文件名为 `<产品键>_line.wbt`，位于 `FirstCamera/worlds/`。槽位从左上角 01 起，先从左到右，再从上到下。

| 产品键 | 代码 / 端口 | 行 × 列 | 每盘图数 | 单张像素 |
| --- | --- | --- | --- | --- |
| `pico` | 1 / 1511 | 2 × 1 | 2 | 1440 × 600 |
| `charger` | 2 / 1512 | 2 × 2 | 4 | 1280 × 960 |
| `soic16` | 3 / 1513 | 4 × 4 | 16 | 1280 × 800 |
| `lqfp48` | 4 / 1514 | 3 × 4 | 12 | 1024 × 1024 |

### 默认值速查，单位为 mm

| 产品 | 缺陷项目 | 量测与容差 |
| --- | --- | --- |
| Pico | USB 缺失、垂直偏位超过 0.25、按键缺失 | 孔距横 47.00、纵 11.40，均 ±0.22 |
| 4056 | 电容漏装、芯片漏装或反装、一脚标记异常 | 孔距横 17.94、纵 12.86，均 ±0.18 |
| SOIC-16 | 缺脚、弯脚偏移超过 0.16、方向异常 | 跨距 6.00 ±0.18，脚距 1.27 ±0.12 |
| LQFP-48 | 缺脚、弯脚偏移超过 0.085、方向异常 | 双向跨距 9.00 ±0.15，脚距 0.50 ±0.065 |

### 为什么切换模式后结果会变

- `both` 同时检查外观与尺寸。`defect` 查外观，`measure` 查尺寸。整件缺失在三种模式下都会判 NG。
- 充电芯片装反不会改变板上孔距，单测尺寸可以通过。缺脚会破坏节距量测的完整性，单测尺寸也不能放行。
- 界面公差按产品在会话内调整。启动时复制配方，正在运行的批次沿用原参数。

四孔圆件另用 `tray_pockets.wbt`、端口 1502 和 v2 协议，每盘只拍一张 640 × 480 图。

依据　[配方定义](../../apps/VisionStation/algorithms/electronics/Inspection.cpp) · [工位参数](../../simulation/ProductionLine/电子件产线.md) · [槽位表](../../simulation/ElectronicsTray/slots.csv)

## 05 上位机的线程与任务

**V1.0 界面负责交互和通信，V2.0 由 StationController 协调任务。** 离线与联机共用 `runBatch`。差别在于谁告诉它下一盘可以读取。

| 层次 | 主要对象 | 输入和输出 |
| --- | --- | --- |
| 界面与通信 | `StationWindow`、`PlcClient` | 固定配方和盘数，轮询 PLC，显示进度并提交整盘判定。 |
| 批次管理 | `BatchWorker`、`runBatch` | 建立任务清单，依次推进读取、检测、保存，汇总盘级记录。 |
| 具体执行 | `ImageIO`、`inspectUnit`、`BatchStorage` | 解码 PNG，按配方提取特征，生成标注和 CSV。 |

### 一次联机请求如何穿过三层

1. `PlcClient` 收到合规快照后发出 `imageReady(盘序)`。工作线程用互斥锁和条件变量等当前盘，不占用主线程的事件循环。
2. `processElectronicTray` 先检查整盘文件数量、槽名、解码和分辨率，全部通过后才执行第一个检测算子。`inspectUnit` 只收图像、配方和标注缓冲区。
3. 各槽结果写入 `TaskRecord.frames`，首个 NG 槽优先预览。整盘任务完成发出 `taskDone`，联机端据此提交一次判定。

### 快速切盘为何不会被旧图覆盖

预览跨线程发送前用 `QImage::copy()` 保留像素，避免原图释放后界面仍引用它。缩略图异步解码时记录 `generation_`，切盘后编号递增，旧任务返回时若编号已变就丢弃。前者保护内存寿命，后者保护显示顺序。

依据　[StationWindow.cpp](../../apps/VisionStation/src/ui/StationWindow.cpp) · [V2.0 工位控制流程](../../apps/VisionStation/docs/station-controller.md) · [BatchWorker.cpp](../../apps/VisionStation/src/application/BatchWorker.cpp) · [上位机 BatchManager.cpp](../../apps/VisionStation/src/batch/BatchManager.cpp) · [ElectronicBatch.cpp](../../apps/VisionStation/src/batch/ElectronicBatch.cpp) · [TrayMap.cpp](../../apps/VisionStation/src/ui/TrayMap.cpp)

## 06 下位机的动作与互锁

Webots 中的 C++ 控制器模拟 PLC。`MainController::scan` 每个仿真步采样设备、处理通信、推进动作，再由自动批次或手动控制器结算状态。两种模式互斥，共用流程引擎和互锁检查。

### 按步骤号找当前动作

| 步骤 | 正在做什么 | 转入下一阶段的条件 |
| --- | --- | --- |
| 0 至 8 | 停带、取盘、搬到载台、放盘并退臂 | 盘在载台，夹爪打开，机械臂到避让点 |
| 9 | 四缸夹紧 | 四缸全部到位。电子件工位气缸行程 8 mm，超时 1.5 s |
| 10 | 圆件单拍或电子件扫描 | 电子件完整发布，扫描动作超时上限 32 s |
| 11 | 保持夹紧，等视觉判定 | OK 或 NG 才进入分拣。ERROR 或等满 60 s 未收到判定则报警 |
| 12 至 17 | 松缸，重新抓取，抬高并返回取盘点上方 | 持盘状态与夹爪一致，夹具已松开 |
| 18 起 | OK 放回，NG 放到空闲位 | 退臂后进给，OK 路线在 21 步，NG 路线在 23 步 |

### 为什么夹紧命令只发一次

进入步骤时用 `canStart` 检查启动条件，只下发一次目标动作。之后每步用 `canContinue` 检查保持条件，等待反馈或超时。输送带启动前必须静止，输送过程中仍要保持机械臂抬高、夹爪张开和气缸缩回。

> 故障锁存后设备保持停止，控制器继续响应读取，方便查看首个故障。表中时间按仿真时钟计算。

依据　[MainController.cpp](../../simulation/ProductionLine/controllers/TrayTransfer/core/MainController.cpp) · [TrayInspection.cpp](../../simulation/ProductionLine/controllers/TrayTransfer/process/sequences/TrayInspection.cpp) · [ProcessEngine.cpp](../../simulation/ProductionLine/controllers/TrayTransfer/process/ProcessEngine.cpp) · [InterlockManager.cpp](../../simulation/ProductionLine/controllers/TrayTransfer/interlock/InterlockManager.cpp) · [StationConfig.h](../../simulation/ProductionLine/controllers/TrayTransfer/config/StationConfig.h)

## 07 逐槽拍照与整盘发布

相机保持固定，XY 载台、四个气缸和盘一起移动。每槽在光轴下单独曝光，空槽也生成一张原图。这样可以直接按槽号复查，也可以为不同产品选取不同视场。

### 从槽位表算出移动量

`ElectronicsTray/slots.csv` 以载盘顶面中心为原点，采用毫米。载盘在工位内绕 Z 轴旋转 -90°，要让目标槽对准相机，滑台需反向补偿。

```text
移动量 (m) = (-槽位 Y, 槽位 X) × 0.001
LQFP-48 的 12 槽位于第 3 行第 4 列
槽位 (21.6, -13.8) mm → 滑台 (0.0138, 0.0216) m
```

每次定位后先等 192 ms 再存图，整个停留窗口为 288 ms。相机采样间隔最长 128 ms，等待窗口让取到的帧晚于载台停稳时刻。

### 避免上位机读到半盘

以 PLC 批次 1234 的第一盘为例，采集根目录默认为 `FirstCamera/captures/electronics/lqfp48/`。

```text
batch_1234/
  tray_001.collecting/     扫描中，只供控制器写入
    slot_01.png
    ...
    slot_12.png
  tray_001/                完成后由上面的目录改名得到
```

最后一帧保存后，扫描器回零并读回位置，确认 12 张文件均存在且非空，再在同一父目录下改名。上位机还要等步骤 11 的请求，并自行检查文件能否解码。仅有目录或张数都不足以开始检测。

依据　[槽位表](../../simulation/ElectronicsTray/slots.csv) · [坐标变换](../../simulation/ProductionLine/controllers/ElectronicsLine/ElectronicsLine.cpp) · [TrayScanner.cpp](../../simulation/ProductionLine/controllers/ElectronicsLine/TrayScanner.cpp) · [场景生成器](../../simulation/ProductionLine/tools/build_electronics_lines.py)

## 08 Modbus 寄存器速查

默认连接 `127.0.0.1`，单元标识为 1。FC03 从地址 0 读取保持寄存器。电子件 v3 自动和手动都读 35 个字，圆件 v2 自动读 30 个字、手动读 27 个字。指令和状态走 Modbus TCP，原图走本机目录。

| 读地址 | 字段及判断方法 |
| --- | --- |
| 0 | 待判盘序。0 表示没有请求，非零才可能读图。 |
| 1、2、3 | 32 位批次号的高字、低字及目标盘数。 |
| 4、5 | 批次状态、已发布盘数。状态 0 待命、1 运行、2 完成、3 故障、4 已停止、5 停止中。 |
| 6、7、8、9 | 步骤号、故障码、已伸出缸数、已缩回缸数。 |
| 10、11 | 控制器暂停标志、协议版本。 |
| 12 至 18 | 手动协议版本、模式、动作状态、拒绝原因、请求号高低字、动作号。 |
| 19 至 26 | 臂位、夹爪、盘位、伸出与缩回掩码、步骤状态、实物盘号、输送标志。 |
| 27、28、29 | 判定回显、NG 累计占位数、输送带余料。余料含当前盘。 |
| 30 至 34 | v3 的产品代码、额定槽数 N、已存张数、XY 阶段、当前槽号。 |

### 写命令时第四个字最容易填错

FC16 从地址 0 一次写四个字。以第 1234 批、目标 6 盘、当前第 2 盘为例。

```text
启动  [1, 0, 1234, 6]    停止  [2, 0, 1234, 6]
判 NG [4, 0, 1234, 2]    这里的 2 是批内盘序
```

判定码 3 为 OK，4 为 NG，5 为 ERROR。相同批次和盘序重发同一有效结论不会重复搬盘，提前回复、错批、错序及冲突判定会被拒绝。停止中仍须回复当前盘。

依据　[协议表](../../apps/VisionStation/docs/webots-modbus.md) · [上位机编解码](../../apps/VisionStation/src/communication/PlcProtocol.cpp) · [寄存器快照](../../simulation/ProductionLine/controllers/TrayTransfer/communication/RegisterMap.cpp) · [下位机批次判定](../../simulation/ProductionLine/controllers/TrayTransfer/process/BatchManager.cpp)

## 09 一次分拣的通信时序

**LQFP-48 · 第 1792819687 批 · F 盘**。下表取自联机轮询日志，时间从测试程序开始轮询算起。用这些时间核对事件先后，不能据此推算生产节拍。

| 相对秒数 | 观察到的状态 | 上位机能够确认什么 |
| --- | --- | --- |
| 85.187 | 第 12 张已存，步骤 10，地址 0 仍为 0 | 张数够了，继续等待 |
| 85.218 | XY 阶段为 3，正在回程 | 载台还未确认归零 |
| 85.422 | 步骤 11，已发布 6 盘，待判盘序为 6，四缸夹紧 | 允许读取 `tray_006` |
| 86.125 | 判定回显为 4，步骤 12，余料 1，NG 占位 4 | PLC 已收到 NG，尚未确认去向 |
| 89.640 | 余料 0，NG 占位 5，批次状态为 2 | F 盘已入 NG 05，全批完成 |

### 收图前检查什么

核对批号、目标盘数、协议版本、产品与额定槽数。待判盘序要连续并等于已发布盘数，步骤为 11，判定回显为 0。盘在载台，4 缸伸出且掩码为 15，输送带停止，地址 32 至 34 为 `[N, 0, 0]`。

### 放盘后检查什么

余料必须恰好减少 1。OK 时 NG 占位不变，NG 时恰好增加 1。`PlcClient` 通过检查后才发出 `placed`。若计数矛盾，程序结束本次交接并报错。

> 这次回执对应的坐标为 (-0.2388, 0.1380, 0.0164) m。验收程序将它与场景中的 `NG_SLOT_05` 对照，给计数反馈再加一项位置核验。

依据　[本批 trace.csv](../../apps/VisionStation/build/line-lqfp48-both-a573288d/trace.csv) · [PlcClient.cpp](../../apps/VisionStation/src/communication/PlcClient.cpp) · [落点记录](../项目规划与调研/14-联机实测/lqfp48/positions.txt) · [工位定义](../../simulation/ProductionLine/worlds/lqfp48_line.wbt)

## 10 圆件与板卡检测

### 四孔圆件怎样定位缺件

满盘参考图先转灰度，保留 150 至 255 的亮区，计算八连通域质心并按横坐标排序。参考图必须正好给出四个中心，否则标定失败。

检测时对每个参考中心寻找距离小于 30 像素的零件中心。有件在实测位置画绿圈，缺件在参考位置画红圈。第 4 张样本的结果是检到 2 件，缺 1 和 3 号。更换相机或照明后要重新验证亮度区间与匹配半径。

### 两款板卡怎样查外观

先用 HSV 颜色范围判断板体是否存在。对应颜色占比低于 7.5% 时报告 `EMPTY`。随后只在配方规定的局部区域内寻找特征。

| 产品 | 关注区域 | 怎样避免误判 |
| --- | --- | --- |
| Pico | USB 金属外壳 | 沿行统计亮度，取最长连续亮带的中点，减小镀金孔环零散亮点的影响。 |
| Pico | BOOTSEL 按键 | 判断局部亮像素占比，按键漏装报 `BUTTON_MISSING`。 |
| 4056 | 中央电容 | 检查指定颜色覆盖比例，缺失报 `CAP_MISSING`。 |
| 4056 | 充电芯片 | 先看暗色本体，再看一脚圆点。圆点出现在对角位置报 `IC_REVERSED`。 |

### 安装孔距怎样量

在四个预测窗口内提取暗轮廓，按尺寸和中心偏差筛选椭圆，使用实测孔心计算上、下、左、右四条距离。缺少孔心时，相应项无法量测，用 NA 记录。4056 的 D 盘 02 槽四项孔距都合格，装反仍会使全检失败。

依据　[TrayDetector.cpp](../../apps/VisionStation/algorithms/tray_missing_parts/TrayDetector.cpp) · [SlotMarking.cpp](../../apps/VisionStation/algorithms/tray_missing_parts/SlotMarking.cpp) · [BoardInspection.cpp](../../apps/VisionStation/algorithms/electronics/BoardInspection.cpp) · [4056 量测明细](../项目规划与调研/14-联机实测/charger/measurements.csv)

## 11 引脚识别与尺寸量测

**根部决定脚号，端部反映弯曲。** 若只按末端离哪个理论位置最近来编号，弯脚可能被算到相邻引脚上。SOIC-16 对上下两边各取 8 脚，LQFP-48 对四边各取 12 脚。

### 从像素到毫米

设 W 为原图宽度，F 为盘面视场宽度，z 为测量平面相对盘面的高度，长度单位为 mm。当前电子件模型使用 159 mm 的相机几何参数。

```text
每毫米像素数 ppm(z) = (W / F) × 159 / (159 - z)
实际长度 = 同一测量平面内的像素距离 / ppm(z)
```

LQFP-48 的 W 为 1024，F 为 11.2，引脚平面 z 取 -0.48，得到约 91.15 像素/mm。0.50 mm 脚距对应约 45.6 像素。该换算依赖模型高度和机位。

### 从单脚到整颗芯片

1. **提取轮廓。** 在封装边缘窗口提取灰度大于 145 的金属区域，再按轮廓面积和伸出长度过滤干扰。
2. **编号与判弯。** 在根部和端部各取窄条求质心。根部沿引脚排列方向匹配理论脚号，两端沿该方向的偏移量用于检查弯脚。
3. **量脚距与跨距。** 相邻端点沿排列方向计算脚距，报告最小值、最大值和脚号。对边端点之间的跨度取中位数，降低个别异常点的影响。
4. **查方向。** 检查一脚圆点是否出现在约定位置。落在其他候选位置报 `ORIENTATION`，找不到标记报 `PIN1_MARK`。

缺脚时节距标为 NA，不能当作尺寸通过。若完全找不到引脚但中心仍有明显封装文字，算法会报告提取异常，提示检查相机和配方。

依据　[几何换算 Features.h](../../apps/VisionStation/algorithms/electronics/Features.h) · [LeadInspection.cpp](../../apps/VisionStation/algorithms/electronics/LeadInspection.cpp) · [判定规则](../../apps/VisionStation/algorithms/electronics/Inspection.h)

## 12 弯脚为何躲过平均值

LQFP-48 的 F 盘 12 槽有 48 根引脚，横纵跨距也合格。问题出在第 6 脚向第 7 脚偏移，让一侧脚距变大、另一侧变小。

[图证 · 本批 F 盘 12 槽的标注图。左侧红圈标出第 6 脚。](../项目规划与调研/14-联机实测/lqfp48/marked/tray_006/slot_12_marked.png)

| 检查项 | 记录值，mm | 允许范围，mm | 结论 |
| --- | --- | --- | --- |
| 第 5 与 6 脚 | 0.68436 | 0.435 至 0.565 | 偏大 |
| 第 6 与 7 脚 | 0.31395 | 0.435 至 0.565 | 偏小 |
| 第 6 脚偏移 | 0.169 | 至多 0.085 | 弯脚 |
| 横、纵跨距 | 均为 8.99583 | 8.85 至 9.15 | 合格 |

两段脚距的均值是 **0.499155 mm**，落在允许范围内。只看均值会掩盖两侧的异常。实际算法保留极值和脚号，再按根部与端部偏移定位弯脚。

> 这一个槽对应一条 `BENT_PIN` 缺陷、两项量测 NG、一个 NG 产品和一次整盘分拣。F 盘进入 NG 05 位。

依据　[原图](../项目规划与调研/14-联机实测/lqfp48/raw/tray_006/slot_12.png) · [缺陷坐标](../项目规划与调研/14-联机实测/lqfp48/findings.csv) · [量测明细](../项目规划与调研/14-联机实测/lqfp48/measurements.csv) · [分拣回执](../项目规划与调研/14-联机实测/lqfp48/placements.csv)

## 13 空槽与缺图怎么区分

**空槽给出了产品缺失的证据。缺图使程序无法判断产品是否在场。** 两种情况在界面上都可能看不到工件，后续动作完全不同。

| 现象 | 上位机判定 | 联机动作 |
| --- | --- | --- |
| 原图齐全，02 槽确实为空 | `EMPTY`，整盘 NG | 送下一个 NG 位，确认后记回执 |
| 少图、多图、坏图、错号、分辨率不符 | 读取失败，ERROR | 保持夹紧并报警 |
| 输入可读，检测时发现曝光或特征异常，无法判定 | 检测失败，ERROR | 保持夹紧并报警 |
| 判定已完成，标注图保存失败 | 保留 OK 或 NG，另记保存错误 | 按已有判定处理，补查存储问题 |

### SOIC-16 缺一张原图的联机记录

测试让工位拍齐 16 张，只向上位机交付 15 张。第 16 槽缺图，首盘读取失败，检测和保存都被跳过。第 2、3 盘记为 SKIPPED。A 盘仍在载台，未产生分拣回执。

[图证 · 缺少 slot_16.png。界面显示异常 1 盘、NG 0 盘，当前盘未分拣。](../项目规划与调研/14-联机实测/partial/hold.png)

离线遇到同类错误会记录当前盘 ERROR，继续下一盘。联机时应先保留批号、目录和故障码，查明原因后重置仿真。

依据　[异常报告](../项目规划与调研/14-联机实测/partial/results.csv) · [载盘坐标](../项目规划与调研/14-联机实测/partial/positions.txt) · [留盘画面](../项目规划与调研/14-联机实测/partial/sorted.png) · [读取与检测逻辑](../../apps/VisionStation/src/batch/ElectronicBatch.cpp)

## 14 从五张表追到实物盘

先锁定产品和结果目录，再用盘序、槽号关联明细。不同批次都会出现 `tray_001`，仅凭文件名容易把不同实物盘混在一起。

| 文件 | 一行代表什么 | 优先查哪些列 |
| --- | --- | --- |
| `results.csv` | 一次盘级任务 | `batch`、`source_batch`、`image`、`verdict`、`ng_slots`、各阶段状态和公差 |
| `slots.csv` | 一个槽位 | `tray`、`slot`、`summary`、`source`、`marked` |
| `findings.csv` | 一处缺陷 | `code`、`pin`、`x_px`、`y_px`，坐标以原图左上角为原点 |
| `measurements.csv` | 一项量测 | `item`、`value_mm`、上下限与 `verdict`。无有效值时查 NA |
| `placements.csv` | 一次已确认的联机放盘 | `plc_batch`、`tray`、`carrier`、`destination`、`ng_slot` |

### 从 NG 05 位反查第 6 脚

1. 在 LQFP-48 回执表筛出 `destination=NG`、`ng_slot=5`，读到 PLC 批次 `1792819687`、实物盘 F、批内盘序 `tray_006`。
2. 用 `source_batch=batch_1792819687` 和 `image=tray_006` 匹配盘级报告。检测结果目录号为 `20261220_184155`，`ng_slots` 为 12。
3. 在同一报告的另三张表中筛 `tray_006` 和 `slot=12`。标注图显示第 6 脚弯曲，量测表能还原相邻脚距的上下限。

> `ng_slot` 是暂存台位，`ng_slots` 是盘内不合格槽号。实物 F 盘、盘内 12 槽、芯片第 6 脚、暂存 05 位分别属于四种编号。

程序输出的原图路径通常是绝对路径。联机归档把图整理到 `raw/` 和 `marked/` 下。离线复测的 `source_batch` 取输入父目录名，不能直接当成 PLC 批号。

依据　[BatchStorage.cpp](../../apps/VisionStation/src/execution/storage/BatchStorage.cpp) · [本盘报告](../项目规划与调研/14-联机实测/lqfp48/results.csv) · [单槽表](../项目规划与调研/14-联机实测/lqfp48/slots.csv) · [回执表](../项目规划与调研/14-联机实测/lqfp48/placements.csv)

## 15 四款产品的六盘对照

从新加载的场景按 A 至 F 连续全检。四款产品的 **A 盘均合格回线，B 盘均在 02 槽整件缺失，进入 NG 01**。下表其余四行分别进入 NG 02 至 05。格内开头的两位数是槽号，尺寸单位为 mm。

### 板卡样本

| 盘号 | Pico 开发板 | 4056 充电板 |
| --- | --- | --- |
| C | 01 · USB 接口漏装 | 01 · 中央贴片电容漏装 |
| D | 02 · BOOTSEL 按键漏装 | 02 · 充电芯片装反 |
| E | 02 · 上、下孔距 46.292 和 46.294，均偏小 | 03 · 左、右孔距 12.328 和 12.336，均偏小 |
| F | 01 · USB 垂直偏位 -0.455 | 04 · 充电芯片漏装 |

### 芯片样本

| 盘号 | SOIC-16 | LQFP-48 |
| --- | --- | --- |
| C | 01 · 第 4 脚缺失 | 01 · 第 17 脚缺失 |
| D | 06 · 方向反转 | 06 · 旋转 90° |
| E | 04 · 纵向跨距 5.586 | 04 · 横向跨距 8.469 |
| F | 16 · 第 11 脚弯曲 0.334 | 12 · 第 6 脚弯曲 0.169 |

### 三种模式分别会拦下哪些盘

| 模式 | 两款板卡分别判 NG | 两款芯片分别判 NG |
| --- | --- | --- |
| `both` | B、C、D、E、F | B、C、D、E、F |
| `defect` | B、C、D、F | B、C、D、F |
| `measure` | B、E | B、C、E、F |

模式切换后，暂存台只累计该模式判 NG 的盘。例如只量 LQFP-48 的尺寸，D 盘回线，F 盘进入 04 位。

依据　[逐槽联机记录](../项目规划与调研/14-电子件逐件采图与整盘分拣.html) · [Pico](../项目规划与调研/14-联机实测/pico/slots.csv) · [4056](../项目规划与调研/14-联机实测/charger/slots.csv) · [SOIC-16](../项目规划与调研/14-联机实测/soic16/slots.csv) · [LQFP-48](../项目规划与调研/14-联机实测/lqfp48/slots.csv)

## 16 故障定位与手动调试

先记下批号、盘序、步骤和故障码，再看原图目录及余料。连接中断时，已经收到判定的控制器仍可能继续分拣。重新启动新批前先核对当前设备状态。

| 现象 | 先查什么 | 下一步 |
| --- | --- | --- |
| PLC 无响应 | Webots 是否运行，端口是否匹配 | 工具栏暂停会停通信。控制器内按 P 暂停动作仍可读状态。 |
| 有图却不检测 | 地址 0、6、32 至 34，目录是否带 `.collecting` | 等步骤 11。若已发布，核对两端采集根目录及槽号。 |
| 运行前拒绝 | 是否在手动、故障或已有任务，地址 29 还剩几盘 | 切回自动，按余料调整盘数。空线需重置补料。 |
| 已判 NG 仍显示等待放盘 | 比对地址 27、28、29 | 等退臂和进给。计数不符时检查最后一条回执和落点。 |
| 有判定但无标注图 | `save`、`error`、磁盘空间和写权限 | 保留原判定，修复路径后从原图离线复测。 |

### 故障码与时间

地址 7 的 1 表示原图存储失败，2 表示互锁或设备反馈异常，3、4、5 分别表示气缸、采集和其他动作超时。6 是等待判定超时，7 是图像无法判定。工位等待判定的 60 秒按仿真时间计，Qt 通信请求超时另计。

### 复现一次手动拒绝

初始工位进入手动，移到“取盘点”，等机械臂下降后试“输送一格”。动作 11 应被拒绝，原因码 5 表示机械臂未避让。抬回“取盘上方”，满足归位条件再切回自动。

两端可用 `VISION_PLC_PORT` 和 `VISION_CAPTURE_ROOT` 覆盖默认值。后者应直接指向一致的产品采集根目录。

依据　[故障与手动命令](../../apps/VisionStation/docs/webots-modbus.md) · [ManualDialog.cpp](../../apps/VisionStation/src/ui/ManualDialog.cpp) · [互锁拒绝画面](../../apps/VisionStation/docs/images/manual.png) · [PLC 客户端](../../apps/VisionStation/src/communication/PlcClient.cpp)

## 17 测试结果与证据边界

### 归档与本次复测各能说明什么

| 检查项 | 结果 | 覆盖范围 |
| --- | --- | --- |
| 2026-12-20 联机归档 | 四款各 6 盘，4 盘回线、20 盘暂存 | 核对了 24 条回执与终点坐标，均符合场景设定。 |
| 逐槽明细 | 204 槽，184 OK、20 NG | 16 条缺陷记录。各产品的 E 盘仅尺寸超差，单看缺陷表会漏掉这四盘。 |
| 尺寸明细 | 703 项，691 OK、10 NG、2 NA | 两项 NA 来自两款芯片的缺脚样本。 |
| 2026-12-22 离线复测 | 四款 × 三种模式及圆件基线通过 | 现有 CLI 全检的盘判定、NG 槽号、缺陷和量测明细与归档一致。 |
| CTest | 现有 Debug 构建 23 项全部通过 | 隔离目录运行，含界面回看、批次异常、寄存器契约等。未启动 Webots。 |

**204 张图如何计算？** 每款 6 盘，每盘分别有 2、4、16、12 槽，共 6 × (2 + 4 + 16 + 12) = 204。离线样本与归档原图逐文件一致。按尺寸和 RGB 像素内容去重，仅有 54 种画面。可证明固定样本上的功能回归，尚不能给出现场误检率和漏检率。

### 单独复验仿真动作

下面的命令会启动独立仿真副本。需已有控制器和启用 `BUILD_TESTING` 的 Qt 程序，从 `AutomationLab` 根目录执行。

```powershell
$ctrl = '.\FirstCamera\controllers\ElectronicsLine'
$test = "$ctrl\tests\verify_line.py"
$ui = '.\VisionStation\build\msvc-debug\VisionStation.exe'
python $test --ui $ui --product lqfp48 --mode both
python $test --ui $ui --product soic16 --partial
```

依据　[CTest 清单](../../apps/VisionStation/CMakeLists.txt) · [交接测试](../../apps/VisionStation/tests/ElectronicBatchTest.cpp) · [界面回看测试](../../apps/VisionStation/tests/ReviewAcceptance.h) · [联机验收脚本](../../simulation/ProductionLine/controllers/ElectronicsLine/tests/verify_line.py)

## 18 项目答辩与改进方向

### 一分钟讲清项目

VisionStation 用 C++17、Qt 6 和 OpenCV 实现视觉上位机，Webots 模拟 PLC、相机和分拣机构。以 LQFP-48 为例，一盘要拍 12 次。载台回零、目录发布后，上位机读全图片并逐槽查缺脚、弯脚、方向和尺寸，只回传一次整盘判定。F 盘有一根弯脚，两侧脚距一长一短，均值却合格。保留极值和脚号后能定位到第 6 脚，再从回执和仿真坐标确认整盘进入 05 位。

### 追问时可以展示什么

| 追问 | 能直接核对的证据 |
| --- | --- |
| 为什么按盘交接？ | 搬运单位是整盘。第 07、09 节展示最后一帧、回零、发布与判定的先后顺序。 |
| 如何证明没按盘号写答案？ | `inspectUnit` 只接收图像、配方与标注缓冲。交接测试还把不同样本换槽，按新槽核对结果。 |
| 少一个工件与少一张图有何差别？ | 第 13 节对照空槽 NG 与缺图 ERROR。后者留盘，不能写入已分拣回执。 |
| 通信应答能证明搬盘完成吗？ | 第 09 节的时序表显示，收到 NG 后还要等待余料和暂存数变化。 |

### 后续规划与验收顺序

按 [V2.0 设计记录](../项目规划与调研/15-VisionStation-V2.0-上位机设计与验收方案.html#06-断线与重启后的恢复决策) 更新开发顺序。版本号是规划标识，以下均为待验收工作。

- **V2.0 异常恢复与历史追溯。** 在启动应答前、判定后和放盘后分别断开，核对重连后能否继续同一批且不重复搬盘或记账。 同步拆分任务协调和通信模块，补齐 SQLite、复盘、报警日志和配方版本管理。
- **V2.1 检测优化与独立样本。** 按光照、姿态和实物批次隔离调参与测试集，分别报告误检、漏检、无法判定比例及耗时。
- **V3.0 实机适配与量测验证。** 引入真实相机与已知尺寸的参考件，检查畸变、平面高度、偏差和重复性。

早期材料中的整批采完再检已由逐盘交接替代。机器人示教、轨迹规划和自动补件复检仍属后续选题。机械臂与载台采用运动学仿真，未据此验证真实夹持力或伺服误差。

依据　[项目演进](../项目规划与调研/00-选题与验收总览.md) · [历史方案](../项目规划与调研/历史方案/README.md) · [LQFP-48 联机实录](../../VisionStation-LQFP48-Webots联机实录.mp4) · [面试演示稿](../../VisionStation-LQFP48-面试逐字稿版（含Webots实录）.pptx)

