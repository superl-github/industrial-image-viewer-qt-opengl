# CyMedia 库

> **3.0 结构变更**：门面 `CyMediaDis`、`CyMediaDisSession`、`ImagePipeline` 已删除；显示拆成 `CyMediaView` / `CyMediaAnnotation` / `CyMediaWidgets` 三个独立库。
> 最新装配与线程模型见 `CyMedia/View/View/README.md`，迁移记录见 `docs/3.0-view-only-migration.md`。
> 本文以下模块表/示例仍含 2.0 描述，仅作历史参考。

> 版本：`V 3.0.0`（结构变更）  
> 平台：Windows / Qt 5.14.2 / MSVC 2022  
> 显示模块详细设计见源码树 `CyMedia/View/View/README.md`（发布包内为 `include/View/README.md`）。

---

## 1. 模块

3.0 拆成六个静态库（没有 DLL），公共定义是 header-only 的 `CyMediaCommon`：

| 目标 | 目录 | 职责 | 依赖 |
| --- | --- | --- | --- |
| `CyMediaCommon` | `common/` | 像素类型、解析类型、日志、版本、导出宏 | —（INTERFACE） |
| `CyMediaCalc` | `Calc/Calculate/` | 直方图、拉伸参数、Bayer/YUV 转换、颜色空间转换 | Common |
| `CyMediaImage` | `Image/Parse/` | 图像 Raw/BMP/JPG 读写 | Common + Calc + Qt Core |
| `CyMediaVideo` | `Video/Parse/` | 视频 Raw/AVI/MP4（FFmpeg） | Common + FFmpeg + Qt Core |
| `CyMediaSupport` | `View/common/`、`Support/I18n/` | 日志、统一主库翻译、qrc 资源 | Common + Qt Core |
| `CyMediaView` | `View/View/Render` + `Dialogs` | 显示、缩略图、图像适配、对话框 | Common + Calc + Support + Qt/OpenGL |
| `CyMediaAnnotation` | `View/View/Annotation` | 图元、ItemManager、DrawItemTool | Common + Support + Qt Widgets |
| `CyMediaWidgets` | `View/View/Widgets` | 灰度拉伸/测量面板 | Common + Calc + Support + Qt Widgets |
| `CyMediaDisTest` | `../CyMediaDisTest/` | 示例/冒烟程序 | View + Annotation + Widgets + Image/Video + Qt |

### 1.1 解析格式

图像（`CyMediaImageParse`）：

| 操作 | 格式 | 说明 |
| --- | --- | --- |
| 读取 | Raw（v2 版本化头，兼容 v1） | `openImage()`；`magic=CYRW` + `version=2` + 40 字节头，v1 旧文件自动识别 |
| 读取 | Raw（无头） | `openImage_NotHeaderRaw()`，调用方提供宽高/位深/格式/偏移 |
| 读取 | BMP / PNG / JPEG | stb_image，8 位，Mono/RGB/RGBA |
| 保存 | Raw（v2 头 / 纯数据） | `ImageSaveOpe::rawAddHead` 控制是否写 40 字节 v2 头 |
| 保存 | BMP / PNG / JPEG | 仅 `info.bit == 8` |

- `.tif/.tiff` 后缀可被 `getTypeByPath()` 识别，但 stb_image 不提供 TIFF 解码。
- `.raw` 同时可能表示图像或视频，按业务选择 `CyMediaImageParse` 或 `VideoParser`。

视频（`VideoParser`）：

| 后缀 | 解析器 | 输出 |
| --- | --- | --- |
| `.raw` / `.rawv` | `VideoParseRaw` | 自定义 `RawFileHeader`，固定帧长 |
| `.avi` | `VideoParseFfmpeg` | FFmpeg 解码，RGB888，8 位 |
| `.mp4` | `VideoParseFfmpeg` | FFmpeg 解码，RGB888，8 位 |

`.mkv`、`.mov`、`.wmv` 等后缀不进入当前 `VideoSuffix` 路由。Raw 视频 `format=false` 读取文件头，
`format=true` 使用调用方提供的 `VideoParseInfo`；帧索引从 1 开始。

---

## 2. 仓库目录

```text
CyMedia/                       # 仓库根
├── CyMedia/                   # 库工程（四个静态模块）
│   ├── common/                # header-only：ImageTypes / ParseTypes / Export / Log / Version
│   ├── Calc/Calculate/        # 纯算法
│   ├── Image/Parse/           # 图像读写（BMP/JPG/RAW）
│   ├── Video/Parse/           # 视频解析（FFmpeg/RAW）
│   ├── View/                  # 渲染窗口
│   │   ├── View/              # 显示模块
│   │   └── common/            # 日志/翻译/资源注册实现
│   ├── Support/I18n/           # 主库统一翻译：.ts / .qm / update-translations.ps1
│   ├── resources/             # 图标、GLSL、ColorMap
│   ├── 3rdparty/              # FFmpeg / stb_image
│   ├── CyMediaCalc.vcxproj / CyMediaImage.vcxproj / CyMediaVideo.vcxproj / CyMediaView.vcxproj
│   └── CMakeLists.txt
├── CyMediaDisTest/            # 示例程序
│   ├── CyMediaDisTest.vcxproj
│   └── CMakeLists.txt
├── OutFile/                   # 构建输出（gitignore）
├── CMakeLists.txt             # 顶层 CMake
├── CyMedia.sln                # VS：四个静态库工程 + demo
├── GenRelease.bat             # 发布包生成
└── README.md
```

