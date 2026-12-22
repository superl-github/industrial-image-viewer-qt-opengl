# CyMedia / View 模块（3.0）

> 3.0 起不再提供 `CyMediaDis` 门面、`CyMediaDisSession` 与 `ImagePipeline`。
> 库只提供三个可独立链接的组件，帧队列 / 线程 / 缓存 / 面板喂数据全部由应用层负责。

---

## 1. 组件

| target | 内容 | 依赖 |
| --- | --- | --- |
| `CyMediaView` | `CyMediaDisView`、内置场景、OpenGL 渲染、缩略图、图像适配、对话框 | Common、Calc、Support、Qt Core/Gui/Widgets/OpenGL |
| `CyMediaAnnotation` | `Annotation`（`Type` / `pathToSpans`）、`BaseItem`、图元、`Factory`、`Manager`、`Tool` | Common、Support、Qt Widgets |
| `CyMediaWidgets` | `CyMediaDisGrayStretch`、`CyMediaDisGrayTest`、直方图/步进器等内部控件 | Common、Calc、Support、Qt Widgets |
| `CyMediaSupport` | `CyMediaLog`、`CyMediaI18n`、`ResourceInit`、`CyMedia.qrc`、`Support/I18n`（主库统一翻译） | Common、Qt Core |

三个组件都只通过 `View/DisplayTypes.h` 共享值类型（`ItemType`、`AnnotationId`、`StretchRange`、`CyMediaRoiSnapshot`），彼此不互相 link。

```text
View        -> Common, Calc, Support
Annotation  -> Common, Support
Widgets     -> Common, Calc, Support
Demo        -> View + Annotation + Widgets
```

## 2. 目录

```text
View/
├── DisplayTypes.h              共享值类型 + CyMediaRoiSnapshot
├── Render/
│   ├── CyMediaDisView          唯一显示入口（内置场景 + 推帧 + 拉伸）
│   ├── CyMediaDisImagePresenter 内部：上传上下文/CPU 转换/尺寸/缩略图
│   ├── CyMediaDisViewBckDraw   OpenGL 渲染（内部）
│   ├── CyMediaDisViewThumbnail 缩略图浮窗（内部）
│   ├── ImageProcessor          CPU 格式转换（内部）
│   └── CyDMediaDisScen         内置场景（内部）
├── Annotation/                 Annotation / BaseItem / Manager / Tool（公开）
├── Widgets/                    两个面板 + 共享直方图分析（GrayStretch / GrayMeasurement / CyMediaHistogramAnalysis）
├── Dialogs/                    RAW 参数、录像提示、License
└── common/                     日志 / 翻译 / 资源注册的实现（无公开头）
```

## 3. 公开头

```cpp
#include "View/DisplayTypes.h"
#include "View/Render/CyMediaDisView.h"
#include "View/Annotation/Annotation.h"
#include "View/Annotation/BaseItem.h"
#include "View/Annotation/AnnotationFactory.h"
#include "View/Annotation/AnnotationManager.h"
#include "View/Annotation/AnnotationTool.h"
#include "View/Widgets/GrayStretch.h"
#include "View/Widgets/GrayMeasurement.h"
#include "View/Widgets/CyMediaHistogramAnalysis.h"
#include "View/Widgets/GrayBar.h"
#include "View/Dialogs/LicenseW.h"
#include "View/Dialogs/RawInfoDialog.h"
#include "View/Dialogs/recordindicatordialog.h"
#include "View/Dialogs/rectimeitem.h"
```

`CyDMediaDisScen`、`BckDraw`、`Thumbnail`、`ImageProcessor`、`Presenter`、图元实现（`Item_*`）、直方图/步进器等控件都不安装。

## 4. 装配

```cpp
QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
QApplication app(argc, argv);

CyMediaDisView* view = new CyMediaDisView(parent);   // 场景已内置
CyMediaAnnotation::Manager* items =
    new CyMediaAnnotation::Manager(view->scene(), parent);
CyMediaAnnotation::Tool* tool =
    new CyMediaAnnotation::Tool(items, view, parent);

CyMediaDisGrayStretch* stretch = new CyMediaDisGrayStretch(parent);
CyMediaDisGrayTest* hist = new CyMediaDisGrayTest(parent);
stretch->setGrayBarVisible(true);   // 显示内置灰度/颜色映射渐变条
```

