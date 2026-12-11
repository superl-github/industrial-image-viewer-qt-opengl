# CyMedia / View 模块

> 本文描述 `CyMedia/View/View` 的最终结构、依赖规则和使用方式。

---

## 1. 模块定位

`View` 提供基于 Qt Widgets / QGraphicsView / OpenGL 的图像显示与交互能力。对外有两个入口：

```cpp
CyMedia::CyMediaDis         // QFrame：场景 + 视图 + 工具栏 + 标注 + 布局，开箱即用
CyMedia::CyMediaDisSession  // QObject：帧服务 + 拉伸状态 + 面板喂养，不含任何控件
```

`CyMediaDis` 的私有实现直接继承 `CyMediaDisSession`，帧服务只有一份实现；
需要自建布局时用 `Session` + `CyMediaDisView`（+ 可选面板/标注）自己装配。

能力范围：

| 能力 | 说明 |
| --- | --- |
| 图像渲染 | OpenGL 3.3 纹理上传与着色器；Mono / Bayer / RGB / RGBA / BGR / YUV / MJPG |
| 位深 | 8 / 10 / 12 / 16 / 32 位，整型与 float/double 像素 |
| 图像增强 | ColorMap、灰度拉伸（Gray/HSV/Lab）、Bayer 去马赛克、YUV→RGB |
| 视图交互 | 缩放、平移、旋转、水平/垂直翻转、自适应、1:1 |
| 缩略图 | 右下角浮窗，显示全景与当前视口，可拖拽定位 |
| 标注 | 点、矩形、线、椭圆、多边形；选中、编辑、清除、ROI 统计 |
| 辅助面板 | 灰度拉伸、灰度测试/直方图、录像计时器 |
| 多线程 | 有界帧队列 + 独立处理线程，可从采集线程推帧 |

---

## 2. 目录与职责

```text
View/View/
├── Display.h / Display.cpp         门面：QFrame + 场景/视图/工具栏/标注装配
├── DisplayTypes.h                  显示模块的轻量公共类型
│
├── Session/
│   └── CyMediaDisSession.h/.cpp    无 UI 的显示会话：帧服务、拉伸状态、面板喂养
│
├── Pipeline/                       图像处理服务端
│   ├── ImagePipeline.h/.cpp        帧校验、缓存、线程、统计、像素采样
│   └── ImageProcessor.h/.cpp       Bayer/YUV/MJPG/打包格式的 CPU 转换
│
├── Render/                         视图与 OpenGL（对外可独立使用）
│   ├── CyMediaDisView              QGraphicsView 视图、缩放/平移/缩略图协调
│   ├── CyMediaDisViewBckDraw       OpenGL 纹理、着色器、FBO、FPS
│   ├── CyMediaDisViewThumbnail     缩略图浮窗
│   └── CyDMediaDisScen             QGraphicsScene，鼠标/拖放信号
│
├── Annotation/                     图形标注
│   ├── BaseItem / Item_*           图形项
│   ├── ItemManager                 图形项集合与选中状态
│   ├── IItemProvider               标注状态的只读查询接口（切断面板对门面的反向依赖）
│   └── DrawItemTool                鼠标绘制工具
│
├── Widgets/                        UI 面板（均为可选、可独立复用）
│   ├── CyMediaDisGrayStretch       灰度拉伸
│   ├── CyMediaDisGrayTest          灰度/直方图
│   ├── CyMediaRecTimeW             录像计时
│   └── CyHistogramView / cycustomwidget  自绘直方图控件与自定义控件
│
├── Ui/                             界面外壳
│   ├── DisplayToolBar              顶部缩放/翻转工具栏
│   └── ImageShowWindow             imgShow() 的单图预览窗口
│
└── Dialogs/
    ├── CyMediaDisRawInfoDialog     RAW/裸视频参数
    └── LicenseW                    许可证信息
```

---

## 3. 依赖规则

