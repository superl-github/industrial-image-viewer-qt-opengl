# CyMedia 图像/视频处理与显示库

> 文档入口：
> - 库级说明：[`CyMedia/README.md`](CyMedia/README.md)
> - 显示模块：[`CyMedia/View/README.md`](CyMedia/View/README.md)
> - 示例程序：[`CyMediaDisTest/README.md`](CyMediaDisTest/README.md)
> - 编码规范：[`docs/coding-style.md`](docs/coding-style.md)
> - 发布包：[`GenRelease.bat`](GenRelease.bat)

> **3.0 结构变更（重要）**：`CyMediaDis` 门面、`CyMediaDisSession`、`ImagePipeline`、`imgShow`、`IItemProvider` 已删除。
> 库现在由 `CyMediaView` / `CyMediaAnnotation` / `CyMediaWidgets` 三个独立静态库组成，帧队列、线程、缓存与面板喂数据全部由应用层实现。
> 最新装配方式、线程模型与公共头清单见 [`CyMedia/View/README.md`](CyMedia/View/README.md)；迁移步骤见 [`docs/3.0-view-only-migration.md`](docs/3.0-view-only-migration.md)。
> **本文以下仍保留 2.0 章节**（含 Pipeline/Display/Session 示例），仅作历史参考，不要按其中的 API 编写新代码。

## 1. 概述
CyMedia 是一个基于 **Qt5.14.2** 和 **OpenGL** 的 C++ 库（**2.0**），主要用于：
- **高性能图像显示**（Mono、Bayer、RGB、RGBA、多种 YUV 格式，8~31 位深度）
- **图像计算**（直方图统计、灰度拉伸、颜色空间转换、均匀度等）
- **交互式绘图**（点、线、矩形、椭圆、多边形等 ROI 标注）
- **图像文件解析/保存**：Raw（**v2 版本化头**，兼容 v1 旧文件）+ BMP、PNG、JPEG（8 位）
- **视频文件解析**：带自定义头的 Raw 视频、AVI、MP4（FFmpeg），输出 RGB888
- **零拷贝帧输入**：`ImagePipeline::submit(info, shared_ptr<const FrameBuffer>)`，省掉入队与原始帧缓存两次整帧 memcpy

内部采用 **双缓冲纹理**、**OpenGL 着色器** 实现高效渲染，并提供了灰度拉伸、颜色映射、Bayer 去马赛克（双线性 / Malvar / AHD）、YUV 转换等图像增强功能，适用于**工业相机**、**医疗影像**、**科研采集**等场景。

2.0 的定位是"渲染引擎 + 可选管线"：库只负责渲染、标注、计算与文件 I/O，帧队列/处理线程/门面/会话都按需装配；安装出来的 SDK 只包含 6 个公共头（见 6.2）。

### 1.1 当前目录结构

```text
CyMedia/
├── CyMedia/                 # 七个静态模块 + 公共头
│   ├── common/              # header-only：ImageTypes / ParseTypes / Export / Log / Version
│   ├── Calc/                # 计算：色彩转换、直方图、去马赛克
│   ├── Image/Parse/         # 图像：BMP/JPG/RAW 读写（不依赖 FFmpeg）
│   ├── Video/Parse/         # 视频：FFmpeg / RAW 视频
│   ├── View/                # 渲染窗口 + 标注 + 面板
│   │   ├── Render/          # 内置场景 / OpenGL 后端
│   │   ├── Annotation/      # 图元 / Manager / Tool
│   │   ├── Widgets/         # 灰度拉伸 / 灰度测量 / 直方图
│   │   ├── Dialogs/         # RAW 参数 / 录像提示 / License
│   │   └── common/          # common 的 Qt 实现（日志、翻译、资源注册）
│   ├── Support/I18n/        # CyMediaSupport 统一翻译：.ts / .qm / 更新脚本
│   ├── resources/           # ICONS / GLSL / colorMap
│   ├── 3rdparty/            # FFmpeg / stb_image
│   ├── CyMedia.qrc
│   ├── CyMediaCalc.vcxproj / CyMediaImage.vcxproj / CyMediaVideo.vcxproj / CyMediaSupport.vcxproj
│   ├── CyMediaAnnotation.vcxproj / CyMediaWidgets.vcxproj / CyMediaView.vcxproj
│   └── CMakeLists.txt
├── CyMediaDisTest/          # 示例/冒烟测试程序（链接全部模块）
├── OutFile/                 # 构建输出（已忽略）
├── CMakeLists.txt           # CMake 顶层入口
├── CyMedia.sln              # VS 解决方案：七个静态库工程 + demo
├── GenRelease.bat           # 静态发布包生成
└── README.md
```

