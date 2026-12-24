# 电子件检测专用载盘

用 Webots R2027a 打开 [四盘总览](worlds/dedicated_trays.wbt)。每款载盘只装一种工件，可以单独打开，也能将对应的 PROTO 加入其他场景。四盘共用 72 × 56 × 5 mm 外框、左上防呆切角和三个光学定位标志。这里保留独立的视觉预览场景，不模拟碰撞和装件力。

要看输送、机械臂搬运、气缸夹紧和 OK / NG 分拣，请打开 [四个独立的生产场景](../ProductionLine/电子件产线.md)。进入对应场景后运行仿真，点击三维画面并按 **D**。

[四盘装件图](preview/dedicated/overview.png) · [四盘空槽图](preview/dedicated/empty.png) · [俯视总览](preview/dedicated/top.png) · [槽位坐标表](slots.csv)

| 选择 | 单盘场景 | 行 × 列 | 每盘数量 | 可复用模型 | 相机原图 |
|---|---|---|---|---|---|
| 1 | [Pico 板](worlds/pico_tray.wbt) | 2 × 1 | 2 块 | [PicoTray](protos/PicoTray.proto) | [满盘](preview/dedicated/pico_full.png) · [缺 02](preview/dedicated/pico_missing_02.png) · [空盘](preview/dedicated/pico_empty.png) |
| 2 | [4056 充电板](worlds/charger_tray.wbt) | 2 × 2 | 4 块 | [ChargerTray](protos/ChargerTray.proto) | [满盘](preview/dedicated/charger_full.png) · [缺 02](preview/dedicated/charger_missing_02.png) · [空盘](preview/dedicated/charger_empty.png) |
| 3 | [SOIC-16](worlds/soic16_tray.wbt) | 4 × 4 | 16 颗 | [Soic16Tray](protos/Soic16Tray.proto) | [满盘](preview/dedicated/soic16_full.png) · [缺 02](preview/dedicated/soic16_missing_02.png) · [空盘](preview/dedicated/soic16_empty.png) |
| 4 | [LQFP-48](worlds/lqfp48_tray.wbt) | 3 × 4 | 12 颗 | [Lqfp48Tray](protos/Lqfp48Tray.proto) | [满盘](preview/dedicated/lqfp48_full.png) · [缺 02](preview/dedicated/lqfp48_missing_02.png) · [空盘](preview/dedicated/lqfp48_empty.png) |

## 操作

仿真运行时点击三维画面。总览中按上排数字键 1 到 4 选盘，按 0 看全部，按 5 切换俯视。单独的世界文件始终只显示该款载盘。

- **E** 清空当前盘，再按一次补满。如果盘中已有缺件，按 E 会先补满。在总览下同时操作四盘。
- **← / →** 在单盘视图中选择槽位，默认从 01 开始。**M** 隐藏或恢复该槽工件。控制器同步更新观察窗口和拍照相机的可见性，工件实际位置保持不变。
- **S** 拍照。单盘视图保存一张，总览下相机依次移到四盘中心上方，分别保存四张。文件写入 [captures](captures)，按工件名、时间和序号命名。相机原图为 1920 × 1440 PNG，工作距离 135 mm，盘面视野 84 × 63 mm。

例如刚打开总览后依次按 **3 → 右方向键 → M → S**，就能拍到 SOIC-16 盘的 02 号位缺件、其余 15 个槽位有件的图像。

## 模型与配方坐标

每盘从左上角 01 开始，先从左到右，再从上到下编号。CSV 里的 XYZ 是相对于本盘顶面中心的工件原点，单位为毫米，yaw_deg 为绕 Z 轴的角度。Webots 里的 slot01、orientation01 等字段分别使用米和轴角弧度。修改单槽字段可以模拟位置或方向偏差。黄色三角标在芯片的一脚侧。

Pico 槽位为 USB 插座保留空间，取件缺口在短边，长边之间留有隔筋。蓝色充电板参考 VisA 实拍图做近似建模，板体暂按 22 × 17 mm。两款芯片都由台阶托住封装底面，四周给引脚留空。

直接运行无需 Python。[专用盘生成器](tools/dedicated.py) 统一生成四个 PROTO、五个世界文件、槽位表和控制器参数。重新生成需 Python 3.10 及以上、NumPy、SciPy、Matplotlib 和 Shapely 2.1。先另存手工修改，再在工程目录执行 `python tools/dedicated.py` 并重新编译 [TraySet](controllers/TraySet/TraySet.c)。