```text
Display（门面）
   ├── Session                      帧服务 + 拉伸状态 + 面板喂养（无 UI）
   │      ├── Pipeline               QtCore + 纯数据
   │      │      └── ImageProcessor  图像类型 + Calculate
   │      └── Widgets（面板，可选）
   ├── Ui / Dialogs                  QtWidgets
   ├── Render                        QtWidgets + OpenGL
   └── Annotation                    QtWidgets / QGraphics

Widgets/GrayTest ──> Annotation/IItemProvider   （不引用 Display）
Session         ──> Render/CyMediaDisView       （只依赖一个渲染目标）
```

约定：

1. `Pipeline` 只依赖 `ImageShowInfo`、`ImageColorOpe` 等值类型，不包含 QWidget / QGraphics / QOpenGLWidget。
2. `Session` 同时实现 `ImagePipeline::Sink` 与 `CyDisDrawItem::IItemProvider`，是连接管线、渲染目标与面板的唯一位置。
3. `Display.cpp` 只做 UI 装配：创建场景/视图/工具栏/标注，并转发公开 API；帧相关逻辑一律委托 `Session`。
4. `Display.h` 只包含显示 API 需要的类型；标注实现、RAW 对话框、工具栏由各自的头文件提供。
5. `Calculate`、`Parse`、`common` 不反向依赖 `View`。
6. `Widgets/` 下的面板不反向引用 `CyMediaDis`：需要标注信息的通过 `IItemProvider` 获取，
   完全不用标注时按"无 ROI / 整幅图像"工作。

### 公共头文件

| 头文件 | 内容 |
| --- | --- |
| `common/ImageTypes.h` | 像素格式、`ImageShowInfo`、色彩处理参数 |
| `common/ParseTypes.h` | 文件后缀、解析结果、视频信息/回调 |
| `common/Log.h` | `LogLevel`、`LogCallback` |
| `common/Language.h` | `eLanguage` |
| `common/Version.h` | 版本号 |
| `common/Export.h` | `CYMEDIA_LIB` 导入/导出宏 |
| `common/CyMediaBaseDef.h` | 上述定义的聚合头 |

`View` 内部只引用所需的最小头文件；`Display.h` 不引入 QGraphicsItem、QMenu、QDialog。

---

## 4. 数据流

```text
采集线程 / UI 线程
      │  CyMediaDis::upImageData(info, data)
      ▼
┌──────────────────────── ImagePipeline ────────────────────────┐
│ 1. 校验尺寸、位深、长度、上限                                  │
│ 2. 队列模式：取空闲 slot → 拷贝（零拷贝提交则持 shared_ptr）→ ready → 唤醒工作线程 │
│ 3. 工作线程等待渲染端 OpenGL ready                             │
│ 4. 保存原始帧副本（像素采样、参数变化后的重处理）              │
│ 5. ImageProcessor：Bayer/YUV/MJPG/MonoPacked → 统一格式        │
│ 6. 更新 dataFps / dataSlow                                     │
│ 7. Sink::onFrame(PipelineFrame)                                │
└────────────────────────────────────────────────────────────────┘
                              │
                              ▼
                 Display::privateData::onFrame()
                   ├─ 尺寸/位深/格式变化 → ImageInfoChange（排队到 UI）
                   │    └─ 首帧/尺寸变化：**先**套用“适应窗口/1:1”，再更新场景矩形
                   ├─ 像素颜色采样 → upPosPix
                   ├─ 灰度拉伸/直方图面板计算
                   ├─ OpenGL 纹理上传（共享上下文）
                   └─ ImageDataDone（排队到 UI）→ 缩略图/刷新
```

> 视图缩放的时机：`ImageInfoChange` 先于纹理上传时排队的 `viewport()->update()`
> 投递到 UI 线程，所以首帧/切换分辨率时第一笔绘制就已经是目标比例；
> 早期版本把缩放放在 `ImageDataDone` 里，会先按旧比例画一帧再跳变。
> 参见 `CyMediaDisView::applyViewMode()`。

---

## 5. 线程模型

| 场景 | 行为 |
| --- | --- |
| 普通推流 | `upImageData()` 校验并入队后返回；处理在 `ImagePipeline` 工作线程 |
| 低帧率（< 2.1 FPS） | `dataSlow = true`，逐帧保存原始副本，面板与采样按低帧率策略更新 |
| 参数重处理 | 拉伸/去马赛克/YUV 参数变化时调用 `requestReprocess()`，使用原始帧副本 |
| 清空 | `clearImage()` 停止线程、清队列、清原始帧；短窗口内拒绝新帧 |

