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

## 外部管线示例（Tool → External pipeline (Session)）

菜单 `Tool → 外部管线（Session）` 会打开一个**不使用 `CyMediaDis` 门面、也不使用
其内部 `ImagePipeline`** 的窗口（[`CySessionWindow.cpp`](CySessionWindow.cpp)）：

- 应用侧模拟相机：独立生产线程按 30fps 生成 640×480 RGB 帧；
- 应用侧自建 **20 帧环形缓冲**：生产者/显示/录制三方用槽位引用计数保证不互相覆盖；
- 应用侧自建显示线程：从环形缓冲取最新帧，通过
  `CyMediaDisSession::setExternalSource(true)` + `upImageData()/upImageFrame()`
  **同步**上传，CyMedia 内部没有帧队列、工作线程和原始帧缓存；
- 应用侧处理静态数据：冻结时保存最后一帧，面板 `needImage`/ROI 变化时由显示线程
  把冻结帧重新推入；绘制/移动/选中 ROI 也会触发重推；
- 鼠标坐标与像素颜色/灰度：实时流靠每帧采样，冻结时按 100ms 节流重推后采样；
- 应用侧录制：独立录制线程从同一个环形缓冲取帧，写 `session_record_*.raw`
  （5fps，RAW 头 `CYRAW1` + 宽高/位深/格式；真正的 H.264/MP4 编码应在这里接入
  FFmpeg 等编码器，CyMedia 本身不提供视频编码）；
- CyMedia 只提供 Scene/View/标注、`CyMediaDisSession`、灰度拉伸/测量面板。

它也演示了如何重写受保护的 `onGrayTestDrawModeChange()`，把测量面板的 ROI
形状请求接到自己的绘制工具。

> 这个示例刻意把「帧从哪来、缓存多少帧、何时录制、冻结时保留哪一帧」全部放在
> CyMedia 之外；`CyMediaDisSession` 只负责把一帧同步显示出来并喂给面板。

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