`View` 的内部结构、数据流和线程模型见 [`CyMedia/View/README.md`](CyMedia/View/README.md)。

---

## 2. 总体架构思维导图（Mermaid）

```mermaid
mindmap
  root((CyMedia))
    显示模块 CyMediaDis
      ::: 门面 + UI 适配
      图像管线 Pipeline
        帧队列 / 工作线程 / 统计 ImagePipeline
        零拷贝帧输入 FrameBuffer / shared_ptr 提交
        格式转换 ImageProcessor
      渲染层 Render
        核心控件 CyMediaDisView
        OpenGL 渲染后端 CyMediaDisViewBckDraw
        缩略图导航 CyMediaDisViewThumbnail
        场景管理 CyDMediaDisScen
      标注层 Annotation
        基类 BaseItem
        具体图形 Item_Rect / Item_Line / Item_Ellipse / Item_Point / Item_Polygon
        管理 ItemManager / DrawItemTool
      辅助控件 Widgets（CyMedia::Widgets）
        自绘直方图 CyMedia::Widgets::CyHistogramView（柱形 / 折线 / 半透明轮廓）
        灰度拉伸 CyMedia::Widgets::CyMediaDisGrayStretch
        灰度统计 CyMedia::Widgets::CyMediaDisGrayTest
        录制时间 CyMediaRecTimeW
        自定义控件 CyMedia::Widgets::CustomWidget（cycustomwidget）
      界面外壳 Ui / Dialogs
        ImageShowWindow
        RAW 参数 / License
    计算模块 CyMediaCalc
      ::: 直方图、拉伸参数、颜色转换
      单通道计算（Mono / Bayer / YUV / RGB）
      多通道统计（均值、最大/最小、标准差、均匀度）
      自动拉伸参数计算
      颜色空间转换（sRGB ↔ Linear RGB, RGB ↔ HSV/Lab）
      图像格式解包（Mono10P/12P 等）
    解析模块 CyMediaParse
      ::: 文件读写
      图像：Raw（v2 版本化头，兼容 v1 旧头）、BMP/PNG/JPEG（8 位）
      视频：Raw（自定义头）、AVI、MP4（FFmpeg → RGB888）
    公共定义 CyMediaBaseDef
      ::: 枚举、结构、回调
      像素格式 ePixType
      图像信息 ImageShowInfo
      颜色空间选项 DemosaicingMethod / YUVTransMethod / StretchType
      回调函数 LogCallback
    依赖与配置
      Qt（Widgets, OpenGL, Core）
      OpenGL 3.3+
      FFmpeg / stb_image
```



## 3. 模块详解

### 3.1 显示模块 (`CyMediaDis`)

显示模块的分层、数据流、线程模型和公开 API 见
[`CyMedia/View/README.md`](CyMedia/View/README.md)。

该模块提供完整的图像显示窗口，集成渲染、交互、工具面板。

#### 核心类

| 类名                      | 职责                                                         |
| :------------------------ | :----------------------------------------------------------- |
| `CyMediaDis`              | 主窗口控件（继承 QFrame），装配视图与标注，对外提供图像更新、缩放、绘制、语言切换等接口；帧相关逻辑委托 `CyMediaDisSession`。 |
| `CyMediaDisSession`       | 无 UI 的显示会话：帧队列/工作线程、共享上传上下文、拉伸状态、面板喂养。可配合 `CyMediaDisView` 脱离门面自行装配。 |
| `ImagePipeline` / `ImageProcessor` | 与 UI 无关的帧缓存、工作线程、格式转换、帧率统计与像素采样；支持 `shared_ptr<const FrameBuffer>` 零拷贝提交。 |
| `CyMediaDisView`          | 基于 `QGraphicsView` 的视图控件，负责显示图像、处理鼠标/键盘交互（缩放、平移、旋转）、管理缩略图。 |
| `CyMediaDisViewBckDraw`   | OpenGL 渲染引擎，管理纹理、着色器、双缓冲，支持多线程异步上传图像数据。 |
| `CyMediaDisViewThumbnail` | 缩略图导航小窗口，显示全景缩略图并标识当前视口位置，支持拖拽定位。 |
| `CyDMediaDisScen`         | `QGraphicsScene` 派生类，提供鼠标位置信号和文件拖放支持。    |
| `GetRawInfoDialog`        | RAW/裸视频参数对话框，头文件位于 `View/Dialogs/`。         |

#### 主要功能接口（`CyMediaDis`）

- **图像更新**
  `bool upImageData(ImageShowInfo info, uint8_t* data, bool force)`
  支持多线程调用；帧进入有界队列，由工作线程处理后交给渲染层。`force=true` 时队列满会覆盖最早帧。