启动前必须设置：

```cpp
QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
```

### Sink 约定

`ImagePipeline::Sink::onFrame()` 在处理线程执行：

- `PipelineFrame::data` 只在回调期间有效，不保存指针。
- 跨线程 UI 更新通过信号排队（`ImageInfoChange`、`ImageDataDone`）。
- 灰度面板接口只做计算并发信号，绘制发生在 UI 线程。

---

## 5.1 外部帧源（v1.4.1）

当调用方自己构建图像管线（例如 SapViewer 的多相机/多消费者场景）时，使用
`setExternalSource(true)` 旁路 `CyMediaDis` 内部的 `ImagePipeline`：

```cpp
display->setExternalSource(true);          // 必须在推流前
if (!display->isRendererReady()) { /* 等 showEvent 完成 GL 初始化 */ }
display->upImageData(info, data, false);   // 任意单一线程；同步上传
// 线程退出前：
display->releaseUploadContext();           // 必须由上传线程调用
```

约定：

- 不启动内部队列/工作线程，不做 `ImageProcessor` 转换，不缓存原始帧；
- `upImageData()` 返回即表示纹理上传完成，`data` 可释放；
- 同一 Display 的 `upImageData()` 必须始终由同一个线程调用；该线程负责
  `releaseUploadContext()`；
- 需要直方图/拉伸面板时，面板的 `needUpImage` 通过外部重新推最近一帧来响应；
- `setInteractionEnabled(false)` 用于多窗口并排时禁用缩放/平移/滚轮（双击仍可用）。

---

## 5.2 脱离门面装配（`CyMediaDisSession`）

如果不需要 `CyMediaDis` 自带的工具栏/布局，或者要自己决定控件层级，直接用会话：

```cpp
#include "View/Render/CyMediaDisView.h"
#include "View/Render/CyDMediaDisScen.h"
#include "View/Annotation/ItemManager.h"
#include "View/Annotation/DrawItemTool.h"
#include "View/Session/CyMediaDisSession.h"

// 1) 渲染 + 标注
auto* scene = new CyDMediaDisScen(0, 0, 1000, 1000);
auto* view  = new CyMediaDisView();
view->setCyScene(scene);
auto* items = new CyDisDrawItem::ItemManager(scene);
auto* tool  = new CyDisDrawItem::DrawItemTool(items, view);

// 2) 帧服务
auto* session = new CyMedia::CyMediaDisSession(this);
session->attachView(view);
// 可选：把自己的标注管理器接成 ROI 查询（不接则按整幅图像统计）
session->setItemProvider(myProvider);   // 实现 CyDisDrawItem::IItemProvider

// 3) 可选面板：自己创建、自己放进布局
auto* hist = new CyMediaDisGrayTest(this);
layout->addWidget(hist);
session->setGrayTestPanel(hist);

// 4) 推帧（任意线程，语义与 CyMediaDis 一致）
session->upImageData(info, data);
```

要点：

- `attachView()` 必须在推帧前调用；GL 未就绪时首帧会被丢弃，与门面行为一致。
- 会话只驱动传入的 `QWidget`/`CyMediaDisView`，**不创建任何控件、不做布局**。
- 面板不接入时，`GrayTest` 按"无 ROI / 整幅图像"统计。
- 需要 ROI 形状切换联动标注时，重写受保护钩子 `onGrayTestDrawModeChange()`。
- 销毁前调用 `stop()`（`CyMediaDis` 的析构已经这么做），确保工作线程不再访问渲染目标。

> 可运行的完整示例见 `CyMediaDisTest/CySessionWindow.cpp`（菜单
> `Tool → 外部管线（Session）`）。它把上面的步骤连同 ROI 联动做了一遍，
> 同时演示 5.1 的外部帧源模式：应用侧自建 20 帧环形缓冲和相机/显示/录制线程，
> `CyMediaDisSession` 只做同步上传与面板喂养。

---

## 6. 公开 API

头文件：