---

## 3. 公共头文件

发布包布局：

```text
include/
├── CyMediaBaseDef.h           # 聚合头
├── common/
│   ├── ImageTypes.h           # 像素格式、ImageShowInfo、色彩参数
│   ├── ParseTypes.h           # 文件后缀、ParseResult、视频信息/回调
│   ├── Log.h                  # LogLevel / LogCallback
│   ├── Language.h             # eLanguage
│   ├── Version.h              # VERSION
│   ├── Export.h               # CYMEDIA_LIB
│   └── DisLog.h               # 日志单例
├── View/
│   ├── Display.h              # 门面主入口（QFrame）
│   ├── DisplayTypes.h         # ItemType / StretchRange / 回调
│   ├── Session/
│   │   └── CyMediaDisSession.h # 无 UI 的显示会话（帧服务 + 拉伸 + 面板）
│   ├── Annotation/            # BaseItem / DrawItem / IItemProvider
│   ├── Dialogs/               # RAW 参数、License
│   ├── Widgets/               # 拉伸/统计/计时器头文件
│   └── README.md
├── Parse/
└── Calculate/
```

使用：

```cpp
#include "View/Display.h"                     // 显示门面（开箱即用）
#include "View/Session/CyMediaDisSession.h"   // 可选：自己装配时用
#include "View/Dialogs/CyMediaDisRawInfoDialog.h"
#include "Parse/ImageParse.h"
#include "Parse/VideoParse.h"
#include "Calculate/Calculate.h"
```

`Display.h` 只引入显示 API 所需的公共类型；QGraphics 标注、RAW 对话框、工具栏由独立头文件提供。

### 最小示例

```cpp
#include "View/Display.h"

QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
QApplication app(argc, argv);

auto* display = new CyMedia::CyMediaDis(parent);
layout->addWidget(display);

CyMedia::ImageShowInfo info(width, height, bit, CyMedia::MONO);
display->upImageData(info, data);

display->setColorMap("jet");
display->setDrawMode(CyDisDrawItem::Rectangle);
```

线程模型、信号、标注 UUID API、辅助面板见 `CyMedia/View/View/README.md`。

---

## 4. 构建

### 4.1 前置条件

- Windows 10/11 x64 或 Win32
- Visual Studio 2022（v143）
- Qt 5.14.2（MSVC 构建）
- Windows SDK 10
- FFmpeg 库位于 `CyMedia/3rdparty/ffmpeg`（仓库包含 x64/Win32 的 include、lib、dll）

### 4.2 Visual Studio

打开根目录 `CyMedia.sln`，选择 `Debug|x64` 或 `Release|x64`（Win32 需要对应 Qt 32 位安装）：

```text
OutFile/x64/Release/CyMediaCalc.lib
OutFile/x64/Release/CyMediaImage.lib
OutFile/x64/Release/CyMediaVideo.lib
OutFile/x64/Release/CyMediaView.lib
OutFile/CyMediaDisTest/x64/Release/CyMediaDisTest.exe
```

VS 工程由 Qt VS Tools（`QtMsBuild`）驱动；四个静态库工程的源文件列表分别对应 `Calc/Calculate`、`Image/Parse`、`Video/Parse`、`View`，demo 通过工程引用链接四个库并额外链接 FFmpeg 导入库。

### 4.3 CMake

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
cmake --build build --config Release --parallel
```

Win32：

```powershell
cmake -S . -B build-win32 -G "Visual Studio 17 2022" -A Win32 `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017"
cmake --build build-win32 --config Release --parallel
```

选项：

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `CYMEDIA_BUILD_IMAGE` | `ON` | 构建 `CyMediaImage`（BMP/JPG/RAW） |
| `CYMEDIA_BUILD_VIDEO` | `ON` | 构建 `CyMediaVideo`；只有它需要 FFmpeg |
| `CYMEDIA_BUILD_DEMO` | 顶层 `ON` | 构建 `CyMediaDisTest`（需要 Image + Video） |
| `CYMEDIA_DEPLOY_QT` | `OFF` | Demo 构建后执行 `windeployqt` |
| `CMAKE_PREFIX_PATH` | — | Qt 安装目录 |

只构建库：追加 `-DCYMEDIA_BUILD_DEMO=OFF`。

CMake 处理：

- `.qrc`、`.ui` 与 `Q_OBJECT` / `.moc`；
- Demo 的 `App_*.qm` 翻译文件；
- 主库翻译归 `CyMediaSupport`：`Support/I18n/*.ts` 全量提取，生成的 `.qm` 由 `CyMedia.qrc` 嵌入；CMake 提供显式目标 `update_translations`；
- x64 / Win32 的 FFmpeg include/lib（仅 `CyMediaVideo`）；
- FFmpeg DLL、Demo 翻译文件到输出目录（不再拷贝 `CyMedia.dll`）。