- **零拷贝更新（高级）**
  `ImagePipeline::submit(info, std::shared_ptr<const FrameBuffer>, force)`
  帧数据由调用方持有（`FrameBuffer::owner` 保证生命周期），管线不再做入队与原始帧缓存两次整帧拷贝；同一块缓冲在 `onFrame()` 返回前不得复用。
- **帧缓存**
  `setFrameCache(bool)` / `isFrameCacheEnabled()`
  打开后保留最近一帧原始数据，供鼠标像素采样与参数变化后的重处理。
- **外源模式**
  `setExternalSource(bool)` / `isExternalSource()` / `releaseUploadContext()`
  完全绕过内部管线：`upImageData()` 在调用线程直接上传纹理，适用于相机回调/多窗口等自管帧循环的场景；关闭前需先停推流并释放上传上下文。
- **灰度拉伸**
  `void setStretchType(StretchType type)`
  `void setStretchPara(uint32_t start, uint32_t end)`
  支持 Gray / HSV / Lab 三种拉伸方式。
- **Bayer 去马赛克**
  `void setDemosaic(DemosaicingMethod method)`
  可选 None / Bilinear / Malvar / AHD。
- **YUV 转换**
  `void setYUVMethod(YUVTransMethod method)`
  支持标准转换或仅显示 Y 通道。
- **颜色映射**
  `bool setColorMap(const QString& mapName)`
  内置多种伪彩色映射（类似 OpenCV 的 colormap）。
- **绘图标注**
  `QUuid addItem(ItemType type)` 添加图形，`removeItem` 清除图形，支持点、线、矩形、椭圆、多边形。
  图形可选中、拖拽、修改尺寸；增删/选中/几何变化统一由 `ItemManager` 的信号发布
  （`itemAdded` / `itemRemoved` / `itemSelectionChanged` / `itemGeometryChanged`），
  门面不再重发这些事件，也不再暴露 `items()/getItem()` 等 `BaseItem*` 接口。
  灰色测量面板只接收 `setRoiSnapshot(type, point, path, preview)`，不再查询标注层。
- **缩略图**
  `void setThumbnailEnable(bool enable)` 控制缩略图是否启用。
- **工具面板**
  内置灰度拉伸控件 (`CyMedia::Widgets::CyMediaDisGrayStretch`) 和灰度统计控件 (`CyMedia::Widgets::CyMediaDisGrayTest`)，
  两者**默认不创建**：首次访问 `stretchWidget()` / `grayTestWidget()` 或调用
  `setXxxVisible(true)` 时才创建；也可用 `setStretchPanel()` / `setGrayTestPanel()`
  注入调用方自建的实例（可嵌进自己的布局）。
  两者的直方图均由自绘控件 `CyMedia::Widgets::CyHistogramView` 渲染：支持柱形/折线/半透明轮廓三种风格，
  "每格灰度级 / 每格计数"可在界面上精确设置，Y 轴可自动或手动调整，
  鼠标读数固定显示在绘图区左上角；灰度拉伸的 Bayer 图像可选择"按原始数据统计"以跳过去马赛克。
   灰度拉伸面板还支持竖向紧凑布局（`setOrientation(Qt::Vertical)`），便于嵌入图像窗口侧边：
   控制行、竖向直方图、拉伸上限、拉伸下限、复位按钮自上而下排列。

#### 渲染后端（`CyMediaDisViewBckDraw`）关键点

- 使用 **OpenGL 3.3 Core Profile**，着色器动态编译（根据图像格式选择 variant）。
- 双缓冲纹理（前台/后台），纹理上传用 `glFlush()` 提交，跨共享上下文由驱动保证可见性（不再每帧 `glFenceSync` 忙等）。
- 支持 **Mono（含 10/12-bit packed）**、**Bayer**、**RGB/RGBA**、**YUV（Packed/Planar/Semi-Planar）**。
- 自动处理 8/16/32 位数据，并转换为浮点纹理或整数纹理。
- 提供 **FPS 统计**（渲染帧率 / 纹理上传帧率）。

#### 图形绘制子系统

- **`BaseItem`**：所有图形项的抽象基类，提供唯一 ID、选择/聚焦、手柄控制、右键菜单框架。
- **具体图形**：`Item_Rect`, `Item_Line`, `Item_Ellipse`, `Item_Point`, `Item_Polygon`，每个实现自己的绘制和交互逻辑。
- **`ItemManager`**：管理所有图形项的增删改查，维护选中状态。
- **`DrawItemTool`**：通过事件过滤器将鼠标事件转发给当前正在绘制的图形项，支持替换模式（绘制新图形时替换已有图形）。

------

### 3.2 计算模块 (`CyMediaCalc`)

