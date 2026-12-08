/**
 * @file IItemProvider.h
 * @brief 标注层向会话提供的最小只读状态查询接口。
 * @ingroup Display
 *
 * @details
 *  灰度测量面板需要知道"是否有可用 ROI、当前是否仍在绘制"，但不应因此依赖
 *  `CyMedia::CyMediaDis` 门面。本接口把这份状态查询抽出来：
 *
 *  - 门面 `CyMediaDis` 由内部控制器实现它；
 *  - 自行组装 `CyMediaDisView` + `ItemManager` + `DrawItemTool` 的调用方
 *    同样可以实现它（或直接适配自己的标注管理器）；
 *  - 完全不使用标注时不必设置，面板按"无 ROI、整幅图像"工作。
 *
 *  @note 标注项本身不再通过本接口对外暴露（ROI 几何以值快照推送，见 CyMediaRoiSnapshot），
 *        因此该头文件不依赖任何标注实现类型。
 */
#pragma once

namespace CyDisDrawItem {
    /**
     * @class CyDisDrawItem::IItemProvider
     * @brief 标注状态的只读查询接口（UI 线程调用）。
     */
    class IItemProvider {
    public:
        virtual ~IItemProvider() = default;

        /// 是否处于"单图形替换模式"（同一时刻只保留一个 ROI）。
        virtual bool singleItemMode() const = 0;

        /// 当前是否正在绘制中（尚未完成）。
        virtual bool drawing() const = 0;
    };
}
