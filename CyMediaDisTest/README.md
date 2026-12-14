# CyMediaDisTest

这是 CyMedia 的示例与冒烟测试程序，包含：

- 图像/视频打开与回放
- 模拟图像采集（可切换测试图案、像素格式与位深 8/10/12/14/16/18）
- ColorMap / Bayer / YUV / 灰度拉伸 / 直方图
- 图形标注与 ROI 统计
- 中英文切换

`Capture → Test image format / Test image bit depth` 用于把生成的 RGB888 测试图
转换成任意 CyMedia 支持的像素格式（MONO / 打包 MONO / RGB / RGBA / BGR /
Bayer / YUY2 / 422/420 平面与半平面 / MJPG）再推给显示管线。YUV、MJPG 和打包
MONO 的位深由格式固定，选中后位深菜单会自动切到实际值并禁用。这两项选择会写入
同目录的 `CyMediaDisTest.ini`（`[Acq]` 段），下次启动自动恢复。

## 3.0 装配

主窗口直接演示"库只给组件、应用自己装配"：

- `CyMediaDisView`：内置场景，负责渲染/缩放/缩略图/拉伸/同步 `upImage()`；
- `CyDisDrawItem::ItemManager` + `DrawItemTool`：标注与 ROI；
- `CyMediaDisGrayStretch` / `CyMediaDisGrayTest`：应用创建、布局、喂数据；
- `CyTestFramePipeline`：应用侧 single-producer 管线（latest-wins 缓冲 + 唯一推送线程 +
  最近一帧缓存 + `needImage` 重推）；
- ROI：`ItemManager::roiSnapshot()` 生成 `CyMediaRoiSnapshot`（含 `spans`），面板只吃值；
- 鼠标：View 只发坐标，应用从最近一帧按 200ms 采样颜色；
- 停止顺序：先停推送线程（释放上传上下文），再销毁 ItemManager/Tool/面板/View。

## 在源码树中构建

推荐使用仓库根目录：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
cmake --build build --config Release --parallel
```

也可以打开根目录 `CyMedia.sln`，选择 `CyMediaDisTest` 工程。

## 在发布包中构建

发布包的目录结构是：

```text
CyMedia_Release/
├── include/
├── Bin/<arch>/<config>/
├── Lib/<arch>/<config>/
└── Demo/CyMediaDisTest/      # 本目录
```

本目录的 `CMakeLists.txt` 会自动在 `../..` 查找发布包中的 `include/`、`Lib/`、`Bin/`：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
cmake --build build --config Release --parallel
```

如果包被移动或拆开，可显式指定：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCYMEDIA_PACKAGE_ROOT="D:/sdk/CyMedia" `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
```

构建完成后，`CyMedia.dll`、FFmpeg DLL、翻译文件会复制到可执行文件旁边。Qt 运行库可用 `windeployqt` 部署，或把 Qt `bin` 加入 `PATH`。

> 发布包中的 Demo 只提供源码 + CMake，不包含预编译 exe。VS 工程文件保留在源码仓库根目录的 `CyMedia.sln` 中。
