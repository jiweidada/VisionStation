# 按下启动后，一盘产品是怎么完成分拣的？

以 LQFP-48 为例。一盘有 12 个槽，工位要拍 12 张图，上位机只回传一次整盘判定。最后还要等机械臂放好盘、输送带进给完成，才能确认这盘去了哪里。

这套项目里，Qt 上位机、OpenCV 检测、Modbus TCP 通信和文件保存都在本机实际运行。Webots 负责模拟相机、机械臂、夹具和输送带，仿真控制器模拟 PLC。下面的联机结果说明这套软件在仿真工位可以协同工作，真机接线、相机标定和设备互锁还要在现场验证。

## 一、先看谁负责什么

```text
             StationWindow
          接收操作、展示结果
                   │
            StationController
         决定何时启动、停止和结束
          ┌────────┼───────────┐
     BatchWorker  DatabaseQueue  PlcClient
          │        │           │
       runBatch   每盘事务      Modbus TCP
          │        │           │
        标注图    MySQL 与 CSV   Webots 仿真工位
```

控制器和界面在 Qt 主线程上运行。读图、检测、存图交给检测线程。数据库线程按顺序写入并通知控制器提交结果。联机时寄存器传批次号、盘序号和状态，原图通过本机目录交接。

## 二、跟着一盘产品走一遍

| 观察点 | 代码入口 | 停下来看什么 |
| --- | --- | --- |
| 点击启动 | [StationWindow::start](../src/ui/StationWindow.cpp) | 界面选了哪种产品、检测模式和盘数 |
| 准备任务 | [StationController::start](../src/application/StationController.cpp) | 联机时生成本批采集目录，固定本次配方和计划盘数 |
| 后台准备就绪 | [startWorker 中的 batchStarted](../src/application/StationBatch.cpp) | 任务清单和结果目录已建好。先提交批次和配方快照，再连接 PLC |
| 收到一盘图像 | [PlcClient::receive](../src/communication/PlcClient.cpp) | 查批次号、盘序号、夹紧状态、拍照张数和回零状态。拍到第 11 张时还不能交接 |
| 完成整盘检测 | [processElectronicTray](../src/batch/ElectronicBatch.cpp) | 先检查全部原图，再逐槽检测。查看每槽的结果和整盘判定 |
| 保存整盘 | [StationDatabase::save](../src/database/TrayResults.cpp) | 载盘、槽位、缺陷、量测和待回传事件在同一事务提交 |
| 回传判定 | [submitVerdict](../src/application/StationSorting.cpp) | 一盘只发一次 OK、NG 或 ERROR。盘序号取自本批完成的任务数 |
| 确认放盘 | [prepareOnline 中的 placed](../src/application/StationSorting.cpp) | 核对判定回显、实物盘号、盘序、余料与 NG 台占位。回执提交成功后才通知界面 |
| 结束本批 | [finishIfReady](../src/application/StationController.cpp) | 等检测、PLC 和已排队的写入结束，先提交批次状态，再从已确认记录[生成并发布 CSV](../src/database/ReportExport.cpp)，最后解锁界面 |

第一次跟代码，建议先用离线样本熟悉启动和检测。联机时可以先看测试生成的 `trace.csv`，再定位需要观察的代码。工位等待判定有超时限制，长时间暂停上位机时，Webots 仍可能继续推进仿真。

## 三、为什么检测完了，还要等放盘？

假设 B 盘检测为 NG。上位机发出 NG，PLC 收到指令时，机械臂可能还在载台上方。此时能确定的是检测结论，实际去向还要等工位反馈。

| 观察到的情况 | 上位机如何处理 |
| --- | --- |
| 正常放盘 | B 盘判为 NG，余料减少 1、暂存增加 1、下一盘是 C，且批号、盘序和判定均一致，才确认去向 |
| 先回显 OK，又改成 NG，或实物盘号不符 | 中断并报警，保留检测记录，等待核对 |
| 当前盘已夹紧，操作员点击停止 | 继续完成这一盘的检测和回传，等待 PLC 停止，剩余任务标为跳过 |
| PLC 收到判定后断线，尚未确认放盘 | 报告通信异常，保留已知结果，不给这盘填写猜测的去向 |
| PLC 已进给，但数据库保存回执失败 | 停止推进，保留已提交的判定，界面不显示已确认去向，暂不发布 CSV |
| 回执已入库，磁盘写报告失败 | 数据库保留已确认的去向，报告标记为失败，系统日志里可以查到原因 |

电子件的每条放盘回执单独写入 MySQL。`placements.csv` 仍在批末导出。短暂断线后自动重连，进程重启后从「任务恢复」核对未结束的联机批次。[如何查库](mysql.md) · [如何恢复](recovery.md)

## 四、怎样自己复验

在 [Windows 构建环境](../README.md#windows-构建)中，从 VisionStation 根目录运行以下命令。

```powershell
cmake --build --preset msvc-debug
ctest --preset msvc-debug -R "^station_(controller|sorting|sqlite_reopen|recovery)$"
```

[station_controller 和 station_sorting](../tests/StationControllerTest.cpp) 使用临时目录和本机临时端口，可以重复验证停止、再次启动、判定后断线和保存失败。两项测试都不需要打开主窗口。

配套仿真工程就绪后，可用独立的 Webots 场景复测六盘。脚本会启动仿真副本，打印本次结果目录。

```powershell
python ..\..\simulation\ProductionLine\controllers\ElectronicsLine\tests\verify_line.py --ui .\build\msvc-debug\VisionStation.exe --product lqfp48 --mode both --port 18521
```

在测试目录中对照三份记录。先从 `trace.csv` 看拍照、交接和进给顺序，再打开 `results` 下的 `placements.csv` 查看上位机记录的去向，最后用 `positions.txt` 核对 Webots 中每盘的实际坐标。默认全检场景应有 72 张图、6 次交接，A 盘回线，B 至 F 盘依次进入 NG 台 01 至 05 位。
