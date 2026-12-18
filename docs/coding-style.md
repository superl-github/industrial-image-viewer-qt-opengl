# 通用编码规范（从 CyMedia 提炼）

> 适用范围：本仓库全部 C++/Qt 代码，以及交给编程模型生成或修改代码时使用。
> 本文是**通用规范**：规则不依赖 CyMedia 的具体模块，只在举例时引用本仓库代码。
> 与相邻文件的既有风格冲突时，以“同一目录内保持一致”为准。

---

## 0. 总原则

1. **跟随现有代码**：风格、命名、错误处理方式与同目录既有代码保持一致，不引入第二套写法。
2. **最小改动**：只改与需求相关的代码；不做顺手重构（格式化、改名、拆文件）混在同一次改动里。
3. **解释「为什么」**：注释写约束、取舍、坑，不写“这行在赋值”。
4. **不新增依赖与全局状态**：优先用已有封装；新依赖必须说明理由。
5. **可验证**：改完必须能编译，关键行为有可复现的验证方式和数字结论。

---

## 1. 命名

| 对象 | 规则 | 示例 |
| --- | --- | --- |
| 类型/类/结构体 | PascalCase | `RoiSpan`、`ImagePipeline`、`DrawItemTool` |
| 枚举类型 | PascalCase；枚举值 PascalCase（新代码） | `enum ItemType { Invalid, Point, Line }` |
| 函数/方法 | lowerCamel | `setLineWidth()`、`isDrawFinished()` |
| 成员变量 | `m_` + lowerCamel | `m_lineWidth`、`m_isPreviewMode` |
| 布尔 | `is/has/can/need` 或 `m_isXxx / m_bXxx` | `isDrawing()`、`m_handlesVisible` |
| 常量 | `k` + PascalCase（新代码）；公共常量可全大写 | `kDragThreshold`、`kGeometryThrottleMs` |
| 信号（信号槽） | 过去式=事件已发生；need/can=请求 | `itemAdded`、`geometryChanged`、`needImage` |
| 槽函数 | `on` + 事件名 | `onItemSelectionChanged()` |
| getter/setter | setter 用 `setXxx`；getter 直接用属性名（`getItem/getLastItem` 这类取“集合元素”的除外） | `lineWidth()`、`itemCount()`、`setPreviewMode()` |
| 文件名 | 一个类一对同名 `.h/.cpp`，文件名=主类名 | `BaseItem.h` / `BaseItem.cpp` |

补充：避免缩写歧义（`cnt/idx/tmp` 只在作用域极小时可用）；同一概念全库一个词（不要 `image/pic/img` 混用）。

---

## 2. 头文件与模块边界

- 一律 `#pragma once`；不用 `using namespace`（头文件里尤其禁止）。
- 公共头**只暴露稳定 API**：能前向声明就不 include；实现细节（控件、第三方、内部类）下沉到 `.cpp` 或私有头。
- 大类的实现细节用 **PIMPL**：`struct PrivateData; PrivateData* d;`，头文件保持轻量、二进制兼容。
- include 顺序：本文件头 → 项目内头 → 第三方 → 标准库，分组空行。
- 依赖单向：下层不反向 include 上层；跨层通信靠接口 + 值类型（如只读快照），不让面板去反向查询门面。
- 公共类型按模块放进命名空间：CyMediaWidgets 的控件统一在 `CyMedia::Widgets`，
  自定义控件在 `CyMedia::Widgets::CustomWidget`，窗口装饰在
  `CyMedia::Widgets::WindowChrome`；不要在全局命名空间新增公共类。

```cpp
// 好：公共头只留需要的类型
#include "common/Export.h"
#include "DisplayTypes.h"

namespace CyMedia { namespace Widgets { class CyMediaDisGrayTest; } }
namespace CyMediaAnnotation { class Manager; }
```

---

## 3. 格式

- 缩进 4 空格（不用 Tab）；行宽 ≤ 120 列；花括号 K&R（`if (...) {` 同一行）。
- 指针/引用贴类型：`BaseItem* item`、`const QPoint& pos`。
- 一行一条语句；`if/for/while` 后必须带花括号（单行 `if (x) return;` 允许）。
- `nullptr`、`override`、`= default` / `= delete`、`constexpr` 优先。
- 源文件统一 UTF-8；MSVC 工程必须开 `/utf-8`（否则中文注释会吞掉下一行，报出一堆无关语法错误）。
- 子类重写虚函数一律写 `override`；不为重写而写 `virtual`（在基类声明）。

---

## 4. 函数与 API 设计

- **const 正确**：不修改成员的函数标 `const`；入参尽量 `const T&`。
- **失败返回 bool/空值，不抛异常**；校验放在函数入口，失败立即返回并记录日志。
- 参数归一化只做一次，写清楚取值范围（如“`<=0` 或非有限值按 1px 处理”）。
- 公共 API 必须写清：线程要求、所有权、生命周期、默认行为。
- 默认参数用于“绝大多数调用相同的值”，不用于隐藏分支。
- 返回值语义要区分：`xxx()` 廉价返回、`xxxCopy()` 明确拷贝、`xxxRef()` 明确借用。
- 新增接口优先**增量**（加方法/加信号），删改旧 API 要在提交说明里写迁移方式。

