# AutomationLab 更新记录

## v2.1.1

2026-12-24 · 项目目录与构建依赖调整。检测算法、配方公差和相机、PLC 的通信协议沿用 v2.1。

| 旧目录 | 当前位置 |
|---|---|
| `VisionStation/` | [apps/VisionStation](apps/VisionStation/) |
| `CameraViewer/` | [apps/CameraViewer](apps/CameraViewer/) |
| `CameraSDK/` | [sdk/CameraSDK](sdk/CameraSDK/) |
| `FirstCamera/` | [simulation/ProductionLine](simulation/ProductionLine/) |
| `VirtualCameraLab/` | [simulation/VirtualCameraLab](simulation/VirtualCameraLab/) |
| `ElectronicsTray/` | [simulation/ElectronicsTray](simulation/ElectronicsTray/) |
| `00-项目规划与调研/` | [docs/项目规划与调研](docs/项目规划与调研/) |
| `项目知识库/` | [docs/项目知识库](docs/项目知识库/) |

### 从旧工作区升级

1. 保存本地采集图片和结果。Git 只迁移已跟踪文件，各模块原有的 `captures`、`results` 与 `third_party` 需要随模块迁移。旧版 CMake 缓存记录了绝对路径，请在新构建目录中按[构建顺序](README.md#从干净的-windows-工作区构建)重新编译。
2. Webots 安装在仓库之外时设置 `WEBOTS_HOME`。重新打开 `simulation/ProductionLine/worlds/` 下的世界。使用自定义 `VISION_CAPTURE_ROOT` 或 `CameraSDK_DIR` 时检查路径是否仍有效。
3. 使用项目自带 MySQL 实例时，停机备份配置后，核对 `%LOCALAPPDATA%\VisionStation\mysql-local\my.ini` 的 `basedir` 和 `data\station.mysql.ini` 的 `server`。它们应分别指向新安装目录与其中的 `bin/mysqld.exe`。保留原数据目录和账号。外部数据库无需这一步。
4. 上位机读取历史资料时优先使用原路径。对于当前工作区内已经迁走的上位机、产线和旧版验收资料，找不到原文件时再按新目录查找。历史数据库中的路径不变。

产线控制器通过 [共享控制源码清单](simulation/ProductionLine/controllers/TrayTransfer/shared-sources.txt) 编译公共逻辑。独立相机和生产工位共用[虚拟相机设备源码清单](simulation/VirtualCameraLab/simulator/device-sources.txt)。两个应用都从 CameraSDK 的安装包取得接口和运行库。

### 本次复验

| 验证内容 | 结果 |
|---|---|
| 构建 | Windows x64 下重新编译虚拟相机、探针、CameraSDK、CameraViewer、六个 Webots 控制器和 VisionStation Release |
| 上位机 | 30 项 CTest 全部通过。新增路径测试覆盖旧路径、新路径、文件缺失和工作区外的文件 |
| 历史资料 | 只读打开本地 SQLite 样例库的 6 个批次，成功读取 231 张原图和 216 张标注图，库文件校验值未变化 |
| 相机 | 虚拟相机 5 项单元测试、SDK 和 Viewer 离线测试通过。回环网络联调验证了 RGB、灰度取图和像素一致性 |
| 电子件产线 | Pico 六盘中断续跑，4056 两盘隔离 MySQL 入库，SOIC-16 超时、篡改及写库失败恢复，LQFP-48 一盘 12 槽均通过 |
| 四孔圆件 | 检查 16 种气缸状态组合和手动、自动互锁。连续六盘 NG 均核对落点，空料后拒绝新批次 |

本次复验使用 Webots 仿真。样例数据库、本机凭据和测试生成的采集数据不随 Git 发布。

## v2.1 · 2026-12-24

这是第一个能用一个 Git 标签同时取到上位机、相机和整条 Webots 产线的版本。

### 从一盘料看变化

以 SOIC-16 为例，上位机通过 CameraSDK 逐槽触发相机，一盘拍 16 张。每张原图和对应的记录保存成功，PLC 才能把下一个槽位送到镜头下。拍齐回零后，工位只接收一次整盘判定。

如果第 5 槽取图超时，前 4 槽仍然有效。恢复前会先核对已保存的原图。原图被替换时停止恢复，原图核对通过后再从第 5 槽继续。

- [VirtualCameraLab](simulation/VirtualCameraLab/) 提供基于 Webots 的虚拟 GigE Vision 相机和工业相机参考型号。
- [CameraSDK](sdk/CameraSDK/) 封装连接、参数设置、取流和软触发。[CameraViewer](apps/CameraViewer/) 可以单独调试相机。
- [ProductionLine](simulation/ProductionLine/) 和 [ElectronicsTray](simulation/ElectronicsTray/) 提供产线、控制器、载盘与模型。[VisionStation](apps/VisionStation/) 负责工位调度、检测、分拣和追溯。

### 版本管理的变化

原来的 6 次提交都保留了。查阅 `858393a` 及更早的提交时，仓库根目录就是上位机目录。从 `819e956` 起，上位机位于 `VisionStation/`。这次整理没有修改上位机源码、算法或数据库结构。

仓库包含构建脚本、回归样本、仿真模型、设计文档和固定验收记录。Webots 安装包、第三方运行库、本机数据库、密码和临时采集数据由本机管理。新环境请先看[依赖与构建步骤](README.md#从干净的-windows-工作区构建)。

### 本次独立克隆复验

| 验证内容 | 结果 |
|---|---|
| Windows x64 构建 | 虚拟相机与探针、CameraSDK、CameraViewer、Webots 控制器、VisionStation Release 均通过 |
| 自动化测试 | 上位机 29 项、虚拟相机 5 项、SDK 离线测试和 Viewer 离线测试通过 |
| 虚拟相机联调 | RGB 与灰度图像素逐字节比对通过，SDK 和 Viewer 完成取流测试 |
| SOIC-16 异常恢复 | 验证相机缺失、超时、原图被替换和写库失败。两次恢复均完成 16 槽，分别只判定 1 次 |
| Pico 六盘联机 | 中断上位机后恢复原批次，12 张图、6 次交接、6 次放盘，无重复放盘 |
| 充电板与 MySQL | 独立测试库核对 2 盘、8 个槽位和分拣事件，1 盘 OK、1 盘 NG |

本次使用 Webots 和本机回环网络。实物相机、硬件触发及现场网络仍需单独验证。更多操作见[复验步骤](README.md#如何复验异常恢复)和[逐槽联调记录](docs/项目规划与调研/28-CameraSDK接入VisionStation-第五阶段验收.md)。

## 上位机早期里程碑

以下按原提交记录列出，提交号可直接用于 `git show`。

| 日期 | 提交 | 主要变化 |
|---|---|---|
| 2026-12-23 | `858393a` | 上位机接入自研 CameraSDK，支持逐槽拍照与异常恢复 |
| 2026-12-23 | `2ad5b32` | V2.0 上位机工程化、MySQL 追溯与设备异常恢复 |
| 2026-12-20 | `0b8aaa3` | 四款电子件逐槽检测、量测和缺陷回看 |
| 2026-12-20 | `e2e1df6` | 逐盘检测、OK/NG 分拣与 Modbus v2 |
| 2026-12-20 | `a1dfff4` | Webots 整批采集和手动调试 |
| 2026-12-19 | `120b631` | 离线载盘缺件检测和 Qt 批次管理 |