提供图像统计、转换、拉伸参数计算等纯算法功能，不依赖 Qt 界面。

#### 主要函数（命名空间 `CyMediaCalc`）

| 函数                                                         | 功能                                                         |
| :----------------------------------------------------------- | :----------------------------------------------------------- |
| `computeGrayHistogram` / `computeRGBHistogram` / `computeBayerHistogram` / `computerYUVHistogram` | 计算直方图（可选 `RoiSpan` 扫描线区间过滤）和统计量（均值、最大/最小、标准差、均匀度） |
| `computeGrayStretchPara`                                     | 根据直方图自动计算拉伸起始/结束值                            |
| `bayer2RGB` / `YUV2RGB` / `monoUnPack`                       | 格式转换（Bayer → RGB / YUV → RGB / 10、12-bit packed → 16-bit）；Bayer 双线性与 AHD 均为行内核 |
| `RGBPixel2Strtch` / `RGBT2StretchOneFast`                    | 将 RGB 像素转换为灰度/HSV-V/Lab 亮度值，用于拉伸             |
| `srgb2linear` / `linear2srgb` / `RGBPixel2LAB`               | sRGB ↔ 线性 RGB / Lab 转换                                   |
| `copyAlignImage`                                             | 图像内存对齐复制                                             |

> **ROI 统计**：`compute*Histogram` 末尾有可选 `const std::vector<RoiSpan>* spans` 参数（默认 `nullptr`，统计整幅图像）。面板在 ROI 变化时把矩形/椭圆/多边形压成每行 `[x0,x1)` 区间，只遍历 ROI 覆盖的像素。2.0 起旧 `mask / useMask` 参数已移除：ROI 过滤统一走 spans，`DrawItem` 的 `pathToMask / rasterizePathMask` 一并删除。Bayer 的 AHD 走 uint16 padded 平面内核，输出与旧 double 实现逐位一致。

------

### 3.3 解析模块 (`CyMediaParse`)

解析层分为图像解析 `CyMediaImageParse` 与视频解析 `VideoParser`。两者都通过后缀选择解析器；`.raw` 同时可能表示图像或视频，需要按业务选择对应 API。

#### 图像

| 能力 | 格式 | 说明 |
| --- | --- | --- |
| 读取 | Raw（v2 版本化头，兼容 v1 旧头） | `openImage()`；校验 `magic= CYRW`、`version`、`headerSize`，并要求 `dataOffset + length == fileSize`；v1 文件（旧 21 字节 packed 头）自动识别 |
| 读取 | Raw（无头） | `openImage_NotHeaderRaw()`；调用方提供 `info`、`dataOffset` |
| 读取 | BMP / PNG / JPEG | `openImage()`；stb_image 解码为 8 位，通道数映射为 Mono/RGB/RGBA |
| 保存 | Raw（v2 头 / 纯数据） | `saveImageToFile()`；`ImageSaveOpe::rawAddHead` 控制是否写 40 字节 v2 头 |
| 保存 | BMP / PNG / JPEG | `saveImageToFile()`；仅 `info.bit == 8` |

说明：

- `getTypeByPath()` 识别 `.raw`、`.bmp`、`.tif/.tiff`、`.png`、`.jpg/.jpeg`。
- TIFF 后缀可以被识别，但当前图像解码基于 stb_image，TIFF 解码不在支持范围内。
- **`.raw` 文件头不再是 `ImageShowInfo` 的内存镜像**：v2 头是显式的 `magic + version + headerSize + 固定宽度字段`（40 字节，含 `uint64` length），定义见 `Parse/RawImageFormat.h`；v1 旧文件仍可读，但新写出的都是 v2。外部工具若要读写 `.raw`，请按 v2 头解析，不要 `memcpy(sizeof(ImageShowInfo))`。
- `FileFunc` 与 `CyMediaImageParse` 的 RAW 读写都走同一套头；`FileFunc::saveImageToFile` 现在会正确按 `addRawHeader` 写头/不写头。
- 保存路径只支持 8 位数据；非 8 位返回 `ParseResult::UNSUPPORTED`。

#### 视频

| 容器/后缀 | 解析器 | 说明 |
| --- | --- | --- |
| `.raw` / `.rawv` | `VideoParseRaw` | 自定义 `RawFileHeader`：version、bit、color、width、height、rate、frameLength；固定帧长 |
| `.avi` | `VideoParseFfmpeg` | FFmpeg 解码，输出 RGB888，8 位 |
| `.mp4` | `VideoParseFfmpeg` | FFmpeg 解码，输出 RGB888，8 位 |