> 维护提示：新增源文件时同步更新对应模块的 `CyMedia*.vcxproj` 与 `CyMedia/CMakeLists.txt`；四个模块互相独立，不要把 `Calculate` 的源文件塞进 View 工程。

### 4.4 CMake 安装

```powershell
cmake --install build --config Release --prefix install
```

```text
install/
├── bin/avcodec-*.dll ...          # FFmpeg runtime（Video 模块）
├── bin/colorMap/                  # ColorMap 数据
├── lib/
│   ├── CyMediaCalc.lib
│   ├── CyMediaImage.lib
│   ├── CyMediaVideo.lib
│   └── CyMediaView.lib
└── include/
    ├── CyMediaBaseDef.h
    ├── common/
    ├── View/
    ├── Parse/
    └── Calculate/
```

Qt 运行库（`Qt5Core.dll`、`platforms/qwindows.dll` 等）由使用方用 `windeployqt` 部署。

---

## 5. 运行依赖

```text
Qt5Core.dll / Qt5Gui.dll / Qt5Widgets.dll / Qt5OpenGL.dll
platforms/qwindows.dll
avcodec-*.dll / avformat-*.dll / avutil-*.dll / swscale-*.dll ...   # 仅用到视频时
colorMap/
```

图标、GLSL、翻译通过 `.qrc` 编译进 `CyMediaSupport.lib`；ColorMap 从运行目录 `colorMap/` 读取。静态链接下资源由 `CyMedia::ensureResources()` 注册。主库翻译维护方式见 `Support/I18n/README.md`。

---

## 6. 线程与 OpenGL

- 在 `QApplication` 创建前设置 `QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts)`。
- `CyMediaDis::upImageData()` 可从采集线程调用；`ImagePipeline` 负责队列与处理线程。
- 低延迟：`setImageStackNum(1~3)` + 零拷贝 `ImagePipeline::submit(info, FrameBuffer)`；完全自管帧循环用 `setExternalSource(true)`。
- 工作线程的 OpenGL 上传依赖共享上下文，不跨线程直接操作渲染器。
- `ImagePipeline::Sink::onFrame()` 在工作线程执行；渲染上传在该回调内完成，尺寸/渲染完成信号排队到 UI 线程。

---

## 7. 发布包

```bat
GenRelease.bat          :: 增量生成
GenRelease.bat clean    :: 清空输出目录后生成
```

```text
OutFile/CyMedia_Release/
├── README.md
├── include/
│   ├── CyMediaBaseDef.h
│   ├── View/                  # 完整 View 头树（Demo 会直接 include）
│   ├── Parse/
│   ├── Calculate/
│   └── common/
├── Bin/
│   ├── x64/{Debug,Release}/   # FFmpeg DLL（没有 CyMedia.dll）
│   ├── Win32/{Debug,Release}/
│   └── colorMap/
├── Lib/
│   ├── x64/{Debug,Release}/   # 四个 .lib + PDB + ffmpeg/*.lib
│   └── Win32/{Debug,Release}/
└── Demo/
    └── CyMediaDisTest/        # 源码 + CMakeLists
```

`Demo/CyMediaDisTest` 提供源码、CMakeLists、UI/qrc、翻译与资源，不包含预编译 exe 或 DLL。包内构建：

```powershell
cmake -S OutFile/CyMedia_Release/Demo/CyMediaDisTest -B build-demo `
      -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
cmake --build build-demo --config Release --parallel
```

Demo 的 CMake 自动从包根目录查找 `include/`、`Lib/`、`Bin/`；包被移动或拆开时可用
`-DCYMEDIA_PACKAGE_ROOT=<package root>` 指定。

---

## 8. 设计约束

1. `Calculate`、`Parse`、`common` 不依赖 `View`；`View` 单向依赖公共类型。
2. `common/ImageTypes.h`、`ParseTypes.h`、`Log.h`、`Language.h`、`Version.h`、`Export.h` 分别承载独立职责；`CyMediaBaseDef.h` 是聚合入口。
3. `View/Display.h` 只引入显示 API 所需类型；标注实现通过 `View/Annotation/BaseItem.h` 单独引入。
4. `Display` 是唯一同时连接 `ImagePipeline` 与渲染器的位置。
5. `ImagePipeline` 不包含 QWidget / QGraphics / QOpenGLWidget。
6. 标注、面板、对话框位于独立子目录，业务层可按需引入。

---

## 9. 文档索引

| 文档 | 内容 |
| --- | --- |
| 源码树根目录 `README.md` | 仓库总览、模块与示例 |
| `CyMedia/View/View/README.md`（发布包 `include/View/README.md`） | View 分层、数据流、线程、API |
| `CyMediaDisTest/README.md` | Demo 源码树/发布包构建方式 |
| `GenRelease.bat` | 发布包生成 |
| `CMakeLists.txt` / `CyMedia/CMakeLists.txt` | CMake 构建入口 |

## 10. 第三方

- Qt 5.14.2（LGPL/商业许可）
- FFmpeg（LGPL/GPL，按构建配置）
- stb_image（public domain / MIT）
