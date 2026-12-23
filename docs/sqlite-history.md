# 旧版 SQLite 数据保存说明

> 本文记录旧版工位和默认自动化测试的文件格式。当前上位机正式数据存入 [MySQL 8.4](mysql.md)。旧库可只读查看，也可一次性导入空的 MySQL 工位库。

用 Qt 上位机启动一次检测。任务清单和标定准备好后，上位机会先建批，每盘结束就把结果保存到 SQLite。程序中途退出，也能查到已经提交的盘。原图、标注图和 CSV 仍保留在磁盘上。

## 一、先找到文件

| 从哪里启动 | 数据库位置 |
|---|---|
| 正常打开 VisionStation | Windows 默认 `%LOCALAPPDATA%\VisionStation\data\visionstation.db`。正常结束后，鼠标停在窗口底部的批次摘要上也能看到路径。 |
| 运行 `--ui-test` 或 `--plc-test` | 使用 `VISION_TEST_DIR`，未设置时使用可执行文件旁的 `batch-tests/ui`。电子件按产品、模式和来源分目录，每个目录下有 `visionstation.db`。 |
| 四孔圆件和界面复盘测试 | 圆件离线用测试根目录的 `visionstation.db`，联机用 `visionstation-online.db`，界面复盘用 `review/visionstation.db`。 |
| 运行 VisionStationCli | 维持原有命令行行为，只输出图片和 CSV。 |

开批、保存配方或记录调试操作等首次写入会创建正式库。新版首次写入旧库时会升级到结构版本 2。需要保留旧版运行环境时，请先[备份数据库和图片](management.md)。更换 Qt 运行目录时要一起带上 Qt SQL 运行库和 `sqldrivers` 文件夹。Windows 的构建目标已经配置好复制步骤。

## 二、想查上一次检测，怎么查？

直接在上位机右下角点击「历史查询」。选中批次后双击，就可以从整盘追溯到槽位原图、缺陷位置、当时的量测和分拣去向。[查看操作步骤与统计口径](history.md)

可以用 SQLite 客户端以只读方式打开文件。下面用的是正式上位机实际写入的字段。

**先看最近十批。** 其中 `batch_id` 是库内编号，`batch_no` 是结果目录名。按库内编号找明细，即使两次运行的显示编号相同也能分开。

```sql
SELECT batch_id, batch_no, product, version_no, status,
       planned_count, ok_count, ng_count, error_count, skipped_count, confirmed_count
FROM v_batch_summary
ORDER BY batch_id DESC LIMIT 10;
```

**再查最后一批的每一盘。** 检测结论和去向是两列，电子件只有收到放盘反馈后才有确认去向。

```sql
SELECT sequence, carrier, verdict, placement, read_state, inspect_state, save_state, error
FROM v_tray_history
WHERE batch_id = (SELECT max(id) FROM batches)
ORDER BY sequence;
```

**想找哪个槽位出了问题，可以继续往下查。**

```sql
SELECT t.sequence, s.slot_no, s.verdict, s.summary, s.error, s.source_path, s.marked_path
FROM trays t JOIN slots s ON s.tray_id = t.id
WHERE t.batch_id = (SELECT max(id) FROM batches)
  AND s.verdict IN ('NG', 'ERROR')
ORDER BY t.sequence, s.slot_no;
```

**想核对一次联机运行的回传顺序，可以按入库顺序看工位事件。**

```sql
SELECT tray_sequence, event_type, occurred_at, payload_json
FROM station_events
WHERE batch_id = (SELECT max(id) FROM batches WHERE run_type = 'ONLINE')
ORDER BY id;
```

库内时间为 UTC，显示的批次号沿用本机结果目录名。图片和结果目录的相对路径以数据库所在文件夹为起点，跨盘符时使用绝对路径。单独拷走数据库可以查文字和量测，查看图片还需要保留原文件及对应目录关系。

## 三、什么时候才允许回传？

以 LQFP-48 第 4 盘为例。

```text
开批和配方快照已提交                                 START_REQUESTED
    ↓
第 4 盘拍齐并回零，记录实物盘号和放盘前的余料、占位    TRAY_READY
    ↓
完成整盘检测，将盘、槽位、缺陷、量测和待回传事件一起提交 VERDICT_PENDING
    ↓
上位机发起判定写入                                   VERDICT_SENT
    ↓
收到写寄存器应答                                     WRITE_ACK
    ↓
轮询观察到判定回显                                   VERDICT_ECHO
    ↓
进给完成，核对余料和占位变化，回执和确认事件一起提交    FEED_CONFIRMED
```

事件只记录实际观察到的步骤。轮询没有读到回显时不会补造事件。收到同一盘的进给确认后，才能提交下一盘就绪。四孔圆件沿用累计数协议，单盘去向显示「未确认」。离线检测用 `INSPECTED` 标记结果已提交，不会产生设备回执。

[批次协调](../src/application/StationBatch.cpp)负责等待提交结果。[写入队列](../src/database/DatabaseQueue.cpp)让一批的写入在同一线程依次执行。[开批和收尾](../src/database/StationDatabase.cpp)与[逐盘保存](../src/database/TrayResults.cpp)沿用[初始建库脚本](../src/database/schema-v1.sql)，再在写入连接中升级结构。使用内置配方时，新参数自动创建版本，旧参数可以复用已有版本。选用了已保存配方时，按指定版本核对参数。每批额外保存实际模式、参数和参考图信息。

## 四、发生异常时，哪些数据还在？

- **标注图保存失败**会单独记录保存状态和错误，保留已得出的检测结论。无法量测的值为 `NULL`，判定为 `NA`。
- **CSV 导出失败**会标记 `export_status='FAILED'`。已经提交的盘和回执仍可以查询。
- **开批写入失败**会阻止 PLC 启动。中途事务失败时回滚本次写入、停止推进，联机时尝试请求停止，未提交的盘不会下发判定。窗口提示错误，程序尝试在本批结果目录写入 `database-error.log`。
- **进程中断或数据库不可写**可能留下 `RUNNING` 批次。未能核对现场时系统会尽量记为 `INTERRUPTED`。这两种状态都不能证明设备仍在运行。重新打开上位机后，由[任务恢复](recovery.md)核对上次的联机批次。

在「报警与日志」中可分开查询设备报警、人员操作和系统错误。SQLite 不可写时，界面也会尝试读取独立应急文件。[查看记录位置和处理办法](management.md)

联机统计以已确认的 `placements` 为准。若设备完成动作后恰好发生写入失败，现场和库内记录可能不一致，请结合现场反馈、日志和保留下来的 CSV 核对。

## 五、怎样复验？

完成 MSVC Debug 构建后，在项目目录运行三项专项测试。

```powershell
ctest --preset msvc-debug -R "^station_(controller|sorting|sqlite_reopen)$" --output-on-failure
```

[回环测试](../tests/StationControllerTest.cpp)在模拟 PLC 收到判定时独立读库，另用触发器模拟第二个槽位或放盘回执写入失败。[重开测试](../tests/StationDatabaseTest.cpp)在第 3 盘提交后结束子进程，不给它写批末报告的机会，再从另一个进程读库。
