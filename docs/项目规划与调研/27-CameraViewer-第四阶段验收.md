# CameraViewer · 第四阶段验收

2026 年 12 月 23 日　·　Windows x64　·　[下载独立软件](../../apps/CameraViewer/CameraViewer-1.0.0-win64.zip)　·　[操作说明](../../apps/CameraViewer/README.md)　·　[第三阶段 SDK](26-独立CameraSDK-第三阶段验收.html)

**现在可以直接在窗口里调相机了。** 打开 Webots 虚拟相机，再打开 CameraViewer，就能看实时画面、调曝光和增益、触发拍照。VisionStation、PLC 和 MySQL 都可以保持关闭。

[![CameraViewer 实时预览](27-CameraViewer验收/live.png)](27-CameraViewer验收/live.png)

这是通用虚拟相机发回的 A 盘第 6 槽。画面下方显示当前帧率、已收帧数、丢包和超时。点击图片可以查看原尺寸。

## 一、第一次怎么用？

1. 双击 [选择相机型号](../../simulation/VirtualCameraLab/SelectCamera.cmd)，选一台虚拟相机，等终端显示 `GVCP ready`。
2. 双击 [CameraViewer.exe](../../apps/CameraViewer/dist/CameraViewer.exe)。顶部选择设备，点击「连接」。如果相机是后来启动的，先点「搜索」。
3. 点击「开始预览」。在右侧修改曝光、增益、帧率、像素格式或取图区域，再点「应用参数」。程序会短暂停流，回读生效值后继续预览。
4. 点击「停止预览」，再点「触发拍照」。看到新图后按 Ctrl+S 保存。右上角「保存目录」可以打开照片或更换保存位置。

也可以在预览时直接按 Ctrl+S。这会保存按键时正在看的画面。需要一次新的曝光时，请使用「触发拍照」。

## 二、换个型号，界面会怎么变？

[![Basler 彩色虚拟相机预览](27-CameraViewer验收/basler.png)](27-CameraViewer验收/basler.png)

同一颗芯片，换成 Basler 彩色虚拟相机后，画面范围变了，增益上限也变成 36 dB。Viewer 只从 SDK 查询设备能力，型号配置仍由设备端管理。

这次还专门试了一个参数冲突。在 8 位模式下选择 36 dB，同时要求切换到 12 位。设备的 12 位上限只有 24 dB。提交失败后，界面读回原来的配置，预览继续。把增益改为 2 dB 后再次提交，切换成功，界面显示新的上限。

| 参考型号 | 首次拍照格式 | 改参后拍照格式 | 验收 |
| --- | --- | --- | --- |
| 通用 VS-GIGE-1280 | RGB8 | Mono8 | 通过 |
| 海康 MV-CA013-A0GM | Mono8 | Mono12 | 通过 |
| 海康 MV-CA013-A0GC | BayerRG8 | BayerRG12 | 通过 |
| 大恒 MER2-503-23GM | Mono8 | Mono12 | 通过 |
| 大恒 MER2-503-23GC | BayerRG8 | BayerRG12 | 通过 |
| Basler acA2440-20gm | Mono8 | Mono12 | 通过 |
| Basler acA2440-20gc | BayerRG8 | BayerRG12 | 通过 |

每款配置都先拍一张默认尺寸的图，再在预览中改为 640 × 480、偏移 (40, 24)、曝光 5000 µs、增益 2 dB、目标帧率 4 FPS。停流后再拍一张。**共保存 14 组文件**。7 张默认尺寸的原始图按相机时间戳和 Webots 同次采样核对。14 张 PNG 则全部与原始载荷独立转换的结果逐像素核对。

## 三、一张照片会留下什么？

| 文件 | 用途 |
| --- | --- |
| [image.png](27-CameraViewer验收/sample/image.png) | 双击就能看。保存的是完整画面，放大和十字线不会写入。 |
| [image.raw](27-CameraViewer验收/sample/image.raw) | 相机发来的原始像素。查看 12 位细节时可以从这里取值。 |
| [frame.json](27-CameraViewer验收/sample/frame.json) | 包括设备序列号、会话、帧号、设备时间戳、来源、位深对应的像素格式、行距、端序和拍照参数。 |

上面三个文件来自同一次软件触发。默认保存在 Windows「图片」下的 CameraViewer 文件夹，每次保存新建一个子目录。原始载荷和参数跟随画面一起保存，不受保存过程中后续调参的影响。

## 四、设备异常时看到了什么？

| 试验 | 实际结果 |
| --- | --- |
| 第 2 次触发时暂停传感器供图 | 界面仍能响应，提示超时，旧画面被清空。恢复后手动触发第 3 次，设备记录中只有第 1 和第 3 次交付图像。 |
| 预览期间关闭虚拟相机进程 | 进入断线状态。原相机重新启动后，自动恢复预览。会话编号变化，曝光 3800 µs 和增益 3 dB 恢复。 |
| 同一 IP 换成另一台设备 | 序列号不同，Viewer 停止重连。替换设备的控制日志中没有打开记录。原相机返回后，手动重连成功。 |
| 预览中关闭窗口 | 结束取图并释放设备。保存任务仍在进行时，程序会先等待写入完成。 |

[![替换设备被拒绝](27-CameraViewer验收/refused.png)](27-CameraViewer验收/refused.png)

预览和拍照的恢复方式有意分开。预览可以自动重连，软件触发失败时由操作人员决定是否重拍。换设备前请先点击「断开」。

## 五、如何复测？

程序使用 Qt 6.5.3、C++17、VS 2022 和 Camera SDK 1.0 的公开接口。相机收图和文件保存均在后台执行。测试通过 Qt Test 操作窗口，驱动实际 Webots 虚拟相机。发布包在新的目录解压，仅保留系统 PATH 后独立启动，正常退出。

```powershell
cd D:\AutomationLab\apps\CameraViewer
python tools/build.py --package
python tests/live.py
python tests/package_smoke.py
```

[自动化验收数据](27-CameraViewer验收/results.json)　·　[编译与离线测试](27-CameraViewer验收/build.log)　·　[小窗口截图](27-CameraViewer验收/compact.png)

本阶段验证了 Windows x64 与本机 Webots 虚拟相机。真实相机接入、厂商私有功能、硬件触发和 PLC 逐槽联动尚未验证。现有上位机、视觉算法和生产流程保持不变。