```cpp
#include "View/Display.h"                 // 门面
#include "View/Session/CyMediaDisSession.h" // 可选：自行装配
```

### 6.1 创建与推帧

```cpp
QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
QApplication app(argc, argv);

auto* display = new CyMedia::CyMediaDis(parent);
layout->addWidget(display);

CyMedia::ImageShowInfo info(width, height, bit, CyMedia::MONO);
display->upImageData(info, data);          // data 返回后可释放
```

低延迟：把 `setImageStackNum(1~3)` 与零拷贝 `ImagePipeline::submit(info, FrameBuffer)` 组合使用；
需要完全自管帧循环时用外源模式（见 5.1）。

### 6.2 图像增强

```cpp
display->setColorMap("jet");
display->setStretchType(CyMedia::stretch_HSV);
display->setStretchPara(20, 235);
display->setDemosaic(CyMedia::DEMOSAIC_MALVA);
display->setYUVMethod(CyMedia::BT601);
```

### 6.3 视图

```cpp
display->zoomIn();
display->zoomOut();
display->zoomAuto();
display->zoomRaw(true);
display->setThumbnailAutoEnable(true);
display->setToolBarVisible(true);
```

`zoomAuto()` 会进入“跟窗适应”模式：之后窗口/控件尺寸每变化一次都会重新适应窗口，
直到 `zoomIn()/zoomOut()/zoomRaw()` 显式改变缩放。分辨率变化时套用的 1:1 视图
（`applyViewMode(false)`）同样会退出该模式。自行装配 `CyMediaDisView` 时，可用
`setFitFollowing()` / `isFitFollowing()` 关闭或查询该模式；关闭不改变当前缩放。

跟窗适应只在 `resizeEvent` 中多算一次缩放（本机 4K 图像 + 1600×1000 视口，
Release 约 17 µs/次），不增加逐帧开销；同时因为图像始终完整落在视口内，
缩略图浮窗在缩放窗口时不会反复显示/置顶，窗口缩小的场景反而更快。

### 6.4 标注

```cpp
display->setDrawMode(CyDisDrawItem::Rectangle);
CyDisDrawItem::AnnotationId id = display->addItem(CyDisDrawItem::Rectangle);
display->setItemSelected(id);
display->removeItem(id);
display->clearItem();

// 线条宽度（屏幕像素，缩放图像时不变）：已存在的项立即生效，之后新建的项也沿用它
display->setItemLineWidth(2.0);
```

绘制过程中（预览态）所有图形都以**虚线**显示，松开鼠标定稿后恢复实线；
多边形预览沿用黄色虚线并显示顶点标记。

门面不再重发 `itemDrawed/itemRemoved/itemSelected`，也不再暴露 `items()/getItem()`。
需要监听标注事件时用会话装配方式直接连 `ItemManager` 的
`itemAdded/itemRemoved/itemSelectionChanged/itemGeometryChanged`
（见 `CyMediaDisTest/CySessionWindow.cpp`）。

### 6.5 辅助面板（可选）

两个面板与录像指示器**默认不创建**：只 `new CyMediaDis` 不会产生任何隐藏窗口。

```cpp
// 用内置面板（首次调用时创建）
display->setGrayStretchVisible(true);
display->setGrayTestVisible(true);

// 只是拿指针自行摆放（同样按需创建）
QWidget* stretch = display->stretchWidget();
QWidget* hist    = display->grayTestWidget();
```

想要把面板嵌进自己的布局，或换成自己的实例，用注入接口（面板由调用方持有）：

```cpp
#include "View/Widgets/GrayStretch.h"
#include "View/Widgets/GrayMeasurement.h"

auto* stretch = new CyMediaDisGrayStretch(this);   // parent 是自己的容器
layout->addWidget(stretch);                        // 常规子控件，不是浮动窗口
display->setStretchPanel(stretch);                 // 之后由 display 喂直方图并同步拉伸状态

auto* hist = new CyMediaDisGrayTest(this);
layout->addWidget(hist);
display->setGrayTestPanel(hist);
```

语义：

- 注入实例的生命周期由调用方负责；`display` 只负责喂帧、同步状态，并监听其显示/隐藏
  （面板隐藏时管线跳过面板直方图计算）；