---

# 早期混装对照盘 E-04

以下说明只适用于之前的单盘四种工件场景，保留用于对照。

用 Webots R2027a 打开 [electronics_tray.wbt](worlds/electronics_tray.wbt)。这是独立的视觉样机，用于比较工件和拍摄样本。该工程没有加载原流水线、机械臂、PLC 或上位机，当前不模拟碰撞、夹紧和装件力。

[装件预览](preview/overview.png) · [空盘结构](preview/empty.png) · [相机满盘原图](preview/aoi_loaded.png) · [相机空盘原图](preview/aoi_empty.png)

## 看模型和拍照

让仿真保持运行，点一下三维视图，使用键盘上排数字键。

| 按键 | 操作 |
|---|---|
| 0 / 5 | 回到全景 / 正上方俯视 |
| 1 / 2 | Pico 板 / 蓝色充电板近景 |
| 3 / 4 | SOIC-16 / LQFP-48 近景 |
| E | 在全景或俯视下切换整盘装件与空盘。在近景中只切换该工件的可见性 |
| S | 用固定俯拍相机保存 1920 × 1440 PNG 到 captures 目录，文件名精确到秒 |

例如先按 3，再按 E，接着按 0 和 S，可以拍到只缺 SOIC-16 的整盘图片。切换观察视角不会移动拍照相机。E 同时改变三维视图和相机看到的内容，工件坐标保持原值。

## 槽位和坐标

载盘外形 72 × 56 × 5 mm。中心为 XY 原点，顶面 Z 为 0。左上角切角和三个圆形标志可用于视觉定位。下表尺寸单位均为毫米，槽口为不含倒角、取件缺口和 USB 避让部分的基本尺寸。

| 槽号 | 工件 | 槽中心 X / Y | 槽口宽 × 高 | 支撑设计 |
|---|---|---|---|---|
| 01 | [Pico](preview/pico.png) | 0.6 / 13.05 | 51.56 × 21.56 | 板边台阶和两根支柱，板底 Z 为 −0.82 |
| 02 | [4056 蓝板](preview/charger.png) | −17 / −11.7 | 22.56 × 17.56 | 板边台阶和两根支柱，板底 Z 为 −0.93 |
| 03 | [SOIC-16](preview/soic16.png) | 4.6 / −11.7 | 10.50 × 6.65 | 长方形台支撑封装，两排引脚悬空 |
| 04 | [LQFP-48](preview/lqfp48.png) | 20.7 / −11.7 | 9.65 × 9.65 | 方形台支撑封装，四边引脚悬空 |

芯片引脚底面 Z 为 −0.64，封装支撑面 Z 为 −0.54094。黄色三角对应一脚位置。槽底 Z 为 −2.34。相机位于顶面正上方 135 mm，顶面视野为 84 × 63 mm。不同高度的工件有透视差，做尺寸测量时应按实际测量平面标定。

## 模型和修改入口

- [载盘及槽位](tools/carrier.py) 定义轮廓、避让、支撑和工件位置。[工件细节](tools/parts.py) 定义板上的附加元件和丝印。[场景生成](tools/build.py) 定义材质、灯光、六个视角和相机。
- [预览控制器](controllers/TrayView/TrayView.c) 管理快捷键和拍照。Webots 场景树中展开 AOI_E04 可分别调整四个工件。两颗独立芯片的 64 个引脚各有自己的 Pose。
- SOIC-16 和 LQFP-48 来自 KiCad 9.0.0 的三维封装，转成分引脚 OBJ。原始路径和作者见文件头，保留 [KiCad 库许可](meshes/KiCad/LICENSE.md)。芯片表面批号为模拟标记。
- Pico 板体和主要元件来自 [Raspberry Pi Pico R3 STEP](https://pip.raspberrypi.com/documents/RP-008311-DS)。附加丝印、走线和小元件用于视觉模拟。蓝板参考 VisA 数据集的 pcb4 正常样本 0593.JPG 进行近似建模，板体取 22 × 17 mm，没有厂商尺寸图。
- 直接运行场景无需 Python。重新生成模型需要 Python、NumPy、SciPy、Matplotlib 和 Shapely 2.1。在项目根目录执行 `python tools/build.py` 会重写场景、生成的 OBJ 和 views.h。再重新编译 TrayView 控制器。手工修改场景后如需保留，请先另存。
