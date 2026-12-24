# VisionStation 的 MySQL 数据库怎么用？

启动上位机，完成一批检测后，点「历史查询」就能看到这批数据。左上角会显示连接的服务器和库名。想单独看表，可以在项目目录打开 PowerShell 7。

```powershell
pwsh -File .\tools\Setup-MySql.ps1 -Console
```

进入 MySQL 后，先查最近 10 个批次，再看最近一批每盘的判定和放盘去向。输入 `exit` 退出。

```sql
SELECT batch_id, batch_no, product, version_no, status, processed,
       ok_count, ng_count, confirmed_count
FROM v_batch_summary ORDER BY batch_id DESC LIMIT 10;

SELECT sequence, carrier, verdict, placement
FROM v_tray_history
WHERE batch_id = (SELECT MAX(id) FROM batches)
ORDER BY sequence;
```

## 一、这台机器上装了什么？

| 项目 | 默认设置 |
| --- | --- |
| 数据库 | [MySQL 8.4 社区版](https://www.mysql.com/products/community/)，InnoDB，utf8mb4 |
| 实例 | 仅监听 `127.0.0.1:13306`，不注册 Windows 服务 |
| 库名和工位账号 | `visionstation`，按表授权，没有建表、删表或删除记录权限 |
| 配置 | `%LOCALAPPDATA%\VisionStation\data\station.mysql.ini` |
| 数据文件、启动参数、服务日志 | `%LOCALAPPDATA%\VisionStation\mysql-local\` 下的 `data`、`my.ini` 和 `server.log` |
| 程序依赖 | `third_party/mysql/` 下的 MySQL Windows ZIP 解压目录，包含服务端和客户端库 |

安装脚本为管理员和工位分别生成随机密码，使用当前 Windows 用户的 DPAPI 保护。上位机使用工位账号。配置文件是连接入口，备份资料时还需要单独备份 MySQL 数据、原图、参考图和报告。不要把配置或管理员凭据提交到仓库。

常规启动时若本机实例已停止，上位机会尝试启动它。关闭窗口后数据库仍可供其他窗口查询。需要手动停止时，先关闭上位机和数据库客户端，再执行 `pwsh -File .\tools\Setup-MySql.ps1 -Stop`。

## 二、换一台电脑怎么装？

在 [README 的开发环境](../README.md#windows-构建) 中安装同版本 Qt Sources 和 MSVC 套件。用 PowerShell 7.2 或以上版本在工程根目录执行。

```powershell
pwsh -File .\tools\Setup-MySql.ps1
cmake --preset msvc-debug -DCMAKE_PREFIX_PATH="D:/Qt6/6.5.3/msvc2019_64"
cmake --build --preset msvc-debug
.\build\msvc-debug\VisionStation.exe --check-database | Out-Host
.\build\msvc-debug\StationData.exe --summary
```

脚本首次下载[官方 Windows ZIP](https://dev.mysql.com/downloads/mysql/8.4.html)，校验 SHA-256，初始化实例并执行[建表脚本](../src/database/schema-mysql.sql)。重新运行会保留已有库和账号。只编译客户端时可指定 `-SdkOnly`，也可在 CMake 配置时传入 `-DMYSQL_ROOT=解压目录` 和 `-DQT_MYSQL_SOURCE=同版本Qt源码的qtbase/src/plugins/sqldrivers/mysql目录`。

可执行文件旁需要有 `libmysql.dll`、OpenSSL 运行库，以及 `sqldrivers/qsqlmysql.dll`（Debug 版文件名末尾多一个 d）。CMake 会自动部署。移动项目后，检查连接配置中的 `server` 和实例 `my.ini` 中的 `basedir`，两者都引用原安装目录。

如已有独立 MySQL 8.4 实例，在空库执行建表脚本，并按安装脚本给工位账号授权。将 `VISION_MYSQL_CONFIG` 指向自定义的 `*.mysql.ini` 文件，通过运行环境提供 `VISION_MYSQL_PASSWORD`。不要在配置中写明文密码。自定义连接由外部管理服务启动和停止。配置目录是保存相对图像路径的基准，多台电脑查看图片时还需能访问相同的文件。

```ini
[mysql]
host=127.0.0.1
port=3306
database=visionstation
user=visionstation
```

## 三、一盘数据是怎么保存的？

```text
开批 → 记录配方版本和快照 → 保存当前盘、槽位、缺陷、量测
                                      ↓
                                 事务提交成功
                                      ↓
                            联机时将判定回传给 PLC
                                      ↓
                           收到放盘反馈后单独保存回执
                                      ↓
                     提交批次状态 → 核对已入库盘序与去向
                                      ↓
                      暂存并发布 CSV → 报告状态改为 SAVED
```

- 批次和载盘分别在 `batches`、`trays`。明细在 `slots`、`defects` 和 `measurements`。
- `placements` 保存已确认的放盘去向。`station_events` 保存交接和恢复经过。检测事件的 `payload_json.images` 记录每张原图的槽号、字节数、读取时间和 SHA-256。四孔盘的一张共用原图记为槽号 0。
- 联机写连接按工位申请 MySQL 命名锁，防止重复接管。离线和复检按运行标识加锁，启动时只收尾已释放锁、仍记为运行中的任务。
- `batches.status` 表示任务结局，`export_status` 表示报告保存情况。缺图导致批次失败时，仍可以生成一份如实记录 ERROR 的报告。报告状态为 `PENDING` 时，应先核对数据库和结果目录，再使用文件。
- `recipes` 指向当前版本，`recipe_versions` 保存历次发布的参数。复检另建批次，保留原批次关联。
- `alarms`、`operation_logs`、`system_logs` 分别记录报警、操作和系统错误。时间按 UTC 毫秒保存，界面按本地时间显示。
- 历史查询通过独立的只读事务查看已提交的数据。原图、标注图和 CSV 保留在磁盘。数据库写入失败会停止推进并尝试记录应急日志，不会切换到 SQLite 继续写。

## 四、原来的 SQLite 数据怎么办？

**只查看旧数据**可以在「历史查询 → 打开历史库」选择旧的 `.db` 文件，无需导入。

**继续使用原批次和配方**时，先关闭上位机并备份旧库和图片。首次往新库写入之前，将旧库与 MySQL 配置保留在同一目录，保持原有图像相对路径。默认工位路径的导入命令如下。

```powershell
$old = "$env:LOCALAPPDATA\VisionStation\data\visionstation.db"
.\build\msvc-debug\StationData.exe --import-sqlite $old
.\build\msvc-debug\StationData.exe --summary
```

[导入工具](../tools/StationData.cpp)只读打开 SQLite v1 或 v2，先检查结构版本、完整性和外键，再在一个 MySQL 事务中保留原始编号、批次关联和配方版本。导入完成后输出各表行数。已有数据的目标库会被拒绝，写入失败会回滚。导入不复制图片，也不合并两个已有数据的库。独立的应急日志文件需另外保留。

## 五、开发时怎么验收？

**故障回归**可以直接运行下面的脚本。它使用单独的 MySQL 实例和全新的测试库，只监听本机 15367 端口。自动验证两种回执冲突、两处写入失败、正常放盘、离线异常退出和配方管理。加上 `-IncludeScale` 会再构造 25 万批次，测量历史查询和窗口响应。运行目录和测试库保留在 `build/mysql-stability`，其中的数据库配置只供本机测试使用。

```powershell
pwsh -File .\tools\Test-MySql.ps1 -BuildDir .\build\msvc-debug -IncludeScale
```

**已有库的可选索引**　新版建库脚本已包含 `batch_stats`。旧库可直接运行新版程序。需要减少大库统计的读取量时，可在空闲时段执行 `pwsh -File .\tools\Setup-MySql.ps1 -OptimizeHistory`。脚本先检查索引，缺失时再请求在线添加。该选项不修改检测记录或重新生成旧批次的图片指纹。若旧版上位机还在跑离线任务，请在任务结束后再启动新版，旧进程没有新的离线任务锁。

**与 Webots 联调**时也可以分别准备管理测试库和联机测试库。

默认 CTest 使用临时文件，保持测试与正式库隔离。实测 MySQL 时，每次用新的测试库，名称以 `visionstation_test_` 开头。以下命令只在当前 PowerShell 会话设置测试配置。

```powershell
$build = ".\build\msvc-debug"
$tag = [guid]::NewGuid().ToString('N').Substring(0,8)
$env:VISION_MYSQL_TEST_CONFIG = "$PWD\build\management-$tag.mysql.ini"
pwsh -File .\tools\Setup-MySql.ps1 -Name "visionstation_test_m$tag" -Config $env:VISION_MYSQL_TEST_CONFIG
& "$build\ManagementTest.exe" "$PWD\tests\samples\electronics\lqfp48" "$PWD\tests\samples\tray_missing_parts\tray_001.png" --mysql

$env:VISION_MYSQL_TEST_CONFIG = "$PWD\build\line-$tag.mysql.ini"
pwsh -File .\tools\Setup-MySql.ps1 -Name "visionstation_test_l$tag" -Config $env:VISION_MYSQL_TEST_CONFIG
python ..\..\simulation\ProductionLine\controllers\ElectronicsLine\tests\verify_line.py --product pico --mode both --recover --port 18665 --ui "$build\VisionStation.exe"
& "$build\StationData.exe" --summary $env:VISION_MYSQL_TEST_CONFIG
# 想手动查这批数据时，可在移除环境变量前执行下一行，输入 exit 退出。
# pwsh -File .\tools\Setup-MySql.ps1 -Name "visionstation_test_l$tag" -Config $env:VISION_MYSQL_TEST_CONFIG -Console
Remove-Item Env:VISION_MYSQL_TEST_CONFIG
```

第一组检查并发接管、报警处置、日志、配方切换、复检、原批次追溯和 CSV 导出。第二组需要 Webots 和已构建的 ElectronicsLine 控制器，检查 B 盘判定后中断、重启接续、六盘交接及分拣回执。测试库保留在本机实例中，便于复查。