- `setStretchPanel(nullptr)` / `setGrayTestPanel(nullptr)` 解除关联；
- 不用标注层时，`CyMediaDisGrayTest` 也可完全独立使用：`new` 出来后直接
  `upImage(info, data, colorOpe)`，未设置 `setItemProvider()` 时按"整幅图像"统计。

工具栏同理：`setToolBarVisible(false)` 隐藏，或用 `toolBar()` 拿到指针移进自己的布局。

### 6.6 RAW 参数对话框

```cpp
#include "View/Dialogs/CyMediaDisRawInfoDialog.h"

CyMedia::CyMediaDis_GetRawInfoDialog dlg(parent);
dlg.setSpecialPixeVisible(true);
if (dlg.exec() == QDialog::Accepted) {
    auto w = dlg.imageWidth();
    auto h = dlg.imageHeight();
    auto bit = dlg.imagenBit();
    auto fmt = dlg.imagePixelType();
}
```

### 6.7 日志与语言

```cpp
display->setLogCallback([](CyMedia::LogLevel lv, const std::string& msg, void*) {
    // 自定义输出
}, nullptr);
display->setLogLevel(CyMedia::INFO);
display->setLanguage(CyMedia::CHINESE);
```

日志统一走 `CyMediaLog` 单例（`common/Log.h` + `common/CyMediaLog.h`）：

- 级别：`TRACE < DEBUG < INFO < WAR < ERR < CRITICAL < OFF`，低于当前阈值的消息直接丢弃。
- 回调：`setLogCallback(cb, pUser)`；未注册回调时日志不会输出。
- 输出：`log_printf(level, fmt, ...)`，或 `log_printf_Info(fmt, ...)` 等按级别封装的快捷函数。
- 线程：`[ImagePipeline]` 等日志可能来自处理线程，回调内不要直接操作 UI。
- 标签：`[Display]`、`[ImagePipeline]`、`[ImageProcessor]`、`[Render]`、`[Shader]`、`[ColorMap]`、
  `[View]`、`[Thumbnail]`、`[Annotation]`、`[GrayStretch]`、`[GrayTest]`、`[License]`、
  `[RawInfo]`、`[ImageShowWindow]`、`[Scene]`、`[QCP]`。

`TRACE/DEBUG` 用于生命周期与逐帧诊断，`INFO` 记录模式/尺寸/速率等状态切换，
`WAR` 用于可恢复异常（丢帧、超限回退、无效参数），`ERR` 用于操作失败。

---

## 7. 扩展约定

**渲染器**：`CyMediaDisViewBckDraw` 分为纹理/着色器/绘制三个职责，扩展着色器变体时在
`ShaderVariant` 与 `determineShaderVariant()` 中登记。

**图像格式**：像素格式在 `common/ImageTypes.h` 的 `ePixType` 中定义；CPU 转换在
`ImageProcessor::process()` 中分支；GPU 转换在渲染器着色器中实现。

**标注类型**：在 `CyDisDrawItem::ItemType` 中增加枚举，在 `ItemFactory` 中注册创建函数，
并在 `Annotation/` 下实现对应 `BaseItem` 子类。

**面板**：面板类位于 `Widgets/`，只依赖公共图像类型；面板参数通过 `ImagePipeline::Options`
传入处理管线。

---

## 8. 构建

工程文件：`CyMedia/CyMedia.vcxproj`、`CyMedia/CyMedia.vcxproj.filters`。

CMake：仓库根 `CMakeLists.txt`、`CyMedia/CMakeLists.txt`、`CyMediaDisTest/CMakeLists.txt`。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
cmake --build build --config Release --parallel
```

两套构建共用同一份源文件列表，增删源文件时同步更新 VS 工程、filter 与 CMake。

冒烟测试（无头，覆盖面板按需创建/注入、`View + Session` 独立装配）：

```powershell
cmake -S . -B build -DCYMEDIA_BUILD_TESTS=ON `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
cmake --build build --config Debug --target cymedia_smoke
ctest --test-dir build -C Debug -R cymedia_smoke --output-on-failure
```

源码：`tests/smoke/smoke.cpp`。