- 灰度拉伸面板可用 `stretch->setOrientation(Qt::Vertical)` 切换为竖向紧凑布局：
  从上到下依次是控制行（自动拉伸/拉伸类型）、直方图（灰度级自下而上，高值在上）、
  拉伸上限值、拉伸下限值、复位按钮；适合放进图像窗口旁边的侧栏。
  复位按钮把区间恢复为全量程并关闭自动拉伸（不改变拉伸类型）。
  竖向窄侧栏可配合 `stretch->setAxisLabelsVisible(false, true)` 隐藏左侧的灰度刻度文字
  （第二个参数控制底部计数刻度），再按需用 `setFixedWidth()` 收窄面板。
- `CyMediaDisGrayStretch` 内置 `CyMediaDisGrayBar`，默认隐藏，用
  `setGrayBarVisible(true)` 打开；色条方向、选区压缩和与直方图绘图区的对齐
  都由拉伸面板自动处理（横向模式在直方图上方，竖向模式在直方图右侧）。
  `stretch->grayBar()` 返回内置色条，`setColorMapData()` / `loadColorMap()`
  可换成交错 RGB 的 `.cm` 色表。`setHistogramMaximumWidth()` 可限制竖向直方图
  宽度（居中显示）。
- `view->scene()` 在构造时就存在，直接交给 `Manager`；不再需要 `CyDMediaDisScen` 头。
- 需要自定义场景时仍可 `setCyScene()`，但内置场景会被销毁，且 View 不再转发该场景的鼠标/拖放信号。

新标注项的默认样式可以分开设置：

```cpp
items->setNewItemColor(QColor(0xE6, 0x3A, 0x3A)); // 只影响之后新建的项；选中/未选中同色
items->setNewItemLineWidth(2.0);                  // 只影响之后新建的项
items->setLineWidth(3.0);                         // 影响已有项 + 之后新建的项
```

`setNewItemColor()` / `setNewItemLineWidth()` 不会改动已经添加的图形；`setLineWidth()` 仍保留“立即作用于全部已有项”的语义，并会清掉新的“仅新项”线宽覆盖。
标注不再有独立的“主题色/选中高亮色”：颜色由 `setNewItemColor()` 统一设置，选中与未选中使用同一颜色。
未调用 `setNewItemColor()` 时，默认颜色为 `#2AA3C6`（原主题青），不是灰色。

## 5. 推帧

`upImage()` 是**同步**的，并且**同一 View 必须固定一个调用线程**：

```cpp
view->upImage(info, data);   // 返回后 data 可释放
```

- 内部按调用线程复用共享 OpenGL 上下文；
- 首帧/分辨率变化会先套用场景矩形与缩放，再上传；
- MJPG、MONO10P/12P、Bayer `DEMOSAIC_NONE`、AHD 会在上传前做 CPU 转换；
- 渲染器未就绪（View 未 show）时返回 false，由应用重试/丢帧；
- 线程退出前调用 `view->releaseUploadContext()`，必须由该线程调用。

应用层负责队列、线程、最近一帧缓存、`needImage` 重推与像素采样。

## 6. 拉伸 / 显示参数

```cpp
view->setStretchType(CyMedia::stretch_HSV);
view->setStretchPara(20, 235);
view->setColorMap("jet");
view->setDemosaic(CyMedia::DEMOSAIC_MALVA);
view->setYUVMethod(CyMedia::BT601);
```

- 拉伸权威状态在 View/内部 presenter：首帧前设置会暂存，位深变化自动更新量程，Lab 固定 0~100；
- `stretchChanged(type,start,end,max)` 供应用同步自己的面板；
- `colorOpe()` 返回当前 Demosaic/YUV/拉伸，应用层在自己的帧上采样颜色时直接使用。

### 颜色映射

`.cm` 文件是 256 项交错 RGB（R0,G0,B0,R1,G1,B1,...，768 字节），直接上传为 256x1 RGB 纹理，
着色器对相邻 LUT 项做硬件线性插值；高位灰度不会再被 `int(value * 255)` 截成 256 级色带，
每次像素映射也从 3 次 `texelFetch` 降为 1 次纹理采样。若需要真正高于 256 项的颜色精度，
必须提供更高分辨率的色表源文件，仅靠插值无法恢复原始文件里不存在的采样点。

## 7. 鼠标位置与颜色

View 只发坐标：

```cpp
connect(view, &CyMediaDisView::mousePosChange, this, [this](int x, int y) {
    // 立即更新坐标
});
```

颜色由应用层从自己的最近一帧算：

