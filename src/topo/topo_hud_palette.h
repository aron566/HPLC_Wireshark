/// @file topo_hud_palette.h
/// @brief 拓扑帧动画 HUD 面板配色(QtGui 类型,仅界面侧包含)
/// @details 与 topo_anim.h 纯逻辑分开:无界面目标(MCP/topo-worker
///          探针,QT -= gui)经 topo_input.h 包含 topo_anim.h 时
///          不应被 QColor 污染。绘制处与探针按需包含本头。
#ifndef BPLC_TOPO_HUD_PALETTE_H
#define BPLC_TOPO_HUD_PALETTE_H

#include <QColor>

namespace topo_anim {

/// @brief HUD 面板配色(深浅主题各一套,alpha 由不透明度另算)
/// @details 深色主题深底浅字;浅色主题浅灰底低半透明加深字,
///          不再深底压浅画布。源/目的/帧名等强调色浅色下加深
///          以保对比。panel/border/separator/track 的 alpha 在
///          绘制处按不透明度填,此处只定 RGB。
struct HudPalette {
    QColor panel;      ///< 面板底
    QColor border;     ///< 面板描边
    QColor separator;  ///< 条间分隔线
    QColor track;      ///< 进度条轨道
    QColor title;      ///< 标题与收尾行
    QColor src;        ///< 源 TEI
    QColor dst;        ///< 目的 TEI
    QColor meta;       ///< 箭头/媒介频段/MAC/百分比等次要文字
    QColor label;      ///< 帧名
};

/// @brief 按画布明暗取 HUD 配色(light=浅色主题)
inline HudPalette hud_palette(bool light) {
    if (light) {
        return {QColor(232, 236, 240), QColor(148, 163, 184),
                QColor(203, 213, 225), QColor(203, 213, 225),
                QColor(51, 65, 85), QColor(180, 83, 9),
                QColor(29, 78, 216), QColor(71, 85, 105),
                QColor(21, 128, 61)};
    }
    return {QColor(26, 32, 38), QColor(51, 61, 74),
            QColor(43, 56, 70), QColor(43, 56, 70),
            QColor(186, 200, 214), QColor(250, 197, 46),
            QColor(77, 163, 232), QColor(170, 190, 210),
            QColor(140, 220, 170)};
}

}  // namespace topo_anim

#endif  // BPLC_TOPO_HUD_PALETTE_H
