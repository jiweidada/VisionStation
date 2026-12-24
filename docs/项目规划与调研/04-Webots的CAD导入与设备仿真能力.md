# Webots 的 CAD 导入与设备仿真能力

2026 年 12 月 16 日 · [回到总览](00-选题与验收总览.md) · [三维工位与相机选型](03-三维工位与虚拟相机选型.md)

**设备能力调研 · 现行工位对照**　[联机工位](../../simulation/ProductionLine/worlds/tray_pockets.wbt)已运行。下表区分当前实现与 Webots 可选能力，后文保留原始调研依据。

| 对象 | 现行实现 | 还不能据此证明 |
|---|---|---|
| 载盘与相机 | 网格模型、四个定位孔、固定顶视相机。按盘生成 PNG | 个人 CAD 全装配导入、真实镜头精度 |
| 机械臂与夹爪 | 预设控制点、运动学插值，夹爪闭合后载盘跟随 | 实物夹持力、滑落检测、通用机器人示教 |
| 输送带 | 控制器推进载盘和皮带标记，每次移动 640 mm | 依靠接触摩擦驱动的运输、打滑或动力学 |
| 载台气缸 | 四个直线驱动与位移反馈，20 mm 行程，夹紧步骤上限 1.50 s | 气路压力、实际负载能力与设备安全性能 |

