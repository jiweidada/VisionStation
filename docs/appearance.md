# 上位机浅色界面

## 选色依据

参考 [ChatGPT 官网浅色页面](https://chatgpt.com/) 和 [OpenAI 界面指南](https://developers.openai.com/plugins/concepts/ui-guidelines)。沿用白色面板、浅灰分区和近黑主按钮。检测状态的颜色按工位需要单独选择，判定同时显示文字，操作入口保留中文名称。

| 用途 | 颜色 | 工位里的例子 |
|---|---|---|
| 工作面板、普通槽位、缩放工具条 | `#FFFFFF` | 载盘明细、量测、历史复盘 |
| 页面、图像画布、缩略图区域 | `#F3F3F3`、`#F5F5F5`、`#FAFAFA` | 看图时周围保持浅色 |
| 主按钮 | `#0D0D0D` | 启动检测、查询、查看复盘 |
| 合格 | `#087554` | OK 和回线 |
| 不合格 | `#BC3446` | NG、超差、暂存，淡红底标出相应槽位 |
| 异常 | `#955307` | 缺图、等待核对、原图被换过 |

检测结束后，选中某盘可看到整盘槽位和单件大图。当前选中槽位用加粗边框区分。缩放、1:1、适应窗口和定位缺陷集中在图片下方。预览控件只画图片外围的底色和按钮，原图、标注图和量测值沿用检测结果。

## 修改入口

- [公共主题](../src/ui/Theme.cpp) 和 [状态色](../src/ui/Theme.h) 用于主窗口、调试、历史、报警、配方和复检。
- [主窗口布局](../src/ui/StationLayout.cpp) 负责工具栏宽度和结果列表的等待提示。窄窗口优先给配方和检测模式留空间，长路径悬停可以查看全名。
- [槽位缩略图](../src/ui/TrayMap.cpp) 按状态绘制边框和编号。每次切盘会在后台重新核对已记录的原图指纹，只有当前文件通过校验才能使用缓存的缩略图。同名文件变更后，卡片提示「已换图」，历史判定保持原样。[看图控件](../src/ui/ImageViewer.cpp) 由主窗口、放大窗口和复盘共用。
- [图标目录](../src/ui/icons/) 收录 [Lucide](https://lucide.dev/icons/) 的 41 个 SVG，来自 `lucide-static@1.96.0`。启动和停止图标填充为白色，下拉箭头改为灰色。其他图标随控件选择描边颜色。保留[原始许可证](../src/ui/icons/LICENSE)，分发时一并携带构建目录下的 `LICENSE-Lucide.txt`。[Lucide 授权说明](https://lucide.dev/license)

图标打包在 Qt 资源中，运行时无需联网。Windows 构建会复制 Qt SVG 运行库和 `imageformats/qsvg` 插件，Debug 版使用带 d 后缀的文件。

## 怎样复测

在已加载 MSVC 的工程目录编译并运行以下测试。

```powershell
cmake --build build/msvc-debug --parallel 4
ctest --test-dir build/msvc-debug -R '^(ui_tray_review|station_management|qt_batch_workflow)$' --output-on-failure
```

[复盘测试](../tests/ReviewAcceptance.h) 会检查图标加载、配方与模式控件间距、模式文字宽度、预览区底色、缩略图边界、缓存后的同名换图、切换原图、缩放与缺陷定位。默认截图在 `build/msvc-debug/batch-tests/ui/review`。打开 `ready.png` 查看待机，`tray-d.png` 查看 12 槽常规窗口，`compact.png` 查看 1020 × 650 的 16 槽小窗口，`pin-detail.png` 查看放大细节。