- `VideoParser::open()` 通过 `getvideoTypeByPath()` 选择解析器；后缀不在上述范围时返回 `UNSUPPORTED`。
- Raw 视频 `format=false` 读取文件头；`format=true` 使用调用方提供的 `VideoParseInfo`（宽高、位深、格式、帧长、帧率、偏移）。
- `getFrame()` 的帧索引从 `1` 开始，范围 `1 ~ getFrameCount()`。
- `.mkv`、`.mov`、`.wmv` 等容器后缀不进入当前 `VideoSuffix` 路由，即使 FFmpeg 本身可以解码。

------

### 3.4 公共定义 (`common/`)

公共类型按职责分为独立头文件：

| 头文件 | 内容 |
| --- | --- |
| `common/ImageTypes.h` | `ePixType`、`ePixelValueType`、`ImageShowInfo`、`ImageColorOpe`、色彩参数与像素结构；`ImageShowInfo` 为自然对齐（无 `#pragma pack`），`length` 是 `uint64_t`、`bit` 是 `uint8_t`，并提供 `bitRange()/bitMax()` |
| `common/ParseTypes.h` | `ImageSuffix`、`VideoSuffix`、`ParseResult`、`VideoParseInfo`、`FrameCallback` |
| `common/Log.h` | `LogLevel`、`LogCallback` |
| `common/Language.h` | `eLanguage` |
| `common/Version.h` | `VERSION` |
| `common/Export.h` | `CYMEDIA_LIB` 导入/导出宏 |
| `common/CyMediaBaseDef.h` | 聚合头，一次引入上述定义 |
| `View/DisplayTypes.h` | 显示层轻量类型（`ItemType`、`AnnotationId`、`StretchRange`、`ImageFrameCallback`） |
| `Parse/RawImageFormat.h` | `.raw` v2 文件头（`HeaderV2`）与 v1 兼容解析（`HeaderV1`） |

`Calculate`、`Parse`、`View` 分别引用所需的最小头文件；需要完整公共定义时使用
`CyMediaBaseDef.h`。

------

### 3.5 自定义控件 (`CyMedia::Widgets::CustomWidget`)

> CyMediaWidgets 的公共控件统一放在 `CyMedia::Widgets`；自定义控件在
> `CyMedia::Widgets::CustomWidget`，窗口装饰在
> `CyMedia::Widgets::WindowChrome`。

提供几个辅助 UI 控件：

- **`CyRangeSlider`**：双滑块范围选择器，用于灰度拉伸起始/结束值调节。
- **`CyCheckButton`**：开关按钮（类似 iOS 切换开关）。
- **`SaveFileDoneDialog`**：保存成功提示对话框（可自动隐藏）。
- **`waitWidget`**：等待动画对话框（配合 QMovie）。

------

## 4. 使用示例

### 4.1 创建显示窗口并更新图像

cpp

```
#include "View/Display.h"

// 1. 创建显示控件
CyMedia::CyMediaDis* display = new CyMedia::CyMediaDis(parent);

// 2. 设置图像信息（例如 1920x1080 8-bit Mono）
CyMedia::ImageShowInfo info(1920, 1080, 8, CyMedia::MONO);

// 3. 准备图像数据（假设 data 是 uint8_t*，长度为 info.length）
uint8_t* data = ...;

// 4. 上传图像（可在主线程或子线程调用）
display->upImageData(info, data, false);

// 5. 开启灰度拉伸控件
display->setGrayStretchVisible(true);
```



### 4.2 绘制矩形标注

cpp

```
// 切换到矩形绘制模式
display->setDrawMode(CyDisDrawItem::ItemType::Rectangle);

// 用户绘制完成后，标注项由内部 ItemManager 管理。
// 需要监听增删/选中/几何变化时，用会话装配方式拿到 ItemManager
// （见 CyMediaDisTest 的 CySessionWindow），直接连接它的信号：
//   itemAdded / itemRemoved / itemSelectionChanged / itemGeometryChanged

// 清空所有图形
display->clearItem();

// 标注线条宽度（屏幕像素，缩放图像时不变）；绘制过程中的预览为虚线
display->setItemLineWidth(2.0);
```



### 4.3 计算直方图

cpp

```
#include "Calculate/Calculate.h"

std::vector<double> histogram;
double maxVal, minVal, ave;
CyMediaCalc::computeGrayHistogram(data, info,
                                   histogram, &maxVal, &minVal, &ave);

// 自动计算拉伸参数
int32_t start, end;
CyMediaCalc::computeGrayStretchPara(histogram, start, end);
display->setStretchPara(start, end);
```

### 4.4 零拷贝提交（大帧/相机回调）

