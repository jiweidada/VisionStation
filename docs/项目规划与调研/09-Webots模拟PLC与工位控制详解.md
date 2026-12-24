# Webots 工位控制 · 从取盘到交接的 21 步

> **版本说明**　本文保留早期四孔工位设计。现版逐盘分拣，电子件拍齐整盘并回零后再检测。见 [四款电子件联机实测](14-电子件逐件采图与整盘分拣.html) 和 [操作说明](../../simulation/ProductionLine/电子件产线.md)。

**现行 TrayTransfer 控制器 · 2026 年 12 月 20 日**　[文档索引](00-选题与验收总览.md) · [当前路线](开发路线图.html) · [联机实测](11-项目核心设计与优化路线.html#part4) · [交互演示](09-Webots模拟PLC与工位控制详解.html#work)

上位机指定批号和目标盘数。下位机先停带，把整盘搬到相机下方，夹紧、保存原图，再放回原位并输送。最后一盘走完第 20 步，才能把完成状态交给上位机。工位动作按步骤 0–20 编号，和 Modbus 地址 6 的数值一致。

## 01　谁决定什么时候进入下一步

| 要做的决定 | 当前负责人 | 判断依据 |
|---|---|---|
| 接不接受这批任务 | [下位机 BatchManager](../../simulation/ProductionLine/controllers/TrayTransfer/process/BatchManager.cpp) | [主控制器](../../simulation/ProductionLine/controllers/TrayTransfer/core/MainController.cpp) 先核对模式和工位状态，批次管理再检查命令、批号、盘数和目录。已受理的同一批请求重复到达不会启动第二次 |
| 本盘下一步做什么 | [动作表](../../simulation/ProductionLine/controllers/TrayTransfer/process/sequences/TrayInspection.cpp) | 自动调用 inspection 生成 21 步。手动只组装一个动作，复用同一执行引擎 |
| 能否开始，途中能否继续 | [InterlockManager](../../simulation/ProductionLine/controllers/TrayTransfer/interlock/InterlockManager.cpp) | 检查设备快照。输送启动时要求载盘在原位，输送途中允许它离开原位 |
| 动作发给谁 | [ProcessEngine](../../simulation/ProductionLine/controllers/TrayTransfer/process/ProcessEngine.cpp) | 通过 [DeviceManager](../../simulation/ProductionLine/controllers/TrayTransfer/devices/DeviceManager.h) 下发一次动作，后续扫描读取设备状态或检查等待时间 |
| 这次动作是否完成 | [设备状态接口](../../simulation/ProductionLine/controllers/TrayTransfer/devices/IDevice.h) | 机械臂等按运动进度，气缸按位移反馈，相机按保存结果与停留时间。超时单独处理 |

**两端都叫批次管理，管理的对象不同。** 下位机负责把指定数量的载盘走完工艺。上位机 [runBatch](../../apps/VisionStation/src/batch/BatchManager.cpp) 只在图片全部就绪后逐张检测、保存和统计，不给每一个气缸发生产指令。

## 02　一次扫描怎样推进工位

1. [主循环](../../simulation/ProductionLine/controllers/TrayTransfer/TrayTransfer.cpp) 随 Webots 仿真步推进。[MainController::scan](../../simulation/ProductionLine/controllers/TrayTransfer/core/MainController.cpp) 先采样，刷新四缸位置等反馈，若传感器异常则锁存故障。
2. [通信服务](../../simulation/ProductionLine/controllers/TrayTransfer/communication/ModbusServer.cpp) 处理收发，[寄存器映射](../../simulation/ProductionLine/controllers/TrayTransfer/communication/RegisterMap.cpp) 解析自动与手动请求。工位故障时仍可读状态。
3. 无故障时处理键盘和当前步骤。第一次进入检查 canStart，只下发一次。运行期间检查 canContinue，读取设备执行反馈。完成和到达超时上限发生在同一轮时，优先判完成。
4. 自动模式统计本盘是否已存图和动作是否结束。手动模式更新本次请求结果。最后刷新工位文字。收到 Modbus 写入应答时，整批动作可能尚未开始。

## 03　逐步查看机械臂、夹爪和载盘

[打开步骤演示](09-Webots模拟PLC与工位控制详解.html#work)可直接选中任意步。建议依次看 08、09、10、11 和 20，观察机械臂避让、四缸到位、拍照、松开、输送之间的先后关系。

取盘点为 X=0、Z=0。表内坐标单位为毫米，时间为仿真秒。机械臂和夹爪列计划动作时长，气缸列超时上限。图展示目标位置与完成条件，未连接运行中的 Webots。

| 步骤 | 目标 X / Z | 时间 | 动作及放行条件 |
|---|---|---|---|
| 00 停带等待 | 0 / 170 | 0.50 | 本盘已在取盘点，机械臂在上方等待。 等待 0.50 秒，进入取盘前还要满足互锁。 |
| 01 下降取盘 | 0 / 0 | 0.65 | 夹爪张开，控制点从 Z 170 降到 0。 夹爪到达取盘高度。 |
| 02 合拢夹爪 | 0 / 0 | 0.30 | 两侧夹爪各向内移动 20 mm。 闭合动作完成，盘开始跟随夹爪。 |
| 03 提起载盘 | 0 / 170 | 0.65 | 夹爪闭合，载盘与夹具同步抬升。 保持闭合，抬升至 Z 170。 |
| 04 移向载台 | 390 / 170 | 1.25 | 盘保持在 Z 170，沿 X 方向平移 390 mm。 保持闭合，抵达载台上方。 |
| 05 放上载台 | 390 / 100 | 0.55 | 夹具带盘下降 70 mm。 保持闭合，盘抵达 (390, 0, 100)。 |
| 06 松开载盘 | 390 / 100 | 0.30 | 盘留在载台，两侧夹爪各退 20 mm。 载盘停在支撑面，夹爪张开完成。 |
| 07 抬起夹具 | 390 / 170 | 0.55 | 空夹具抬至 Z 170，载盘保持不动。 抬升时间到。 |
| 08 退出相机视野 | -110 / 170 | 1.22 | 空夹具退到 X −110，给相机让出视野。 抵达避让点，下一步检查盘位置、开爪和输送状态。 |
| 09 四缸伸出 | -110 / 170 | 上限 1.50 | 四个电机目标设为 20 mm，持续读取四路位移。 四缸 4/4 到位后才能拍照。超时锁存故障 3。 |
| 10 采集原图 | -110 / 170 | 2.40 | 夹紧后等至少 0.16 秒，取到有效帧就保存一次。 原图已写入且停留结束。未在上限内完成报故障 4，写入失败报故障 1。 |
| 11 四缸缩回 | -110 / 170 | 上限 1.50 | 四缸目标置为 0，机械臂仍在镜头外。 盘就位且 4/4 缩回才允许取回。超时锁存故障 3。 |
| 12 返回载台上方 | 390 / 170 | 1.22 | 空夹具从 X −110 移到 X 390。 四缸保持缩回，横移时间到。 |
| 13 下降至载台 | 390 / 100 | 0.55 | 张开的夹爪降到 Z 100。 下降时间到。 |
| 14 再次夹取 | 390 / 100 | 0.30 | 夹爪从两端合拢，准备带盘离开。 闭合时间到。 |
| 15 提离载台 | 390 / 170 | 0.55 | 夹具带载盘升到 Z 170。 保持闭合，抬升时间到。 |
| 16 移回输送带 | 0 / 170 | 1.25 | 沿 X 方向从 390 移回 0。 保持闭合，抵达原取盘点上方。 |
| 17 放回原位 | 0 / 0 | 0.65 | 把载盘降回坐标原点。 保持闭合，下降时间到。皮带仍停止。 |
| 18 松开夹爪 | 0 / 0 | 0.30 | 盘留在原点，夹爪张开。 松爪时间到。皮带仍停止。 |
| 19 抬高避让 | 0 / 170 | 0.65 | 空夹具上升到 Z 170。 抬升时间到，下一步检查输送互锁。 |
| 20 输送一个盘距 | 0 / 170 | 3.20 | 自动输送前确认原盘已放回、夹爪张开、手臂抬高、本盘已存图、四缸缩回。皮带沿 Y 方向走 640 mm。 输送结束后切换盘号，再决定继续、完成或停止。 |

## 04　五种设备怎样让模型动起来

### 机械臂和夹爪

[机械臂](../../simulation/ProductionLine/controllers/TrayTransfer/devices/robot/RobotArm.cpp) 在五个预设点之间平滑移动。比如第 4 步从 (0, 170) 移到 (390, 170)，用时 1.25 仿真秒。每帧按当前末端位置逆解两个连杆的角度，腕部抵消俯仰，夹爪保持对准载盘。[夹爪](../../simulation/ProductionLine/controllers/TrayTransfer/devices/gripper/Gripper.h) 合拢后由[载盘模型](../../simulation/ProductionLine/controllers/TrayTransfer/simulation/TrayModel.h) 让整盘跟随。这里用位置关系模拟搬运，不能验证真实夹持力。

### 载台与四缸

[夹具](../../simulation/ProductionLine/controllers/TrayTransfer/devices/fixture/Fixture.cpp) 向四个[气缸](../../simulation/ProductionLine/controllers/TrayTransfer/devices/cylinder/Cylinder.cpp) 下发 20 mm 目标，再读各自位移。四路全部到位才允许拍照。若某一路只到 10 mm，超过 1.50 仿真秒后报故障 3，停在第 9 步。位置容差和行程见 [StationConfig](../../simulation/ProductionLine/controllers/TrayTransfer/config/StationConfig.h)。

[缩回状态](../../simulation/ProductionLine/检测结果/载台气缸/open.png) · [夹紧状态](../../simulation/ProductionLine/检测结果/载台气缸/clamped.png) · [动作视频](../../simulation/ProductionLine/检测结果/载台气缸/cylinders.mp4) · [卡缸实验日志](../../simulation/ProductionLine/检测结果/载台气缸/stall.log)

### 相机与输送带

[相机](../../simulation/ProductionLine/controllers/TrayTransfer/devices/camera/Camera.cpp) 每个仿真步更新。第 10 步至少等待 0.16 秒，有效帧先写到同目录的临时文件，确认非空才改名。每盘只保存一次，仍要等完拍照停留时间。第 20 步前，自动流程还会确认本盘已保存。[输送带](../../simulation/ProductionLine/controllers/TrayTransfer/devices/conveyor/Conveyor.h) 按运动学模型移动三盘和皮带标记，3.20 仿真秒走一个盘距。模型按 A、B、C 循环，一批可设 1–999 盘。

## 05　为什么三张原图齐了还要等

**历史观测 · 批次 29120759**　下面摘取早期 Qt 和 Webots 联调的 92 组请求中的关键应答，用来解释完成条件。时间从首条请求算起，含轮询和仿真速度的影响。当前图像证据另见 [11 的批次 3243503507](11-项目核心设计与优化路线.html#part4)，两批数据分开记录。

| 组次| 相对时间 | 状态 / 存图数 / 步骤 | 控制器现场 |
|---|---|---|---|
| 1 | 0.000 s | 写入应答 | FC16 请求获确认，只表示命令被接受 |
| 2 | 0.016 s | 1 / 0 / 0 | 取盘点停带，开始本批 |
| 13 | 2.141 s | 1 / 1 / 10 | 第 1 张原图已存，四缸仍夹紧 |
| 39 | 7.094 s | 1 / 2 / 10 | 第 2 张原图已存 |
| 70 | 13.000 s | 1 / 3 / 10 | 最后一张原图已存，四缸仍夹紧 |
| 75 | 13.969 s | 1 / 3 / 11 | 夹紧气缸正在缩回 |
| 85 | 15.859 s | 1 / 3 / 17 | 载盘正在放回原位 |
| 87 | 16.234 s | 1 / 3 / 20 | 输送一个盘距 |
| 92 | 17.172 s | 2 / 3 / 0 | 本批完成，Qt 可核对目录并开始检测 |

第 70 组到第 92 组相隔 **4.172 秒**，这段时间用于缩缸、取回原盘、松爪、抬升和输送。当前程序直接检查状态和文件，无需人为设置 4.172 秒的延时。

**交接条件**　Qt 通过 FC03 轮询，核对协议版本、批次号、目标盘数、状态 2 和保存数量，再核对批次目录里图像数量与连续编号。命令和状态通过 Modbus TCP 传递，图像通过本机文件夹交接。

## 06　怎样区分暂停、停止和故障

| 现象 | 工位行为 | 操作与核验 |
|---|---|---|
| 自动运行时按 P | 暂停动作计时，通信继续 | 再按 P 恢复。Webots 工具栏暂停会冻结扫描与通信 |
| 自动采集中请求停止 | 完成本盘放回和输送，状态从停止中进入已停止 | 保留已存原图，跳过这批自动检测 |
| 手动模式在低位请求输送 | 拒绝本次请求，原因码 5 | 抬至取盘上方后，再核对其余互锁条件 |
| 原图写入失败、气缸超时或运行中互锁失效 | 锁存首个故障，停止推进，允许读状态 | 查步骤号、四缸反馈和错误码。排除问题后重置仿真 |
| 上位机断开 | 已受理的采集仍可能继续 | 先核对批号和完成状态，再离线复测。自动恢复属于后续工作 |

## 07　对照源码和实测资料

- 核对[动作表](../../simulation/ProductionLine/controllers/TrayTransfer/process/sequences/TrayInspection.cpp)、[动作引擎](../../simulation/ProductionLine/controllers/TrayTransfer/process/ProcessEngine.cpp) 和[互锁规则](../../simulation/ProductionLine/controllers/TrayTransfer/interlock/InterlockManager.cpp)。再看对应设备类如何更新 Webots 字段。
- [10 下位机架构](10-下位机软件架构设计.html)说明各模块边界、手动命令和测试脚本。[寄存器表](../../apps/VisionStation/docs/webots-modbus.md)给出两端的读写地址。
- [08 上位机三层](08-工业视觉上位机软件架构设计.html#v1--next)说明整批交接后怎样检测。[早期集中式实现](历史方案/09-Webots模拟PLC与工位控制详解.html)保留旧代码讲解，原行号仅供回顾。