```cpp
CyMedia::ImageShowInfo info;
auto frame = pipeline->latestFrame(&info);
if (frame) {
    CyMedia::ImageShowInfo sampleInfo = info;
    double r, g, b;
    CyMediaCalc::calcCoordinateColor(sampleInfo, data, x, y, &r, &g, &b, view->colorOpe());
}
```

库内没有缓存，所以不会发“有时带颜色、有时不带颜色”的信号；静态/动态都由应用层决定是否立刻采样。

## 8. ROI 与面板

`Manager::roiSnapshot()` 把图元序列化成 `CyMediaRoiSnapshot`（含预算好的扫描线区间 `spans`）：

```cpp
CyMedia::CyMediaRoiSnapshot snap;
if (items->roiSnapshot(id, imageSize, &snap)) {
    hist->setRoiSnapshot(snap);
}
else {
    hist->clearRoiSnapshot();
}
```

- 图像尺寸变化后要重取快照（`spans` 依赖尺寸）；
- 面板只吃值快照，不访问 `QGraphicsItem`，也不 include 任何 `Annotation/*`；
- `needImage` 信号由应用响应（通常是重推最近一帧）；
- `roiRestoreRequested` / `roiHideRequested` 只表示面板显示/隐藏；应用自行决定恢复/移除 ROI，
  面板不设置绘制模式（`Tool::setDrawMode` 完全由应用的工具栏驱动）。

### 8.1 共享直方图分析（推荐）

两个面板都会计算整幅直方图。大图高帧率下，各自吃原始帧会重复扫描同一帧，
自动拉伸也会随每帧重算。推荐由应用按 4~5Hz 的节拍调用一次
`CyMedia::HistogramAnalyzer`，再把同一份 `HistogramSnapshot` 交给两个面板：

```cpp
CyMedia::HistogramAnalyzer analyzer;          // 应用持有，单线程使用
CyMedia::HistogramAnalyzer::Request req;
req.needStretch = stretch->needsHistogram(info);
req.needMeasurement = hist->isVisible() && hist->isFullImageHistogramMode();
req.stretchType = stretch->stretchtype();
req.rawBayer = stretch->rawBayerEnabled();

CyMedia::HistogramSnapshot snapshot;
analyzer.analyze(info, data, view->colorOpe(), req, snapshot);
if (req.needStretch) stretch->upHistogram(snapshot);
if (req.needMeasurement) hist->upHistogram(snapshot);
```

- 单色（以及 Bayer raw）整图时，`snapshot.stretch` 直接复用 `snapshot.gray`，只扫一遍；
- 面板只负责绘制与 bin 级统计；自动拉伸由 `computeGrayStretchPara` 基于同一份直方图计算；
- 点模式时序、线段剖面、带 ROI 统计仍用 `upImage()`，应用保持原有节奏；
- 旧的 `upImageData()` / `upImage()` 保留兼容，内部对整图直方图做了 200ms 节流，
  点/线模式不节流。

## 9. 构建与安装

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_PREFIX_PATH="C:/Qt/Qt5.14.2/5.14.2/msvc2017_64"
cmake --build build --config Release --parallel
cmake --install build --config Release --prefix <dir>
```

选项：

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `CYMEDIA_BUILD_IMAGE` | ON | 图像 IO |
| `CYMEDIA_BUILD_VIDEO` | ON | 视频 IO（唯一 FFmpeg 依赖） |
| `CYMEDIA_BUILD_WIDGETS` | ON | 灰度拉伸/测量面板 |
| `CYMEDIA_BUILD_DEMO` | 顶层 ON | demo；需要 Image + Video + Widgets |

**静态库消费者**必须：

- 定义 `CYMEDIA_STATIC`（否则 `CYMEDIA_LIB` 展开为 `dllimport`）；
- 编译带 `/utf-8`（公共头含中文注释，缺省会按本地代码页解析失败）。

## 10. 行为变化（相对 2.0）

- 删除 `CyMediaDis` 门面、`CyMediaDisSession`、`ImagePipeline`、`imgShow`、`IItemProvider`；
- 推帧同步化；不再有内部队列/线程/原始帧缓存/重处理；
- 删除 `setImageStackNum/setFrameCache/dataFps/isDataSlow/registerImageCallBack/needUpImage` 与 `upImageFrame`；
- 删除 `upPos/upPosPix`，改为只发坐标的 `mousePosChange`；
- 面板不再由库按需创建，改由应用创建/布局/喂数据；
- 库不再把语言重置为中文；应用自行调用 `CyMediaI18n::setLanguage()`。