```cpp
#include "View/Pipeline/ImagePipeline.h"

// 外部缓冲的生命周期交给 shared_ptr 托管（相机 SDK 可用自定义 deleter）
auto buf = std::make_shared<std::vector<uint8_t>>(len);
auto fb = std::make_shared<CyMedia::FrameBuffer>();
fb->data = buf->data();
fb->length = static_cast<uint64_t>(buf->size());
fb->owner = buf;                    // 保证管线使用期间数据有效

// pipeline 是 CyMedia::ImagePipeline*；不再整帧 memcpy，槽位直接持有 shared_ptr
pipeline->submit(info, fb, /*force=*/true);

// 注意：同一块缓冲在 onFrame() 返回前不要复用；用完由 shared_ptr 自动释放。
```

### 4.5 Raw 文件读写（v2 头）

```cpp
#include "Parse/ImageParse.h"

CyMedia::ImageColorOpe colorOpe;
CyMedia::ImageSaveOpe saveOpe;      // rawAddHead = true（默认）写 40 字节 v2 头
CyMedia::CyMediaImageParse::saveImageToFile(path, info, data, colorOpe, saveOpe);

CyMedia::ImageShowInfo loaded;
std::vector<uint8_t> bytes;
auto ret = CyMedia::CyMediaImageParse::openImage(
    path, CyMedia::ImageSuffix::RAW, loaded, bytes);
// ret == ParseResult::OK；v1 旧文件也能读，loaded 里 length 已填好
```

### 4.6 外源模式（自管帧循环）

```cpp
// 完全绕开内部队列/工作线程：调用线程直接上传纹理
display->setExternalSource(true);
// 每个采集线程固定使用同一个调用线程
if (display->isRendererReady()) {
    display->upImageData(info, data, true);   // 返回后 data 可释放（纹理已上传）
}
// 停止推流后，在创建上传上下文的那个线程里释放
display->releaseUploadContext();
display->setExternalSource(false);
```



------

## 5. 注意事项与最佳实践

1. **OpenGL 共享上下文**
   若在子线程中调用 `upImageData`，必须在初始化 QApplication 前设置：

   cpp

   ```
   QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
   ```



   并在渲染线程中使用 `CyMediaDisViewBckDraw::createSharedContext()` 创建共享上下文。

2. **图像数据生命周期**
   `upImageData` 默认走拷贝入队，调用返回后外部数据即可释放；零拷贝 `submit(FrameBuffer)` 则需要 `FrameBuffer::owner` 保证数据在 `onFrame()` 返回前有效，且同一块缓冲不得提前复用。外源模式下 `upImageData` 在调用线程同步上传，返回后即可释放。

3. **图形绘制**

   - 绘图模式开启后，鼠标操作将用于绘制图形，而不是平移视图（平移需按住 Ctrl 或中键）。
   - 多边形绘制支持连续点击，右键或双击完成绘制。

4. **色彩映射**
   颜色映射文件默认从 `./ColorMaps/` 目录加载（格式为 256×3 字节的 RGB 表）。可通过 `setColorMap` 切换。

5. **性能调优**

   - 对于高分辨率图像，建议启用 OpenGL（默认开启）。
   - 若图像更新频繁，可设置 `setImageStackNum(3~10)` 降低排队延迟；要求"外部线程直接上传、不经过内部管线"时用 `setExternalSource(true)`。

6. **日志回调**
   可通过 `setLogCallback` 注册日志回调，便于调试。

7. **2.0 接口变化速查**
   - 收口：`CyMediaDis::items()` / `getItem()`（改为只读访问器 `itemManager()` / `itemAt(QUuid)` + `ItemManager` 信号）、门面 `itemDrawed/itemRemoved/itemSelected`、`CyMediaDisSession::itemById`、`IItemProvider::itemById`、`setDirectUpImage/isDirectMode`、`ImagePipeline::setDirect/direct`、`ImagePipeline::imageInfoRef()` 均已删除。
   - 改名：`setCacheIamge` → `setFrameCache`、`isCacheIamgeEnablee` → `isFrameCacheEnabled`。
   - 新增：`ItemManager::itemGeometryChanged(QUuid)`（拖动/缩放结束一次，tracking 模式 ~60Hz 合并）、`ImagePipeline::FrameBuffer` 与零拷贝 `submit`、`CyMediaDisSession::upImageFrame(info, shared_ptr<const FrameBuffer>, force)`、`View/DisplayTypes.h` 里的 `AnnotationId`、`.raw` v2 版本化头（兼容 v1）、`ImageShowInfo::bitRange()/bitMax()`。
   - 行为：Bayer 双线性 / YUV / AHD 都改为行内核（输出逐字节不变）；ROI 统计走 `RoiSpan` 扫描线；线段 ROI 竖直/水平出坐标剖面、斜线出灰度直方图（轴向判定带吸附容差）；渲染层纹理比较改为逐字段 `operator==`。

