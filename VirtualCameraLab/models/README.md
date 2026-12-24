# 虚拟工业相机型号库

[型号数据](catalog.json)提供 6 个工业相机参考型号，加上第一阶段的通用相机。运行 `python run.py --models` 查看可用选项。启动示例和拍照步骤见[主说明](../README.md)。

## 型号之间有哪些区别？

| 参考型号 | 传感器全幅 | 默认输出 | 像元尺寸 | 参考帧率 | 标准曝光范围 |
| --- | --- | --- | --- | --- | --- |
| [MV-CA013-A0GM / A0GC](https://www.hikrobotics.com/en2/source/vision/document/2026/12/4/MV-CA013-A0GMC_GigE_Area_Scan_Camera_datasheet_20250812_5866.pdf#page=2) | 1280 × 1024 | 1280 × 1024 | 4.8 µm | 92.8 FPS | 9～10,000,000 µs |
| [MER2-503-23GM](https://en.daheng-imaging.com/show-104-1904-1.html) / [23GC](https://en.daheng-imaging.com/show-104-1906-1.html) | 2448 × 2048 | 2448 × 2048 | 3.45 µm | 23.5 FPS | 20～1,000,000 µs |
| [acA2440-20gm](https://docs.baslerweb.com/aca2440-20gm) / [20gc](https://docs.baslerweb.com/aca2440-20gc) | 2464 × 2056 | 2448 × 2048 | 3.45 µm | 22.7 FPS | 28～10,000,000 µs |

同组黑白和彩色相机共用几何参数。型号库保留参考帧率，作为请求帧率的配置上限。所有型号启动时都设为 5 FPS，实际取流速度取决于 Webots 渲染速度、网络传输和主机负载。

| 型号 | 本版实现的输出格式，第一项为默认格式 | 最大增益 |
| --- | --- | --- |
| MV-CA013-A0GM | Mono8、Mono10、Mono12 | 16 dB |
| MV-CA013-A0GC | BayerRG8、BayerRG10、BayerRG12、RGB8、Mono8、Mono10、Mono12 | 16 dB |
| MER2-503-23GM | Mono8、Mono12 | 24 dB |
| MER2-503-23GC | BayerRG8、BayerRG12 | 24 dB |
| acA2440-20gm | Mono8、Mono12 | 8 位 36 dB，12 位 24 dB |
| acA2440-20gc | BayerRG8、BayerRG12、Mono8 | 8 位 36 dB，12 位 24 dB |

补充依据见[大恒规格表](https://www.daheng-imaging.com/uploadfile/2025/0423/20250423100058759.pdf#page=2)、[Basler 像素格式](https://docs.baslerweb.com/pixel-format)、[曝光](https://docs.baslerweb.com/exposure-time)和[增益换算表](https://docs.baslerweb.com/gain)。Basler 表内的 240 是模拟增益转入数字增益的阈值。8 位模式的最大原始值为 360，12 位模式为 240。这里以每 10 个原始单位对应 1 dB 进行换算。

## 上位机如何识别相机？

- 发现时厂商字段固定为 `VisionStation`，型号带 `VS-` 前缀。每个配置有单独序列号，可用 `--serial` 覆盖。选择型号时重新生成 XML 和寄存器配置。
- `ReferenceBrand` 和 `ReferenceModel` 说明参考的厂商、型号。`SensorWidth` 和 `SensorHeight` 是实际渲染尺寸。`DefaultWidth`、`DefaultHeight`、`DefaultOffsetX`、`DefaultOffsetY` 和 `DefaultPixelFormat` 用于恢复默认输出。
- `ExposureTime` 以微秒为单位，`Gain` 以 dB 为单位。6 个虚拟参考型号统一按 0.1 dB 调节，第一阶段的通用型号保留 1 dB 步进。通过 `GainUnitsPerDb` 可获得每 dB 对应的原始单位数。海康的 0.1 dB 步进是仿真选择。
- `PixelFormat` 列举当前设备能够发送的格式。改变格式后重新查询 `Gain` 上限和 `PayloadSize`。例如 Basler 先设 30 dB，再直接切到 12 位，设备会拒绝切换并保留原设置。先把增益调到 24 dB 以内再切换即可。
- `GevSCPSBigEndian` 表示 10 位和 12 位非打包数据的字节顺序。每个像素占用一个 16 位字，有效值在低位。默认大端，支持切换到小端。输出 Bayer 数据采用 RGGB 排列，彩色型号的 ROI 尺寸和偏移统一要求为偶数，防止红蓝位置互换。

## 模拟到什么程度？

- Webots 直接按传感器全幅渲染。假设相机距离和镜头焦距固定，以海康型号的 6.144 mm 有效宽度对应原场景水平视角，据传感器宽度与像元尺寸计算其余型号的视场角。Basler 默认从 (8, 4) 开始居中裁剪，可恢复到全幅。这是仿真的取景约定。
- 控制器从 Webots 获取 8 位 BGRA 数据。黑白格式先求亮度，Bayer 格式按各像素实际坐标取红、绿、蓝分量。10 位与 12 位数据由 8 位值线性扩展，便于验证传输、解包和显示，不会增加真实传感器的动态范围。
- 曝光影响渲染亮度，增益在数字域应用。只实现标准曝光模式的整微秒设置。未模拟传感器行周期、超短曝光、自动曝光、真实积分时间、压缩与打包格式、厂商私有功能或品牌专用 SDK。
- 从 [catalog.py](../catalog.py) 加载配置，用 [features.py](../features.py) 生成设备描述，并用 [Profile.cpp](../simulator/Profile.cpp) 解析同源设备参数。增加使用现有像素格式的型号时，可以在 JSON 中新增配置。应为新型号分配独立序列号，并检查增益上限、曝光、默认视野和格式。