```cpp
// 好：入口归一化 + 早返回 + 有明确默认语义
void BaseItem::setLineWidth(qreal width) {
    // 负数/NaN/Inf 一律按 1px 细线处理，避免把画笔设置成非法宽度
    const qreal value = (width > 0.0 && std::isfinite(width)) ? width : 1.0;
    if (qFuzzyCompare(m_lineWidth, value)) return;

    m_lineWidth = value;
    update();
}
```

---

## 5. 错误处理与日志

- 禁止静默失败：每个失败分支要么 `return false`，要么记日志，要么两者都做。
- 日志格式：`[模块] 动作失败: 关键参数=值`，用格式化参数而不是字符串拼接。
- 级别：预期内的“不支持/被跳过”用 Warning；真正的错误或不变量被破坏用 Error；高频路径用 Debug。
- 同一错误不要每帧刷屏：加“只报一次”标记或按状态变化去重。
- 不使用 `printf/cout`；不吞异常；不 `catch (...)` 后什么都不做。

```cpp
CyMediaLog::instance().log_printf_Error(
    "[Annotation] addItem failed: scene is null");
```

---

## 6. 注释与文档

- 文件头：`@file / @brief / @details`（必要时 `@note / @see`）；类/公共函数写 `@brief`、参数、返回值、线程与所有权说明。
- 语言统一（本项目为中文）；术语与标识符保持英文。
- 注释解释**约束与原因**：“为什么这里要 `prepareGeometryChange()`”“为什么用 cosmetic 画笔”。
- 大段逻辑用分隔注释：`//==================== 帧处理 ====================`。
- 行为不直观时，注释里给出**实测依据**（“4K + 1200×700 ROI：4.414 → 0.871 ms/帧”）。
- 公共 API 变更同步更新 README/变更记录；文档示例必须能编译。

---

## 7. 并发与线程

- 明确每个函数的线程归属（UI 线程 / 工作线程），写在声明注释里。
- 工作线程**只碰数据**，不碰 QWidget/QGraphicsItem；跨线程一律用信号或 `QMetaObject::invokeMethod` 投递。
- 共享状态用互斥量保护（`QMutex` + `QMutexLocker`），锁的作用域尽量小。
- 跨线程只读共享：用**不可变值快照** + 版本号（`revision`）做缓存失效，避免持锁访问 UI 对象。
- 简单标志用 `std::atomic`；不要在锁内发信号、不要在锁内做耗时计算。

---

## 8. 生命周期与所有权

- 有 parent 的 QObject 交给 Qt 管理；自己不 `delete` 别人给的对象。
- 持有可能被外部删除的 QObject 用 `QPointer` 守卫，并在槽里先判空。
- 延迟销毁用 `deleteLater()`（尤其是槽函数里、跨线程场景）。
- 裸 `new` 必须有明确 owner 与释放路径；局部资源用 RAII（`std::unique_ptr`、容器）。
- 析构函数里释放自有资源（`delete d; d = nullptr;`），并停线程/断信号，避免回调打到半析构对象。

---

## 9. Qt 约定

- `Q_OBJECT` 只加在需要信号槽/元对象的类；值类型不加。
- 信号分区用 `public:signals:` / `private:signals:`，槽放 `private slots:`。
- 连接一律新语法（函数指针 + lambda），lambda 捕获 `this` 时注意对象生命周期。
- 元类型跨线程传递前 `qRegisterMetaType`。
- 视图/场景更新遵循 Qt 规则：几何变化前 `prepareGeometryChange()`；不要在 `paint()` 里分配大对象。
- 不把 UI 类型（QWidget/QGraphicsItem）放进公共值类型；不把 `QObject` 做成可拷贝。

> 笔宽/线段等屏幕像素量要在注释里写明量纲（设备像素 vs 场景单位），避免缩放后语义变化。

---

## 10. 提交与变更记录

提交标题：`type(scope): 中文摘要`，type 用 `feat|fix|refactor|perf|build|docs|test|chore`。

```
feat(Annotation): 标注支持设置线宽，预览态统一画虚线

- BaseItem 新增 lineWidth()/setLineWidth()，抽出 contourPen() 统一决定颜色/线宽/虚线
- 五个图形项 paint 改走 contourPen()；多边形预览保持黄色虚线 + 顶点标记
- 门面新增 setItemLineWidth()

验证：Debug x64 全量编译通过；离屏用例 pen1=4px / pen6=12px，预览 14 段虚线。
```

要求：

- 一次提交一个逻辑变更；行为改动与纯格式化分开。
- 说明**为什么**改、影响面、迁移方式；删除/重命名 API 必须写清替代品。
- 附可复现的验证结论（构建配置、用例、关键数字），不写“已测试”三个字了事。
- 改公共 API/行为 → 同步 README、变更记录、示例。
- 只提交本次相关的文件；构建产物、临时脚本不入库。

---

## 11. 交给编程模型时的自检清单

1. 命名/注释语言/错误处理是否与相邻文件一致？
2. 改动是否只覆盖需求，没有顺手重构和格式化噪音？
3. 公共头是否仍然轻量（无多余 include、无实现细节）？
4. 失败路径是否都有返回值或日志？边界值（0、负数、空指针、NaN、越界）是否处理？
5. 线程归属是否写明、共享数据是否有保护、UI 对象是否只在 UI 线程访问？
6. 新增/修改的 API 是否有 `@brief` 与线程/所有权/默认值说明？
7. 是否编译通过？关键行为是否有可复现的验证与数字？
8. 提交信息是否写清 what/why/验证，且未夹带无关文件？
