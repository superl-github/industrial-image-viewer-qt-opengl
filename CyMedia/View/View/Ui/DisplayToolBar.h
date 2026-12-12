/**
 * @file DisplayToolBar.h
 * @brief 显示控件工具栏（缩放 / 翻转），支持水平置顶与竖直靠右两种排布。
 * @ingroup Display
 *
 * @details
 *  工具栏只发出"用户意图"信号，不直接操作视图。
 *
 *  外观可定制项：
 *  - 背景色（默认黑色；通常设成与图像区一致，看起来才是一体的）；
 *  - 图标：默认从 @p iconPrefix 加载内置 PNG（含 -hover 版本），
 *    也可通过 IconProvider 注入自定义图标——用 QPainter 画矢量图标、
 *    按主题色着色、或在悬停时给更亮的版本都由提供者决定；
 *  - 排布方向：顶部水平条（默认）或右侧竖直条。
 */
#pragma once

#include <QColor>
#include <QIcon>
#include <QString>
#include <QWidget>

namespace CyMedia {

    /**
     * @class CyMedia::DisplayToolBar
     * @brief 显示控件工具栏。
     */
    class DisplayToolBar : public QWidget {
        Q_OBJECT

    public:
        /// 工具栏按钮；顺序即水平排列顺序。
        enum Item {
            ZoomIn = 0,
            ZoomOut,
            ZoomRaw,
            ZoomFit,
            FlipHorizontal,
            FlipVertical,
            ItemCount
        };

        /// 排布方向：顶部水平条 / 右侧竖直条。
        enum Placement {
            TopHorizontal = 0,
            RightVertical,
        };

        /**
         * @brief 图标提供者。
         *
         * 按（按钮 / 边长 / 是否悬停）返回图标，交给按钮绘制。
         * 用 QPainter 画出的矢量图标不受位图缩放影响，也能按主题色着色；
         * 悬停态由调用方返回更亮/更粗的版本即可。
         */
        class IconProvider {
        public:
            virtual ~IconProvider() = default;
            virtual QIcon icon(int item, int size, bool hovered) const = 0;
        };

        /**
         * @brief 构造工具栏。
         * @param iconPrefix 内置图标资源前缀（如 ":/resources/ICONS/"）。
         * @param parent 父窗口。
         */
        explicit DisplayToolBar(const QString& iconPrefix, QWidget* parent = nullptr);
        ~DisplayToolBar() override;

        // ---- 外观 ----
        /// 背景色；无效色 = 黑色（保持内置观感）。
        void setBackgroundColor(const QColor& color);
        QColor backgroundColor() const;

        /// 图标边长（逻辑像素），默认 24；按钮尺寸跟随它。
        void setIconSize(int size);
        int iconSize() const;

        /**
         * @brief 注入自定义图标；传 nullptr 恢复内置 PNG。
         * @note 所有权仍归调用方，本类不接管。
         */
        void setIconProvider(const IconProvider* provider);

        // ---- 排布 ----
        void setPlacement(Placement placement);
        Placement placement() const;

        void flushTrans();

    signals:
        /// 请求放大。
        void zoomInRequested();
        /// 请求缩小。
        void zoomOutRequested();
        /// 请求 1:1 显示。
        void zoomRawRequested();
        /// 请求自适应窗口。
        void zoomFitRequested();
        /// 请求水平翻转。
        void flipHorizontalRequested();
        /// 请求垂直翻转。
        void flipVerticalRequested();

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        class PrivateData;
        PrivateData* d = nullptr;
    };
}
