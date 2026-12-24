# VisionStation V2.0 稳定性优化

这次沿着一盘产品的处理过程，检查三个问题。上位机凭什么确认放盘？数据库和报告能否对上？几个月后查回这批数据，还能否证明用的是同一张原图？

[完整验收记录和对比数据](../../../docs/项目规划与调研/22-VisionStation-V2.0-稳定性优化与验收记录.md)　·　[工位操作](station-controller.md)　·　[数据库安装与旧库索引](mysql.md)

## 一、从哪里开始读代码？

```text
读原图 → 同一份字节计算指纹、解码 → 原有视觉检测
                                      ↓
                     本盘结果、明细、指纹在同一事务提交
                                      ↓
                     联机时回传判定、持续核对 PLC 反馈
                                      ↓
                     进给证据一致 → 提交回执 → 更新界面
                                      ↓
               提交批次状态 → 核对盘序与判定 → 从库中读取回执
                                      ↓
                临时目录生成文件 → 最后发布 results.csv → SAVED
```

| 问题 | 代码入口 | 复验时应观察的行为 |
|---|---|---|
| PLC 回显或盘号冲突 | [PlcClient](../src/communication/PlcClient.cpp) 和 [RecoveryManager](../src/recovery/RecoveryManager.cpp) | 先收到正确判定，再改变寄存器 27 或下一盘号 25。应中断、报警，回执为 0 |
| 数据库与 CSV 不一致 | [逐盘事务](../src/database/TrayResults.cpp)、[收尾](../src/application/StationController.cpp)、[报告发布](../src/database/ReportExport.cpp) | 量测写入失败时不得下发判定。回执写入失败时保留已检结论。这两种失败都不得发布本批 CSV |
| 历史查询和窗口关闭慢 | [历史查询](../src/database/HistoryRepository.cpp)、[窗口后台任务](../src/ui/history/HistoryWidgets.h) | 先分页取主键，单批按运行标识读取。后台读取结束后只向仍有效的窗口投递当前结果 |
| 同名文件替换原图 | [指纹](../src/database/SourceEvidence.h)、[复检](../src/application/Recheck.cpp)、[复盘](../src/ui/history/ReviewPage.cpp) | 原图变更时隐藏该图，保留标注和记录。开批前发现变化，拒绝建批。开批后发现变化，受影响盘记 ERROR |
| 离线任务异常退出 | [启动检查](../src/application/StationRecovery.cpp)、[任务锁](../src/database/RecoveryStore.cpp) | 已失去写入进程的离线任务和复检标记为已中断，保留已提交盘。活跃任务、联机任务和只读归档不被收尾 |
| 配方和中文检索 | [配方筛选](../src/ui/history/HistoryWindow.cpp)、[日志检索](../src/database/Journal.cpp) | 同一产品的两份 V1 可分别查询、导出。输入「启动检测」和 START 能查到对应操作 |
| 缺少 MySQL 故障回归 | [测试入口](../tools/Test-MySql.ps1)、[回执和写库故障](../tests/RecoveryTest.cpp)、[进程异常退出](../tests/StationDatabaseTest.cpp)、[复检和日志](../tests/ManagementTest.cpp) | 在独立端口为各场景新建测试库，使用真实 MySQL 事务验证失败边界 |

## 二、怎么复测？

在 VisionStation 工程目录，使用已配置 MSVC、Qt 和 CMake 的 PowerShell 7 运行。下面使用项目默认的 Debug 构建目录。

```powershell
cmake --build --preset msvc-debug
ctest --test-dir build/msvc-debug -j 2 --output-on-failure
pwsh -File .\tools\Test-MySql.ps1 -BuildDir .\build\msvc-debug -IncludeScale
```

最后一条命令会在 `build/mysql-stability` 中使用独立的 MySQL 实例，端口为 15367。脚本不会切换上位机的正式配置。它在新库上模拟量测和回执写入失败，完成后尝试关闭自己启动的实例。脚本启动前就存在的实例由原使用者管理。只有测试库允许注入写入失败。

日常回归可省略 `-IncludeScale`。带上它会在新库写入 25 万批合成记录，每批一盘，单次提交 5,000 批。测试测量首页、单批复盘、恢复候选和批号搜索，并分别在约 200 毫秒和 10 毫秒后请求关闭历史窗口。25 毫秒定时器的最大间隔用来观察界面是否被阻塞。耗时受机器负载和缓存影响。测试会检查返回数据，原样打印耗时。

如需复测已有的性能库，在同一台电脑上选择脚本输出的运行目录。以下命令读取最近一次生成的性能测试配置。不要对已有数据再次使用 `--seed`。

```powershell
$config = Get-ChildItem .\build\mysql-stability\run-*\scale.mysql.ini |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
$name = (Select-String -LiteralPath $config.FullName -Pattern '^database=').Line.Split('=')[1]
pwsh -File .\tools\Setup-MySql.ps1 -TestInstance mysql-stability -Name $name -Config $config.FullName
$env:VISION_MYSQL_TEST_CONFIG = $config.FullName
$env:QT_FORCE_STDERR_LOGGING = '1'
.\build\msvc-debug\HistoryTest.exe --benchmark
Remove-Item Env:VISION_MYSQL_TEST_CONFIG
pwsh -File .\tools\Setup-MySql.ps1 -TestInstance mysql-stability -Stop
```

Webots 联调见 [MySQL 验收步骤](mysql.md) 和 [恢复场景](recovery.md)。三个场景分别使用 `--recover`、`--partial`、`--guards`，各自使用独立的测试目录和端口。核对去向时同时查看数据库的 `placements`、批次目录的 `placements.csv` 和仿真目录的 `positions.txt`。

## 三、如何判断报告能用？

- `SAVED` 表示报告已发布。任务本身的成功或失败看 `batches.status`，每盘的判定看 `trays.verdict`。
- `PENDING` 表示报告尚未确认发布。联机任务写库失败时先核对工位和数据库，保留原目录以及应急日志。不要把单个文件当成整批已完成的凭据。
- `FAILED` 表示报告没有正常生成。先查系统日志和结果目录，已经入库的盘仍然可以复盘。
- 数据库提交与文件改名分属两个系统，极端情况下断电仍可能留下部分文件。恢复供电后，应先核对状态与文件。原图指纹能发现文件替换，不能找回已删除的图片，仍需备份原图。
