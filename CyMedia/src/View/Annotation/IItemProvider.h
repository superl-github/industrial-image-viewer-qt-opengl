/**
 * @file IItemProvider.h
 * @brief 标注层向辅助控件（如灰度测量）提供的最小只读查询接口。
 * @ingroup Display
 *
 * @details
 *  灰度测量面板需要知道"当前是否有选中/正在绘制的 ROI"，但不应因此依赖
 *  `CyMedia::CyMediaDis` 门面。本接口把这份查询能力抽出来：
 *
 *  - 门面 `CyMediaDis` 由内部控制器实现它；
 *  - 自行组装 `CyMediaDisView` + `ItemManager` + `DrawItemTool` 的调用方
 *    同样可以实现它（或直接适配自己的标注管理器）；
 *  - 完全不使用标注时不必设置，面板按"无 ROI、整幅图像"工作。
 *
 *  @note 该头文件只依赖 `QUuid`，可被非门面模块安全包含。
 */
#pragma once

#include <QUuid>

namespace CyDisDrawItem {
    class BaseItem;

    /**
     * @class CyDisDrawItem::IItemProvider
     * @brief 标注状态的只读查询接口（UI 线程调用）。
     */
    class IItemProvider {
    public:
        virtual ~IItemProvider() = default;

        /// 按 UUID 取标注项；不存在返回 nullptr。
        virtual BaseItem* itemById(const QUuid& id) const = 0;

        /// 是否处于"单图形替换模式"（同一时刻只保留一个 ROI）。
        virtual bool singleItemMode() const = 0;

        /// 当前是否正在绘制中（尚未完成）。
        virtual bool drawing() const = 0;
    };
}