**资料边界**　原调研基于 [Webots R2027a](https://github.com/cyberbotics/webots/releases/tag/R2027a) 的手册、模型和官方示例。下列 SCARA、真空吸盘、物理输送带及多排载盘数据属于候选方案。现有模型参数以 [StationConfig](../../simulation/ProductionLine/controllers/TrayTransfer/config/StationConfig.h) 和 [09 工位动作](09-Webots模拟PLC与工位控制详解.html) 为准。

### Webots 可选能力与待验证项

| 工位对象 | 现成的能力 | 需要自行设计或验证 |
| --- | --- | --- |
| CAD 托盘与工件 | 显示网格、材质和纹理，定义碰撞形状和质量 | 尺寸、坐标原点、槽位、接触面和运动关系 |
| 顶置工业相机 | 从三维场景产生图像，可以调视场、照明、焦点、噪声与畸变 | 何时取图、如何找槽、像素怎样换算到工作台、如何判定无法识别 |
| 四轴机械臂 | Epson SCARA T6 模型、各轴电机和位置反馈、末端工具接口 | 逆解、行程检查、速度规划、避让、示教与任务执行 |
| 吸盘或夹爪 | 接触吸附、吸附状态和受力断开，另有多指夹爪示例 | 工具坐标、抓空和掉件检测、释放后复检 |
| 传送带 | 接触输送、带速、加速度和定时运行 | 托盘到位、启停握手、停稳判定、逐排定位和打滑处理 |
| 气缸与开关 | 滑动关节、受力驱动、位置反馈、接触检测 | 挡停、推料、限位开关、超时及卡住后的处理。气路压力与流量需另建模型 |

## 1. 自己画的 CAD 怎么用

### 按手头文件选路线

| 已有文件 | 进入 Webots 的建议路径 | 保留内容与注意点 |
| --- | --- | --- |
| STL | 在 Shape 下引用 [Mesh](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/mesh.md) | 适合单个零件。单独设置外观。把需要独立移动的零件分别导出 |
| OBJ、DAE | 只要几何用 Mesh。需要原材质或纹理时用 [CadShape](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/cadshape.md) | OBJ 的材质文件、贴图和相对路径一起保留。检查材质与法线 |
| STEP / STP、IGES / IGS | 用原 CAD 软件或 [FreeCAD](https://www.freecad.org/features/) 导入，再导出 STL、OBJ 或 DAE | Webots 上述两个节点列出的直接输入格式不含 STEP 或 IGES。保留 CAD 母版，换尺寸时回母版修改 |
| SolidWorks、Creo、NX 等原生零件或装配 | 从原软件按运动部件导出网格。若能导出 STEP，也可走上一行 | 保留固定基准和装配原点，记录每条运动轴。普通网格不携带可执行的 CAD 配合与驱动 |
| 已有机器人 URDF | 用 Cyberbotics 的 [urdf2webots](https://github.com/cyberbotics/urdf2webots) 转为 PROTO 或 Robot 节点 | 检查网格路径、连杆、关节方向、零位、限位、质量和末端位姿。SolidWorks 装配可另查 [ROS 导出工具](https://github.com/ros/solidworks_urdf_exporter) 与所用版本的兼容性 |

**导入的第一步用一个已知尺寸做校验。** 例如托盘长边 320 mm，在 Webots 中应占 0.320 m。[FreeCAD 的 STL/OBJ 导出说明](https://raw.githubusercontent.com/FreeCAD/FreeCAD-documentation/main/wiki/Export_to_STL_or_OBJ.md)提醒这类网格本身没有统一长度单位。如果导出数值为 320，再换算到米。已经是 0.320 时不要再缩放。相机画面看起来合适也要核对碰撞体和关节尺寸。

### 一个托盘要分别处理三个问题

1. **相机看到什么。** 外观网格保留槽口、定位缺口、影响识别的倒角和表面颜色。内部螺纹、隐藏紧固件等可以简化。一个 Mesh 默认会合并文件中的多个网格，活动工件应有各自的刚体。
2. **零件实际能落在哪。** 在 [Solid](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/solid.md) 中用 boundingObject 定义接触边界。托盘可用薄底板、侧壁和隔条拼接。如果用一个满尺寸实心盒子覆盖所有槽，画面里有孔，放下的零件仍会悬在槽口上。无碰撞体时又可能穿过去。用 [View → Optional Rendering → Show All Bounding Objects](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/guide/the-user-interface.md) 检查。
3. **接触以后会发生什么。** 固定桌面可只配碰撞体。需要随传送带移动的托盘与可抓工件应配置 [Physics](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/physics.md)。质量、质心、惯量可按数据指定，接触摩擦由 [ContactProperties](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/contactproperties.md) 定义。重叠碰撞体按密度自动算质量时可能重复计入体积。

**进入 CAD 阶段后的第一个实验**　只做一块带单槽的托盘、一件可放入的工件和一件故意加宽的工件。分别验证能否落到槽底、顶在槽口、被推出或拿起。这样一开始就能发现比例、原点和碰撞边界错误。

## 2. 相机可模拟到哪一步

- **取图和视野**　在固定支架或机械臂末端安装 [Camera](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/camera.md)，控制器拿到最近一次采样的 BGRA 图像。相机观察方向与用户浏览整个工位的视角分离。可调水平视场角、分辨率和采样周期。若需要深度图，另有 [RangeFinder](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/rangefinder.md)。
- **画面干扰**　可改变 [光源方向和阴影](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/spotlight.md)、[材料粗糙度和金属度](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/pbrappearance.md)、[对焦平面](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/focus.md)、[镜头畸变](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/lens.md)、噪声和运动模糊。适合验证遮挡、整盘旋转、误检和重新定位。
- **上位机需要实现的触发**　托盘到位后记录仿真时刻，等停稳后的新采样再处理。给应用层图像加采样序号和任务号。读取接口本身只返回最近一帧，不能把连续读取两次当成两次曝光。跨仿真步异步使用图像时保存独立副本。
- **标注与评分**　[Supervisor](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/supervisor.md) 可改场景、记录实际坐标，[Recognition](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/recognition.md) 对已配置对象能生成分割标签。只给评估程序读取这些信息，视觉上位机根据相机像素、配方和标定独立输出。
- **不能直接外推的部分**　曝光和模糊参数属于渲染模型。不能用它验收某款工业相机的微秒触发延迟、网口丢包、真实镜头分辨率，或推断金属反光、透明胶路和微小划痕在产线上的检出率。从缺件开始，再逐项加入错位、错向和遮挡。

按早期多排载盘的假设参数估算，640 × 480、相机高 400 mm、水平视场 60° 时，基准面采样间距约 0.72 mm/像素。8 mm 的偏位约跨 11 个像素，0.1 mm 只占约 0.14 个像素。适合先验证槽位与明显偏移，精密测量需要重新设计视野和分辨率。

## 3. 机械臂和抓手能否真的取放

### 有与第二个项目匹配的四轴模型

[ScaraT6.proto](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/robots/epson/scara_t6/protos/ScaraT6.proto) 已定义两个平面旋转轴、末端旋转、竖直升降和相应位置传感器。可以固定底座，在 handSlot 挂接工具。另有 [UR 系列与三指夹爪抓取罐子](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/robots/universal_robots/worlds/ure.wbt)的示例。

**建议把机械臂模型当作被控制的设备。** 由本人决定怎样解算关节目标、选取连续解、生成 MoveJ / MoveL、暂停恢复和判定到位。记录目标与实际关节反馈的差异。仿真器的关节控制和刚体接触可以帮助验证这些过程，不能替代厂家伺服器、减速器误差、实际负载曲线或重复定位精度测试。

### 官方分拣例子有一个容易忽略的简化

[industrial_example.wbt](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/robots/epson/scara_t6/worlds/industrial_example.wbt) 展示 T6、传送带和水果分拣。核查[示例控制器第 38～47、59～73 行](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/robots/epson/scara_t6/controllers/scara_food_industry/scara_food_industry.py)可见，它会选择水果，直接更新水果位置并重置物理状态。适合学习工位布局和动作顺序，不能当作视觉识别或实际吸附成功的证据。

更符合本项目目标的是 [VacuumGripper](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/vacuumgripper.md)。接通吸盘后，需要满足接触条件才会与物体建立连接，presence 可以确认是否真的连上。可以设置最少接触点、拉脱和剪切强度。强度默认值 −1 表示不会因该项受力过大而断开。若要测试掉料，需要配置有限的值。

建议拿平顶小方块做三次对照。第一次吸盘悬空，第二次正确接触，第三次让已吸附工件超出设定的连接强度。应能区分「开了吸盘」「确实吸住」「中途掉件」。接触连接模型不能直接预测气密性、材料透气或真空泵选型。

### 上轮 3 × 4 托盘有一处布局风险

**在下面这组假设中，12 个槽只有中间 4 个能满足前两轴的水平位置约束。** 这个结果只针对发布版仿真模型、默认位置控制、下述摆法和居中吸盘。不能作为真实爱普生机器人的工作空间参数。

以第一轴旋转中心为平面坐标原点，零位时机械臂伸展方向为 +X。采用假设的 320 × 240 mm 多排载盘，长边沿 Y，另假设两方向槽距都是 80 mm，盘心在 (535, 0) mm。吸盘中心与末端旋转轴同轴。先忽略高度、碰撞和姿态约束。

| 槽排中心 X | Y = −120 mm | Y = −40 mm | Y = +40 mm | Y = +120 mm |
| --- | --- | --- | --- | --- |
| 455 mm | 太近 | 太近 | 太近 | 太近 |
| 535 mm | 有平面解 | 有平面解 | 有平面解 | 有平面解 |
| 615 mm | 太远 | 太远 | 太远 | 太远 |

**怎样复核**　根据[模型文件](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/robots/epson/scara_t6/protos/ScaraT6.proto)第 269～342 和 501～536 行、[关节锚点的相对坐标定义](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/hingejointparameters.md)和[电机位置软限位](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/motor.md)计算。

- 计入中间 Pose 的 363 mm 平移，零位下三个轴心的 XY 坐标相对机器人根节点分别是 (60, 0)、(370, 5)、(624.5, 0) mm。两段平面向量是 (310, 5) 和 (254.5, −5) mm。
- 第一、二轴在该模型中的目标角范围分别为 ±0.73 和 ±0.83 rad。对第二段向量按第二轴角度旋转后与第一段相加，所得向量长度约在 513.0～564.6 mm 之间。第一轴进一步限制方向，满足半径要求仍需查角度。
- 中间排的半径约为 536.5～548.3 mm。以 (535, 120) mm 为例，前两轴一组近似解是 (−0.0133, 0.5199) rad。近排半径最大约 470.6 mm，远排最小约 616.3 mm。以上为几何推算，尚未在仿真中执行。

**联动时的可选布局**　先用中间一排 4 个槽验证一次补料。这里的尺寸只供机械臂布局试算，起步拍照时可自由摆放。扩展到三排时，可让传送带沿 X 方向每次送进一排，实际停位用传感器与相机确认。每次移动后重新定位，不沿用移动前的抓放坐标。若需要一次停下覆盖全盘，也可缩小托盘或改用另一套关节范围经过核实的模型。供料位、抬升高度、整条运动轨迹和相机支架的避让仍需分别验证。

## 4. 传送带能否由上位机启停

**可以，前提是给它接入控制逻辑。** [ConveyorBelt.proto](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/objects/factory/conveyors/protos/ConveyorBelt.proto) 有长宽高、护边、速度、加速度和定时运行参数。其[默认控制器](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/objects/factory/conveyors/controllers/conveyor_belt/conveyor_belt.c)启动时读取带速和定时参数，按条件停机。原样放入不会自动接收 Modbus 命令。

- 若只观察输送，先用现成模型。要反复响应启停、点动和送料请求，可基于 [Track](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/track.md) 和 LinearMotor 构建可控带面，或在自己的派生工位中给传送带加入适配控制器。
- 带面与工件要按物理接触配置。带面运动量、托盘实际位移和最终槽位位置是三个量。摩擦、加减速和挡块接触会改变结果。Track 的电机控制不提供力反馈。
- 用 [DistanceSensor](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/distancesensor.md) 模拟到位检测，用 [TouchSensor](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/touchsensor.md) 观察挡块接触。普通射线测距可能按碰撞几何命中，视觉相机使用渲染几何，二者不一致时先查碰撞体。
- **可做的实验**　带速取 0.20 m/s，若控制环节晚 40 ms 才请求停车，匀速阶段已经多前进 8 mm，后续还要加上制动与滑移。以同一场景比较定时停车、传感器停车、停稳后视觉修正三种方法的实际偏差。此处 8 mm 是假设下的计算值。

## 5. 气缸能仿真多真

若单独练习建模，可以从一个短行程侧推定位缸开始。固定缸体、活塞杆和推板按运动关系拆分。杆和推板组成同一个活动刚体，沿一根轴伸缩。

| 需要模拟的行为 | 可采用的机制 | 怎么验 |
| --- | --- | --- |
| 伸出、缩回、行程终点 | [SliderJoint](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/sliderjoint.md) 限定平移方向，[JointParameters](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/jointparameters.md) 指定上下止点、阻尼和静摩擦 | 下发伸出后曲线逐步变化，缩回后恢复到原点 |
| 速度、推力上限、受阻 | [LinearMotor](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/linearmotor.md) 配合运动部件的质量和碰撞形状 | 空载能到终点，加入挡块后出现位置误差。用有限驱动力，避免直接改推板坐标 |
| 两个磁性开关的逻辑 | 用 [PositionSensor](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/positionsensor.md) 的实际行程生成前后端位信号 | 未走完行程时两个信号可以都为假。端位增加回差，检查接近边界时是否反复跳变 |
| 接触定位、卡料和超时 | 用触碰或行程反馈确认动作，模拟 PLC 管理命令和超时 | 堵住推板、延迟反馈或故意让开关失效。系统能区分到位、受阻和无反馈 |
| 气压、阀响应、耗气量、泄漏 | 本次未查到完整的现成气动回路模型。[Fluid](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/fluid.md) 主要处理浸没、浮力和阻力。更深的气动模型可另行计算并通过[物理插件](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/introduction-of-the-physics-plugins.md)施加力 | 未建立气路方程和对照数据前，只报告执行器动作与控制时序，不用来选缸径或核算耗气量 |

注意 Webots 的 [Cylinder](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/cylinder.md) 是圆柱几何体。给它画出缸筒外观后，仍需关节、驱动和传感器才能组成可工作的模拟气缸。

## 6. 后续对照工位与参考示例

**[视觉项目](01-工业视觉检测与设备控制平台.md)的备选侧推工位**　现有工位用机械臂搬盘、四个气缸夹紧。若要比较不同定位结构，可改用以下侧推实验。托盘进站，到位传感器触发停车，侧推缸将托盘推向基准边，确认托盘稳定后采集新图，视觉程序输出空槽编号和坐标。先在场景中手动补件，再复拍。此阶段能验证采集时序、误检、卡料、通信超时和任务追溯。

**[机器人项目](02-机器人三维仿真与运动控制上位机.md)的可选联动**　 上位机收到任务号和目标位置，检查供料位、放置位、工具高度与路径。取件后检查吸附反馈，放置后退出视野，再由视觉端确认是否补对。预期槽位和物体实际坐标只交给评分程序。

### 按阶段选看的官方样例

在 Webots 的 [File → Open Sample World](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/guide/the-user-interface.md) 中可按文件名搜索。起步先看 camera.wbt。下面的链接指向对应版本的场景文本，供核对设备组成。

| 样例 | 先观察什么 |
| --- | --- |
| [camera.wbt](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/samples/devices/worlds/camera.wbt) | 相机的像素输入与观察者视角有什么区别 |
| [industrial_example.wbt](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/robots/epson/scara_t6/worlds/industrial_example.wbt) | 先看全貌。区分机械臂运动、传送带布局和脚本移动水果 |
| [track.wbt](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/samples/devices/worlds/track.wbt) | 输送面如何与物体接触 |
| [linear_motor.wbt](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/samples/devices/worlds/linear_motor.wbt) | 滑动关节怎样变成推杆。此例演示直线驱动 |
| [vacuum_gripper.wbt](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/samples/devices/worlds/vacuum_gripper.wbt) | 何时建立接触连接，怎样知道吸住了物体 |
| [ure.wbt](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/projects/robots/universal_robots/worlds/ure.wbt) | 作为可选对照，观察夹指与吸盘抓取的差别 |

**验收建议**　每次保存输入场景、指令、传感器读数、相机采样时刻、结果与异常原因。统计停位偏差、槽位正确率、取件和放置是否成功、失败后是否能重试。对出现穿透或抖动的场景先复核碰撞体与 [仿真步长](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/reference/worldinfo.md)，分别记录仿真时间和电脑实际耗时。

**作品展示**　说明本人完成的 CAD、标定、视觉算法、运动规划和联调工作，以及使用的官方模型。[Webots 授权说明](https://raw.githubusercontent.com/cyberbotics/webots/R2027a/docs/guide/webots-license-agreement.md)提示部分素材有独立许可，例如本版 ConveyorBelt 的文件头限定在 Webots 中使用。公开资料时保留原有许可并逐项核对。
