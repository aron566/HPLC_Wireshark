/// @file app_theme.h
/// @brief 界面主题:深色(QDarkStyleSheet,见 qdarkstyle/ 目录,MIT)+ 浅色(内置)
///        + Qlementine 深/浅(3rdparty/qlementine,MIT)
/// @details 主题应用为全局 QApplication 样式/样式表,切换即时生效。
///          主题值存 config.ini [app] theme = auto(默认)/dark/light/
///          qlementine-dark/qlementine-light。
#ifndef BPLC_APP_THEME_H
#define BPLC_APP_THEME_H

#include <QColor>
#include <QString>

namespace theme {

/// @brief 解析 auto 应用的主题名("dark"/"light",按系统深浅色)
QString resolve_auto();

/// @brief 主题值解析后是否为深色(dark/qlementine-dark 为深,
///        light/qlementine-light 为浅,auto 按系统;未知值按 auto)
bool is_dark(const QString& name);

/// @brief 当前主题下 HUD 弹出卡片的自绘颜色
QColor hud_card_background_color();
QColor hud_card_border_color();

/// @brief 应用主题到整个应用
/// @param name "dark" / "light" / "qlementine-dark" / "qlementine-light" /
///             "auto"(跟随系统,见 resolve_auto;auto 只在 dark/light 间选)
void apply(const QString& name);

}  // namespace theme

#endif  // BPLC_APP_THEME_H