------

## 6. 编译与依赖

- **Qt**: 5.14.2（需包含 Core、Gui、Widgets、OpenGL 模块）。
- **OpenGL**: 3.3 Core Profile。
- **编译器**: MSVC 2022（v143）；CMake 构建当前仅支持 Windows。
- **第三方**: FFmpeg（`CyMedia/3rdparty/ffmpeg`）、stb_image（均在仓库内）。
  `3rdparty/qcustomplot` 已从仓库彻底删除（编译单元、头文件、include 目录、VS 工程条目、源码目录都不在了），面板统一用自绘 `CyHistogramView`。
- **导出宏**：2.0 全部是静态库，`CyMediaCommon` 会向所有使用方传递 `CYMEDIA_STATIC`，此时 `CYMEDIA_LIB` 为空；不需要（也不要）定义 `CYMEDIA_EXPORT`。

### 6.1 Visual Studio

打开根目录 `CyMedia.sln`，选择 `Debug|x64` / `Release|x64`（`Win32` 需要对应 Qt 32 位安装）。解决方案包含四个静态库工程：

```text
CyMediaCalc.vcxproj     -> OutFile\<Platform>\<Config>\CyMediaCalc.lib
CyMediaImage.vcxproj    -> OutFile\<Platform>\<Config>\CyMediaImage.lib
CyMediaVideo.vcxproj    -> OutFile\<Platform>\<Config>\CyMediaVideo.lib
CyMediaView.vcxproj     -> OutFile\<Platform>\<Config>\CyMediaView.lib
CyMediaDisTest.vcxproj  -> OutFile\CyMediaDisTest\<Platform>\<Config>\CyMediaDisTest.exe
```

依赖顺序由工程引用保证：`Image -> Calc`、`View -> Calc`、`Demo -> 四个模块`。
VS 工程由 Qt VS Tools（`QtMsBuild`）驱动，需要本机安装 Qt VS Tools 并配置 Qt 5.14.2。
不再生成 `CyMedia.dll`；`CyMediaView` 的 Qt 资源（GLSL/图标/翻译）通过 `CyMedia::ensureResources()` 在静态链接下注册。

### 6.2 CMake

在仓库根目录执行：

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
| `CYMEDIA_BUILD_IMAGE` | `ON` | 构建 `CyMediaImage`（BMP/JPG/RAW）；不需要文件解析时关掉 |
| `CYMEDIA_BUILD_VIDEO` | `ON` | 构建 `CyMediaVideo`；只有它需要 FFmpeg，`OFF` 时完全不检查 FFmpeg |
| `CYMEDIA_BUILD_DEMO` | 顶层工程 `ON`，被 `add_subdirectory` 时 `OFF` | 构建 `CyMediaDisTest`；需要 Image + Video |
| `CYMEDIA_DEPLOY_QT` | `OFF` | Demo 构建后执行 `windeployqt` |
| `CMAKE_PREFIX_PATH` | — | Qt 安装目录 |

只构建库：追加 `-DCYMEDIA_BUILD_DEMO=OFF`。

CMake 目标（全部是 `STATIC`，`CyMediaCommon` 是 header-only `INTERFACE`）：

- `CyMediaCommon`：公共头、`CYMEDIA_STATIC`、include 根、`/utf-8`；
- `CyMediaCalc`：`Calc/*`，纯 C++，不依赖 Qt/FFmpeg；
- `CyMediaImage`：`Image/Parse/*`（BMP/JPG/RAW），依赖 `CyMediaCalc` 与 Qt Core；
- `CyMediaVideo`：`Video/Parse/*`，依赖 FFmpeg 与 Qt Core；
- `CyMediaSupport`：`View/common/*` + `CyMedia.qrc` + `Support/I18n/*`（日志 / 唯一主库翻译清单与资源 / Qt 资源），依赖 Qt Core；
- `CyMediaAnnotation`：`View/Annotation/*`，依赖 `CyMediaSupport` 与 Qt Widgets；
- `CyMediaWidgets`：`View/Widgets/*`，依赖 `CyMediaCalc` / `CyMediaSupport` 与 Qt Widgets；
- `CyMediaView`：`View/Render/*` + `View/Dialogs/*` + `View/DisplayTypes.h`，依赖 `CyMediaCalc` 与 Qt/OpenGL；
- `CyMediaAll`：把已启用模块串起来的便利 `INTERFACE` 目标（不是独立产物）；
- `CyMediaDisTest`：Demo，显式链接全部模块。

主库翻译由 `CyMediaSupport` 统一维护，源码中的所有 `tr()` 由一次全量 `lupdate` 提取到
`CyMedia/Support/I18n`，不要按模块单独维护翻译文件。手动更新可运行
`CyMedia/Support/I18n/update-translations.ps1`，CMake 下也可构建显式目标
`update_translations`；Demo 自己的 `App_*.ts` 仍归 `CyMediaDisTest` 独立维护。

