# VisionStation V2.0 第一阶段验收记录

2026 年 12 月 23 日　·　[设计方案](15-VisionStation-V2.0-上位机设计与验收方案.html)　·　[跟着一盘产品读代码](../../apps/VisionStation/docs/station-controller.md)

**第一阶段通过。** 上位机已经把批次调度和联机分拣交给工位控制器。原有 23 项测试全部通过，新增两项测试也通过。四款电子件重新跑了 24 盘，逐盘判定和分拣去向与 12 月 20 日的归档一致。

## 一、这次改了什么

以前，主窗口一边更新表格，一边维护已检测的任务清单、回传判定。现在由控制器记录已检测的盘数。即使操作员在查看第 2 盘，第 5 盘检测完成时，回传给 PLC 的仍是第 5 盘的判定。

| 模块 | 现在负责什么 |
| --- | --- |
| [StationWindow](../../apps/VisionStation/src/ui/StationWindow.cpp) 和 [StationLayout](../../apps/VisionStation/src/ui/StationLayout.cpp) | 接收操作，展示图片、进度和分拣结果，安排界面布局 |
| [StationController](../../apps/VisionStation/src/application/StationController.cpp) | 决定何时启动、停止、结束和允许下一批启动 |
| [StationBatch](../../apps/VisionStation/src/application/StationBatch.cpp) 和 [BatchWorker](../../apps/VisionStation/src/application/BatchWorker.cpp) | 控制器启动后台线程，接收每盘检测结果并统计 |
| [StationSorting](../../apps/VisionStation/src/application/StationSorting.cpp) 和 [PlcClient](../../apps/VisionStation/src/communication/PlcClient.cpp) | 交接原图、回传判定、等待放盘确认并保存分拣记录 |

## 二、为什么要单独测试最后一盘

**最后一盘检测结束，机械臂可能还在搬盘。** 如果这时允许启动下一批，就可能把两批记录混在一起。控制器要等工作线程和 PLC 任务都结束，才能通知窗口解锁。

本次用本机临时端口模拟了 PLC 收到判定、尚未放盘就断线的情况。上位机报告失败，没有补写未经确认的去向。另一次测试让分拣记录无法写入，已确认的回执仍会上报界面，同时批次标记为异常。

| 构建方式 | 结果 | 记录 |
| --- | --- | --- |
| MSVC Debug | 25 / 25 通过 | [CTest 日志](16-第一阶段验收/Debug.log) |
| MSVC Release 全新构建 | 25 / 25 通过 | [CTest 日志](16-第一阶段验收/Release.log) |
| 单独构建通信模块 | 1 / 1 通过 | [协议测试](16-第一阶段验收/通信模块.log) |
| 关闭界面和通信的控制台构建 | 8 / 8 通过 | [控制台测试](16-第一阶段验收/控制台.log) |

## 三、在 Webots 里复测了哪些动作

四孔圆件连续检测三盘。第一盘缺 3 号，第二盘满盘，第三盘缺 1、3 号。手动调试时，机械臂在低位，工位拒绝了输送命令。完成当前盘后停止、重复命令和保存失败后的故障锁定也通过了测试。[查看圆件结果](16-第一阶段验收/round/results.csv) · [查看手动互锁画面](16-第一阶段验收/round/manual.png)

四款电子件使用默认的“缺陷 + 量测”模式。每款均为 A 盘回线，B 至 F 盘依次进入 NG 台 01 至 05 位。

| 产品 | 图像 | 量测记录 | 仿真记录 |
| --- | ---: | ---: | --- |
| Pico 开发板 | 12 | 44 | [界面](16-第一阶段验收/pico/ui.png) · [分拣回执](16-第一阶段验收/pico/placements.csv) · [坐标](16-第一阶段验收/pico/positions.txt) |
| 4056 充电板 | 24 | 92 | [界面](16-第一阶段验收/charger/ui.png) · [分拣回执](16-第一阶段验收/charger/placements.csv) · [坐标](16-第一阶段验收/charger/positions.txt) |
| SOIC-16 | 96 | 284 | [界面](16-第一阶段验收/soic16/ui.png) · [分拣回执](16-第一阶段验收/soic16/placements.csv) · [坐标](16-第一阶段验收/soic16/positions.txt) |
| LQFP-48 | 72 | 283 | [界面](16-第一阶段验收/lqfp48/ui.png) · [分拣回执](16-第一阶段验收/lqfp48/placements.csv) · [坐标](16-第一阶段验收/lqfp48/positions.txt) |
| 合计 | 204 | 703 | 24 盘，4 盘回线，20 盘暂存 |

对照[上一版联机归档](14-电子件逐件采图与整盘分拣.html)，204 张原图和 204 张标注图逐文件一致。排除批次号和存放路径的差异后，盘级结果、逐槽明细、16 条缺陷、703 项量测、24 条分拣回执及 24 个落点均一致。本次 CSV 保留运行时路径，原图和标注可在 [14 联机实测](14-联机实测/) 中按产品和盘号查阅。

**单独试了一次少传图。** SOIC-16 工位的仿真相机拍了 16 张，上位机只收到 15 张。上位机指出缺少 `slot_16.png`，跳过检测并回传 ERROR。载盘保持夹紧，没有生成分拣回执。[异常画面](16-第一阶段验收/soic16-partial/ui.png) · [错误记录](16-第一阶段验收/soic16-partial/results.csv) · [载盘位置](16-第一阶段验收/soic16-partial/positions.txt)

## 四、下一步做什么

当前 Qt 上位机、OpenCV 检测和 Modbus TCP 通信均实际运行。设备动作和 PLC 由 Webots 模拟。以上结果适用于固定仿真场景，尚未验证真实相机、PLC 和机械设备。

第二阶段做 SQLite，先解决“检测到第 3 盘时程序退出，前面几盘还能不能查到”的问题。当前分拣回执仍在批次结束时写入 CSV，程序异常退出后还不能自动恢复任务。