#### 6.2.1 源码集成（推荐）

作为子目录引入，和宿主用同一套编译器/Qt 一起编译，不涉及 DLL 边界：

```cmake
set(CYMEDIA_BUILD_IMAGE ON CACHE BOOL "" FORCE)     # 需要 BMP/JPG/RAW 就开
set(CYMEDIA_BUILD_VIDEO OFF CACHE BOOL "" FORCE)    # 不要视频/FFmpeg
set(CYMEDIA_BUILD_DEMO OFF CACHE BOOL "" FORCE)     # 不构建 demo
add_subdirectory(path/to/CyMedia CyMedia)

add_executable(MyApp main.cpp)
# 只要渲染窗口 + 计算：Image/Video 都可以不链
target_link_libraries(MyApp PRIVATE CyMediaView CyMediaCalc Qt5::Widgets)
```

要点：

- 公共头是 UTF-8，`/utf-8` 作为 `INTERFACE` 选项从 `CyMediaCommon` 传给所有使用方。
- 静态链接时 Qt 资源（GLSL/图标/翻译）由 `CyMediaDis` / `CyMediaDisSession` 构造时的 `CyMedia::ensureResources()` 注册，消费者不用手写 `Q_INIT_RESOURCE`。
- `CYMEDIA_BUILD_VIDEO=OFF` 时不需要 FFmpeg 目录；只链 `CyMediaView + CyMediaCalc` 即可跑显示/标注/测量/直方图。
- 静态库与宿主必须使用同一 CRT（默认 `/MD`）和同一 Qt 版本。

安装/静态 SDK：`cmake --install` 安装四个 `.lib`（`CyMediaCalc/Image/Video/View`）+ 公共头（`common/*`、`Calculate/*`、`Parse/*`、View 公共头）；不再有 DLL。手工链接安装包时需给使用方定义 `CYMEDIA_STATIC`。

详细命令、安装规则和 CMake 选项见 [`CyMedia/README.md`](CyMedia/README.md#4-构建)。

### 6.3 发布包

```bat
GenRelease.bat          :: 增量生成
GenRelease.bat clean    :: 清空输出目录后生成
```

输出到 `OutFile/CyMedia_Release/`：

```text
include/            公共头（common / Calculate / Parse / View 全树）
Lib/<arch>/<cfg>/   四个静态库 + PDB + ffmpeg/*.lib 导入库
Bin/                FFmpeg DLL + colorMap（没有 CyMedia.dll）
Demo/               CyMediaDisTest 源码 + CMake（用包内静态库构建）
```

`Demo/` 里的 `CMakeLists.txt` 会按 `CYMEDIA_PACKAGE_ROOT` 找 include 和四个 `.lib`，可直接在包内构建。详见
[`CyMedia/README.md`](CyMedia/README.md#7-发布包)。

------

## 7. 设计约定

1. **模块方向**：`View(Render/Annotation)` 依赖 `common` + `Calculate`，不依赖 `Parse`/FFmpeg；`Widgets` 只依赖 Render；`Parse`（MediaIO）依赖 `common` + `Calculate` + FFmpeg；门面/会话/管线是可选装配层。
2. **公共类型**：图像类型、解析类型、日志、语言、版本、导出宏分别位于 `common/` 下；标注句柄 `AnnotationId` 在 `View/DisplayTypes.h`；`.raw` 文件头在 `Parse/RawImageFormat.h`。`CyMediaBaseDef.h` 是聚合入口。
3. **服务端**：`ImagePipeline` 负责帧队列、线程、统计和像素采样（可选）；支持 `FrameBuffer` 零拷贝提交；`ImageProcessor` 负责 CPU 格式转换（Bayer/YUV/AHD/MJPG/打包格式）。
4. **渲染层**：`Render` 负责视图、缩略图、场景与 OpenGL 纹理/着色器，可在任意线程直接 `upBackGround()` 上传。
5. **标注层**：`Annotation` 负责图形项、选中状态和绘制工具；外部只通过 UUID API 与 `ItemManager` 信号交互，不再拿到 `BaseItem*`。
6. **界面层**：`Ui`、`Widgets`、`Dialogs` 提供面板与对话框；面板数据由 `setRoiSnapshot` 值快照驱动。
7. **构建**：VS 工程是等价的单工程全源编译；CMake 拆成 Render/Widgets/MediaIO 三个对象库 + 兼容 `CyMedia` DLL。发布脚本生成头文件、库、DLL、ColorMap 和 Demo 源码包。

------
