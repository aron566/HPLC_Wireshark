/// @file app_theme.cpp
/// @brief 界面主题实现:主题 = 基础风格 + 配套 QPalette + (非 Qlementine) QSS
/// @details 控件底色统一由 QPalette 提供,不再在各处/各控件零散写死:
///          - 深色:QDarkStyleSheet 资源(darkstyle.qrc -> ":/qdarkstyle/dark/darkstyle.qss")
///            配暗色调色板,漏网控件(视口/滚动条/未覆盖子类)回落暗色而非白底;
///          - 浅色:浅色调色板(不再用 QSS 把 QTableView 等写死成 white);
///          - Qlementine 深/浅:oclero/qlementine 1.6.0 的 QlementineStyle
///            (3rdparty/qlementine,MIT)配其 Theme::makeDark/makeLight,
///            调色板与应用字体(Inter)随主题,全局 QSS 清空不与之打架;
///          - auto:跟随 Windows 深浅色(Qt6.5+ QStyleHints::colorScheme),
///            只在深色/浅色间选,不自动切到 Qlementine。
///          QDarkStyleSheet 上游文件保持原样(MIT,LICENSE.rst),修正以追加覆盖段实现。
#include "app_theme.h"
#include "appconfig.h"
#include "topo_hud_palette.h"

#include <oclero/qlementine/style/QlementineStyle.hpp>
#include <oclero/qlementine/style/Theme.hpp>

#include <QApplication>
#include <QStyleFactory>
#include <QStyleHints>
#include <QGuiApplication>
#include <QFile>
#include <QPalette>
#include <QColor>
#include <QPainter>
#include <QProxyStyle>
#include <QRegularExpression>
#include <QStyleOptionMenuItem>

#include <optional>

namespace {

/// @brief 卡片面色单源:QSS @CARD@ 与 HUD 设置卡片自绘共用,
///        不再两处各写一份十六进制(改色只改这里)
QColor card_bg(bool dark) {
    return dark ? QColor(0x21, 0x2E, 0x3B) : QColor(Qt::white);
}

/// @brief 卡片边框色单源:QSS @BORDER@ 与 HUD 设置卡片自绘共用
QColor card_border(bool dark) {
    return dark ? QColor(0x45, 0x53, 0x64) : QColor(0xD6, 0xDA, 0xE0);
}

/// @brief 选中/勾选底色单源:QSS @CHECKED@ 与菜单栏代理样式共用,
///        不再两处各写一份十六进制(改色只改这里)
QColor checked_bg(bool dark) {
    return dark ? QColor(0x34, 0x67, 0x92) : QColor(0xD9, 0xE9, 0xF8);
}

/// @brief 助记符文本转显示文本:&& 是字面 &,单 & 是助记符标记不占宽
QString mnemonic_plain(const QString& text) {
    QString plain;
    plain.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('&')) {
            if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('&')) {
                plain += QLatin1Char('&');
                ++i;
            }
            continue;  // 单 & 标记本身不显示
        }
        plain += text.at(i);
    }
    return plain;
}

/// @brief 菜单栏带图标条目尺寸:图标 16px 在左、标题在右并排
/// @details Qt 原生菜单栏条目有图标时只画图标不画文字(CE_MenuBarItem
///          二选一),菜单挂彩色图标后标题会消失;且样式表里只要有
///          QMenuBar::item 规则,QStyleSheetStyle 就接管条目尺寸与绘制、
///          不再委托基础样式。故条目规则不写进 QSS(深色上游的三条
///          QMenuBar::item 规则在 dark_qss() 里剔除),改由样式类按原
///          QSS 口径绘制:内边距 4px/10px、圆角 6px、选中/按下柔和
///          选中色底。无图标条目走基础样式。Fusion 走代理样式外包,
///          Qlementine 必须子类重写不能外包代理:其内部多处以
///          qobject_cast<QlementineStyle*> 判断自身样式,外包一层后
///          判断全失败,下拉弹层等功能失效(弹层宽 99px 缩到 55px)。
QSize menubar_icon_item_size(QStyle* self, QStyle::ContentsType type,
                             const QStyleOption* option, const QSize&,
                             const QWidget* widget, QSize result) {
    if (type != QStyle::CT_MenuBarItem) return result;
    const auto* item =
        qstyleoption_cast<const QStyleOptionMenuItem*>(option);
    if (!item || item->icon.isNull()) return result;
    const int icon_w = self->pixelMetric(QStyle::PM_SmallIconSize, option, widget);
    const int text_w =
        item->fontMetrics.horizontalAdvance(mnemonic_plain(item->text));
    result.setWidth(qMax(result.width(), icon_w + 6 + text_w + 20));
    result.setHeight(qMax(result.height(),
                          qMax(item->fontMetrics.height() + 8, icon_w + 8)));
    return result;
}

/// @brief 绘制菜单栏带图标条目;返回 false 表示未接管,调用方走基础绘制
bool draw_menubar_icon_item(QStyle* self, QStyle::ControlElement element,
                            const QStyleOption* option, QPainter* painter,
                            const QWidget* widget,
                            const QColor& selected_bg) {
    const auto* item =
        element == QStyle::CE_MenuBarItem
            ? qstyleoption_cast<const QStyleOptionMenuItem*>(option)
            : nullptr;
    if (!item || item->icon.isNull()) return false;
    const bool enabled = item->state & QStyle::State_Enabled;
    const bool active = item->state
        & (QStyle::State_Selected | QStyle::State_Sunken
           | QStyle::State_Open | QStyle::State_MouseOver);
    if (active) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(selected_bg);
        painter->drawRoundedRect(item->rect, 6, 6);
        painter->restore();
    }
    const int icon_w = self->pixelMetric(QStyle::PM_SmallIconSize, option, widget);
    const QRect icon_rect(item->rect.left() + 10,
                          item->rect.center().y() - icon_w / 2,
                          icon_w, icon_w);
    item->icon.paint(painter, icon_rect, Qt::AlignCenter,
                     enabled ? QIcon::Normal : QIcon::Disabled,
                     (item->state & QStyle::State_On) ? QIcon::On : QIcon::Off);
    const QRect text_rect = item->rect.adjusted(10 + icon_w + 6, 0, -10, 0);
    // 助记符下划线按需显示:跟随平台样式提示(Windows 按 Alt
    // 才显),不写死 TextShowMnemonic 一直显示
    const int mnemonic_flag =
        self->styleHint(QStyle::SH_UnderlineShortcut, item, widget)
            ? Qt::TextShowMnemonic : Qt::TextHideMnemonic;
    self->drawItemText(painter, text_rect,
                       Qt::AlignLeft | Qt::AlignVCenter | mnemonic_flag,
                       item->palette, enabled, item->text,
                       QPalette::WindowText);
    return true;
}

/// @brief Fusion 菜单栏条目代理样式(深/浅主题)
class MenuBarIconStyle : public QProxyStyle {
public:
    MenuBarIconStyle(QStyle* base, const QColor& selected_bg)
        : QProxyStyle(base), m_selected_bg(selected_bg) {}

    QSize sizeFromContents(ContentsType type, const QStyleOption* option,
                           const QSize& size,
                           const QWidget* widget) const override {
        return menubar_icon_item_size(
            const_cast<MenuBarIconStyle*>(this), type, option, size, widget,
            QProxyStyle::sizeFromContents(type, option, size, widget));
    }

    void drawControl(ControlElement element, const QStyleOption* option,
                     QPainter* painter,
                     const QWidget* widget) const override {
        if (!draw_menubar_icon_item(const_cast<MenuBarIconStyle*>(this),
                                    element, option, painter, widget,
                                    m_selected_bg))
            QProxyStyle::drawControl(element, option, painter, widget);
    }

private:
    QColor m_selected_bg;  ///< 选中/按下底色(checked_bg 单源)
};

/// @brief Qlementine 菜单栏条目子类样式:只重写菜单栏条目尺寸与绘制,
///        其余全走 Qlementine 本体,qobject_cast 自判不被代理层挡住
class QlementineMenuBarStyle : public oclero::qlementine::QlementineStyle {
public:
    explicit QlementineMenuBarStyle(const QColor& selected_bg)
        : m_selected_bg(selected_bg) {}

    QSize sizeFromContents(ContentsType type, const QStyleOption* option,
                           const QSize& size,
                           const QWidget* widget) const override {
        return menubar_icon_item_size(
            const_cast<QlementineMenuBarStyle*>(this), type, option, size,
            widget,
            oclero::qlementine::QlementineStyle::sizeFromContents(
                type, option, size, widget));
    }

    void drawControl(ControlElement element, const QStyleOption* option,
                     QPainter* painter,
                     const QWidget* widget) const override {
        if (!draw_menubar_icon_item(
                const_cast<QlementineMenuBarStyle*>(this), element, option,
                painter, widget, m_selected_bg))
            oclero::qlementine::QlementineStyle::drawControl(
                element, option, painter, widget);
    }

private:
    QColor m_selected_bg;  ///< 选中/按下底色(主题 neutralColorHovered)
};

/// @brief 深色 QSS 本地追加修正(置于上游样式之后):
///        下拉弹层选项加内边距与最小行高,outline 清除焦点虚线残留
const char kDarkExtraQss[] =
    "\n/* local fixes (BPLC monitor) */\n"
    "QComboBox QAbstractItemView {\n"
    "  outline: 0;\n"
    "  padding: 2px;\n"
    "}\n"
    "QComboBox QAbstractItemView::item {\n"
    "  min-height: 1.4em;\n"
    "  padding: 3px 6px;\n"
    "}\n";

/// @brief 现代圆角边框覆盖层(深浅共用一套半径,仅配色不同):
///        控件 8px、容器 12px、菜单/页签 10px、滚动条把手全圆。
///        浅色此前无全局 QSS,本层只定边框/圆角与按钮面色,底色仍归调色板;
///        深色叠在 QDarkStyleSheet 之后,只抬半径与边框,不动其图标/指示器。
///        主窗口外框是系统原生边框,不在此列。
///        圆角只做外框视觉,不裁切内容:Qt 的 border-radius 只圆控件自身
///        背景与边框,子视口仍是方角,无内边距时表头/选中高亮/滚动条的
///        方角会越过圆角边框。故滚动区域与页签面板加 4px 内边距把内容
///        收进圆角内(半径 10~12 时 4px 已使内容方角落在弧内),分组框
///        四边留白;菜单/下拉弹层内边距与条目圆角同心,本就不裁切。
QString modern_rounded_qss(bool dark) {
    QString qss = QStringLiteral(R"QSS(
/* modern rounded borders */
QPushButton, QToolButton {
  background-color: @BTN@;
  border: 1px solid @BORDER@;
  border-radius: 8px;
  padding: 4px 12px;
}
QToolButton { padding: 3px 8px; }
QPushButton:hover, QToolButton:hover {
  background-color: @BTN_HOVER@;
  border-color: @ACCENT@;
}
QPushButton:pressed, QToolButton:pressed { background-color: @BTN_PRESS@; }
QPushButton:checked, QToolButton:checked {
  background-color: @CHECKED@;
  border-color: @ACCENT@;
}
QPushButton:disabled, QToolButton:disabled {
  background-color: transparent;
  border-color: @BORDER@;
}
QPushButton:focus, QToolButton:focus { border-color: @ACCENT@; outline: 0; }
/* 主操作按钮(市场安装/更新):强调色面白字,圆角与普通按钮同心 8px。
   各状态底色只能在强调色深浅档内走(浅色悬停加深、深色悬停提亮、
   按下/选中加深),白字对比恒 >=4.5;借普通按钮的浅悬停/按下底
   (@BTN_HOVER@/@BTN_PRESS@)会成白字浅底,悬停时文字消失。
   禁用置最后压过悬停/按下/选中:透明底加禁用字色与边框色,
   不留强调色边框冒充可用 */
QPushButton[primaryButton="true"] {
  background-color: @ACCENT@;
  border-color: @ACCENT@;
  color: #FFFFFF;
  font-weight: bold;
  padding: 5px 16px;
}
QPushButton[primaryButton="true"]:hover {
  background-color: @PRIMARY_HOVER@;
  border-color: @PRIMARY_HOVER@;
  color: #FFFFFF;
}
QPushButton[primaryButton="true"]:pressed,
QPushButton[primaryButton="true"]:checked {
  background-color: @PRIMARY_PRESS@;
  border-color: @PRIMARY_PRESS@;
  color: #FFFFFF;
}
QPushButton[primaryButton="true"]:disabled {
  background-color: transparent;
  border-color: @BORDER@;
  color: @DISABLED@;
}
QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QDateTimeEdit {
  background-color: @INPUT@;
  border: 1px solid @BORDER@;
  border-radius: 8px;
  padding: 4px 8px;
  min-height: 1.5em;
}
/* 下拉框文字区右留箭头位,长选项不钻到箭头底下被裁 */
/* 选中色写在组合框本体:弹层从本体继承调色板,写在弹层视图上
   只改字色不改选中底(实测浅色白底),本体写才两样都生效 */
QComboBox {
  padding-right: 28px;
  selection-background-color: @CHECKED@;
  selection-color: @TEXT@;
}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus,
QDoubleSpinBox:focus, QDateTimeEdit:focus {
  border-color: @ACCENT@;
}
QComboBox::drop-down {
  border: none;
  border-left: 1px solid @BORDER@;
  border-top-right-radius: 8px;
  border-bottom-right-radius: 8px;
  width: 22px;
}
QComboBox::drop-down:hover, QComboBox::drop-down:on {
  background-color: @BTN_HOVER@;
}
QComboBox::down-arrow {
  image: url(:/toolbar-icons/down-arrow-@ARROW@.png);
  width: 12px; height: 12px;
}
QComboBox:on { border-color: @ACCENT@; }
QComboBox:disabled { color: @DISABLED@; }
/* 可编辑下拉框(串口名/波特率)内嵌行编辑:透明无框,不与外框叠边 */
QComboBox QLineEdit {
  background: transparent;
  border: none;
  padding: 0;
}
/* 下拉弹层(通讯设置/拓扑网络与布局/市场筛选与动态设置/导出格式
   全走全局 QComboBox):底色与菜单同档,选中项字色须随底色走——
   只改选中底不改字色时浅色是白字浅蓝底,对比不足看不清 */
QComboBox QAbstractItemView {
  background-color: @MENU@;
  color: @TEXT@;
  selection-background-color: @CHECKED@;
  selection-color: @TEXT@;
  border: 1px solid @BORDER@;
  border-radius: 10px;
  outline: 0;
  padding: 4px;
}
QComboBox QAbstractItemView::item {
  border-radius: 6px;
  min-height: 1.4em;
  padding: 3px 6px;
}
QComboBox QAbstractItemView::item:hover {
  background-color: @BTN_HOVER@;
}
QComboBox QAbstractItemView::item:selected {
  background-color: @CHECKED@;
  color: @TEXT@;
}
QComboBox QAbstractItemView::item:disabled { color: @DISABLED@; }
/* 数值框上下按钮(市场动态设置):按钮列收进圆角内,右两角同心,
   箭头借深色指示器图(浅色用 pressed 深一档保证对比) */
QSpinBox, QDoubleSpinBox { padding-right: 24px; }
QSpinBox::up-button, QDoubleSpinBox::up-button {
  subcontrol-origin: border;
  subcontrol-position: top right;
  width: 18px;
  border-left: 1px solid @BORDER@;
  border-bottom: 1px solid @BORDER@;
  border-top-right-radius: 8px;
}
QSpinBox::down-button, QDoubleSpinBox::down-button {
  subcontrol-origin: border;
  subcontrol-position: bottom right;
  width: 18px;
  border-left: 1px solid @BORDER@;
  border-bottom-right-radius: 8px;
}
QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover {
  background-color: @BTN_HOVER@;
}
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {
  image: url(:/qss_icons/dark/rc/arrow_up@IND@.png);
  width: 10px; height: 10px;
}
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow {
  image: url(:/qss_icons/dark/rc/arrow_down@IND@.png);
  width: 10px; height: 10px;
}
QSpinBox:disabled, QDoubleSpinBox:disabled { color: @DISABLED@; }
/* 日期时间框(现无实例,一并覆盖防漏):上下按钮与数值框同口径,
   不写 drop-down——它与上下按钮同占右列,写了只剩右下小钮被裁 */
QDateTimeEdit {
  padding-right: 24px;
  selection-background-color: @CHECKED@;
  selection-color: @TEXT@;
}
QDateTimeEdit::up-button {
  subcontrol-origin: border;
  subcontrol-position: top right;
  width: 18px;
  border-left: 1px solid @BORDER@;
  border-bottom: 1px solid @BORDER@;
  border-top-right-radius: 8px;
}
QDateTimeEdit::down-button {
  subcontrol-origin: border;
  subcontrol-position: bottom right;
  width: 18px;
  border-left: 1px solid @BORDER@;
  border-bottom-right-radius: 8px;
}
QDateTimeEdit::up-button:hover, QDateTimeEdit::down-button:hover {
  background-color: @BTN_HOVER@;
}
QDateTimeEdit::up-arrow {
  image: url(:/qss_icons/dark/rc/arrow_up@IND@.png);
  width: 10px; height: 10px;
}
QDateTimeEdit::down-arrow {
  image: url(:/qss_icons/dark/rc/arrow_down@IND@.png);
  width: 10px; height: 10px;
}
QDateTimeEdit QAbstractItemView {
  background-color: @MENU@;
  color: @TEXT@;
  selection-background-color: @CHECKED@;
  selection-color: @TEXT@;
  border: 1px solid @BORDER@;
  border-radius: 10px;
  outline: 0;
  padding: 4px;
}
/* 带菜单的工具/普通按钮(现无 setMenu 实例,工具栏溢出扩展钮走
   QMenu 已覆盖;此段防日后加菜单按钮时箭头/分隔钮回落原生方角) */
QToolButton::menu-button {
  border: none;
  border-left: 1px solid @BORDER@;
  border-top-right-radius: 8px;
  border-bottom-right-radius: 8px;
  width: 16px;
}
QToolButton::menu-button:hover { background-color: @BTN_HOVER@; }
QToolButton::menu-arrow, QToolButton::menu-indicator,
QPushButton::menu-indicator {
  image: url(:/toolbar-icons/down-arrow-@ARROW@.png);
  width: 10px; height: 10px;
}
QPushButton::menu-indicator {
  subcontrol-origin: padding;
  subcontrol-position: center right;
  right: 6px;
}
QAbstractScrollArea {
  background-color: @INPUT@;
  alternate-background-color: @ALT@;
  border: 1px solid @BORDER@;
  border-radius: 10px;
  padding: 4px;
}
/* 表头同属滚动区域子类,但它已在表格内边距之内,再加内边距会压扁表头行高 */
QHeaderView { padding: 0; }
QGroupBox {
  background: transparent;
  border: 1px solid @BORDER@;
  border-radius: 12px;
  margin-top: 10px;
  padding: 6px 8px 8px 8px;
}
QGroupBox::title {
  background: transparent;
  subcontrol-origin: margin;
  left: 10px;
  padding: 0 4px;
}
/* 页签面板本体透明透出所在卡面;pane 子控件不带 :selected 状态,
   写成 QTabWidget::pane:selected 是死规则(实测加与不加渲染一致) */
QTabWidget::pane {
  background: transparent;
  border: 1px solid @BORDER@;
  border-radius: 12px;
  top: -1px;
  padding: 4px;
}
/* 堆叠容器/分割器本体透明:上游底色/边框会在卡面上成暗块/暗线,
   块间间隙应露窗口底色 */
QStackedWidget { background: transparent; border: none; }
QSplitter { background: transparent; }
QDialogButtonBox { background: transparent; }
QTabBar::tab {
  background-color: @BTN@;
  border: 1px solid @BORDER@;
  border-top-left-radius: 8px;
  border-top-right-radius: 8px;
  padding: 4px 12px;
  margin-right: 2px;
}
QTabBar::tab:selected { background-color: @CHECKED@; border-color: @ACCENT@; }
QTabBar::tab:hover { background-color: @BTN_HOVER@; }
/* 页签放不下时的左右滚动按钮:紧凑圆角,不占页签宽 */
QTabBar::scroller { width: 36px; }
QTabBar QToolButton {
  background-color: @BTN@;
  border: 1px solid @BORDER@;
  border-radius: 6px;
  padding: 1px;
  margin: 1px 0;
}
QTabBar QToolButton:hover { background-color: @BTN_HOVER@; }
QTabBar QToolButton:disabled { color: @DISABLED@; }
/* 菜单下拉(主菜单/右键/子菜单全统一):项底透明只在悬停时上色,
   深色上游给每项写了与菜单底不同的面色,叠上项圆角后每项成一块
   圆角块叠块、选中成实心蓝块。左留图标/勾选列宽,右留快捷键与
   子菜单箭头位,快捷键由 Qt 按列对齐;选中用柔和选中色不用实心
   强调蓝,浅色选中深字浅底对比足够 */
QMenu {
  background-color: @MENU@;
  border: 1px solid @BORDER@;
  border-radius: 10px;
  padding: 6px;
}
QMenu::item {
  background-color: transparent;
  border: none;
  border-radius: 6px;
  margin: 1px 0;
  padding: 5px 30px 5px 34px;
}
QMenu::item:selected { background-color: @CHECKED@; }
QMenu::item:pressed { background-color: @BTN_PRESS@; }
QMenu::item:disabled { background-color: transparent; color: @DISABLED@; }
QMenu::icon { padding-left: 8px; width: 16px; height: 16px; }
QMenu::indicator { padding-left: 8px; width: 14px; height: 14px; }
/* 浅色 Fusion 未勾选不画框只留空列,借深色指示器图深浅统一有框 */
QMenu::indicator:non-exclusive:unchecked {
  image: url(:/qss_icons/dark/rc/checkbox_unchecked@IND@.png);
}
QMenu::indicator:non-exclusive:checked {
  image: url(:/qss_icons/dark/rc/checkbox_checked@IND@.png);
}
QMenu::indicator:non-exclusive:unchecked:disabled {
  image: url(:/qss_icons/dark/rc/checkbox_unchecked_disabled.png);
}
QMenu::indicator:non-exclusive:checked:disabled {
  image: url(:/qss_icons/dark/rc/checkbox_checked_disabled.png);
}
QMenu::indicator:exclusive:unchecked {
  image: url(:/qss_icons/dark/rc/radio_unchecked@IND@.png);
}
QMenu::indicator:exclusive:checked {
  image: url(:/qss_icons/dark/rc/radio_checked@IND@.png);
}
QMenu::right-arrow {
  image: url(:/qss_icons/dark/rc/arrow_right@IND@.png);
  margin-right: 6px; width: 12px; height: 12px;
}
QMenu::separator { height: 1px; background-color: @BORDER@; margin: 5px 10px; }
QMenuBar { spacing: 2px; padding: 2px 4px; }
/* 菜单栏条目不在此写规则:有 QMenuBar::item 规则时样式表样式接管
   条目绘制且图标/文字二选一,标题会消失;条目改由 MenuBarIconStyle
   代理样式按原口径(内边距 4px/10px、圆角 6px、选中柔和色)绘制 */
QToolTip {
  border: 1px solid @BORDER@;
  border-radius: 8px;
  padding: 4px 8px;
}
/* 停靠标题栏四角全圆:下沿同圆角,弧让出的三角区透出下方
   内容底色,与表头下沿同口径,不裁标题文字与按钮 */
QDockWidget::title {
  border: 1px solid @BORDER@;
  border-top-left-radius: 8px;
  border-top-right-radius: 8px;
  border-bottom-left-radius: 8px;
  border-bottom-right-radius: 8px;
  padding: 3px 8px;
}
QProgressBar {
  background: transparent;
  border: 1px solid @BORDER@;
  border-radius: 6px;
  text-align: center;
}
QProgressBar::chunk { background-color: @ACCENT@; border-radius: 5px; }
QScrollBar:vertical { background: transparent; width: 12px; margin: 2px; }
QScrollBar:horizontal { background: transparent; height: 12px; margin: 2px; }
QScrollBar::handle:vertical, QScrollBar::handle:horizontal {
  background-color: @HANDLE@;
  border-radius: 5px;
  min-height: 24px;
  min-width: 24px;
}
QScrollBar::handle:vertical:hover, QScrollBar::handle:horizontal:hover {
  background-color: @ACCENT@;
}
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
/* 面板标题/说明标签:只给起面板标题或说明框作用的标签统一圆角标题样式
   (setProperty panelTitle/panelNote),表单普通字段名标签保持纯文字 */
QLabel[panelTitle="true"] {
  background-color: @BTN@;
  border: 1px solid @BORDER@;
  border-radius: 8px;
  padding: 4px 10px;
  font-weight: bold;
}
QLabel[panelNote="true"] {
  background-color: @INPUT@;
  border: 1px solid @BORDER@;
  border-radius: 8px;
  padding: 5px 10px;
}
/* 插件图片区等自绘/图片画布外框 */
QLabel[canvasFrame="true"] {
  background-color: @INPUT@;
  border: 1px solid @BORDER@;
  border-radius: 10px;
  padding: 4px;
}
/* 列表条目选中态圆角只给 QListView(市场卡片):表格/树逐格圆角
   会把整行选中切成一节一节,且逐格圆角绘制拖慢表格重绘 */
QListView::item { border-radius: 6px; }
/* 表头两端与滚动区域同心:区域半径 10px,边框 1px 加内边距
   4px,表头内嵌 5px,同心半径只剩 5px。面色与圆角写在段上,
   表头本体透明:列宽总和小于视口时(拓扑映射表邻居列定宽、
   插件/市场表等),本体底色会把空区也填成一条灰带,右弧顶到
   垂直滚动条与外框被压住看着残缺;段面色则表头条在末列处
   收尾,空区透出内容底色与下方网格对齐。Qt 段半径不分上下
   角,首段左两角、末段右两角同为 5px,下沿同圆正合口径;
   横向滚动时首段弧随内容滚出,左沿是段面色直边不残缺。
   段边框:上下描边沿弧走,段间只留分隔线,首段左描边沿弧;
   水平/垂直伪状态写全,压过深色上游同名段规则的边框 */
QHeaderView {
  background-color: transparent;
  border: none;
}
QHeaderView::section {
  background-color: @HEADER@;
  border: none;
  border-top: 1px solid @BORDER@;
  border-bottom: 1px solid @BORDER@;
}
QHeaderView::section:horizontal {
  border-left: 1px solid @HEADER_SEP@;
}
QHeaderView::section:horizontal:first,
QHeaderView::section:horizontal:only-one {
  border-left: 1px solid @BORDER@;
  border-top-left-radius: 5px;
  border-bottom-left-radius: 5px;
}
QHeaderView::section:horizontal:last,
QHeaderView::section:horizontal:only-one {
  border-right: 1px solid @BORDER@;
  border-top-right-radius: 5px;
  border-bottom-right-radius: 5px;
}
QHeaderView::section:vertical {
  border-left: 1px solid @BORDER@;
  border-right: 1px solid @BORDER@;
  border-top: 1px solid @HEADER_SEP@;
}
QHeaderView::section:vertical:first,
QHeaderView::section:vertical:only-one {
  border-top: 1px solid @BORDER@;
  border-top-left-radius: 5px;
  border-top-right-radius: 5px;
}
QHeaderView::section:vertical:last,
QHeaderView::section:vertical:only-one {
  border-bottom: 1px solid @BORDER@;
  border-bottom-left-radius: 5px;
  border-bottom-right-radius: 5px;
}
/* 表格左上角按钮(垂直表头可见时)同表头面色圆角,不露方角 */
QTableCornerButton::section {
  background-color: @HEADER@;
  border: none;
  border-radius: 5px;
}
/* 表头排序箭头与下拉箭头同图同档,深浅都看得见 */
QHeaderView::down-arrow {
  image: url(:/qss_icons/dark/rc/arrow_down@IND@.png);
  width: 10px; height: 10px;
}
QHeaderView::up-arrow {
  image: url(:/qss_icons/dark/rc/arrow_up@IND@.png);
  width: 10px; height: 10px;
}
/* 本体透明清扫:深色上游 QWidget/QLabel/QCheckBox/QRadioButton/
   QSlider 等给本体写窗口底色,在卡面/分组框上成一条更暗的黑带
   (HUD 设置卡复选行、透明度滑杆与齿轮图标标签实测);一律透出
   所在面色。禁用伪状态特异性更高,须同写,否则禁用时黑带回来。
   带 panelTitle/panelNote/canvasFrame 属性的标签规则特异性更高,
   不受此行影响 */
QLabel, QLabel:disabled,
QCheckBox, QCheckBox:disabled,
QRadioButton, QRadioButton:disabled,
QSlider, QSlider:disabled, QDial { background: transparent; }
/* 属性标签底色须在禁用态重申:QLabel:disabled 与属性选择器特异性同为
   (0,1,1),靠后写者胜,不重申则面板整体置灰时标签丢底色 */
QLabel[panelTitle="true"]:disabled { background-color: @BTN@; }
QLabel[panelNote="true"]:disabled { background-color: @INPUT@; }
QLabel[canvasFrame="true"]:disabled { background-color: @INPUT@; }
/* 滑杆轨道/已填段/把手随主题变量走(深色与上游同档,浅色此前
   回落 Fusion 原生与圆角面不搭);本体透明只透轨道上下空白 */
QSlider::groove:horizontal {
  background: @BORDER@; border: none; height: 4px; border-radius: 2px;
}
QSlider::groove:vertical {
  background: @BORDER@; border: none; width: 4px; border-radius: 2px;
}
QSlider::sub-page:horizontal {
  background: @ACCENT@; border: none; height: 4px; border-radius: 2px;
}
QSlider::add-page:vertical {
  background: @ACCENT@; border: none; width: 4px; border-radius: 2px;
}
QSlider::add-page:horizontal {
  background: @BORDER@; border: none; height: 4px; border-radius: 2px;
}
QSlider::sub-page:vertical {
  background: @BORDER@; border: none; width: 4px; border-radius: 2px;
}
QSlider::sub-page:horizontal:disabled,
QSlider::add-page:vertical:disabled { background: @DISABLED@; }
QSlider::handle:horizontal {
  background: @DISABLED@; border: 1px solid @BORDER@;
  width: 8px; height: 8px; margin: -8px 0; border-radius: 4px;
}
QSlider::handle:vertical {
  background: @DISABLED@; border: 1px solid @BORDER@;
  width: 8px; height: 8px; margin: 0 -8px; border-radius: 4px;
}
QSlider::handle:hover { background: @ACCENT@; border-color: @ACCENT@; }
QSlider::handle:disabled { background: @BORDER@; }
/* 复选/单选指示器:浅色 Fusion 未勾选白底白框不可见(白卡上只剩
   文字),与菜单指示器同口径借深色指示器图,@IND@ 浅色取 _pressed
   深一档保对比;深色与上游同图,只抬半径 */
QCheckBox::indicator { border-radius: 4px; width: 14px; height: 14px; }
QCheckBox::indicator:unchecked {
  image: url(:/qss_icons/dark/rc/checkbox_unchecked@IND@.png);
}
QCheckBox::indicator:checked {
  image: url(:/qss_icons/dark/rc/checkbox_checked@IND@.png);
}
QCheckBox::indicator:indeterminate {
  image: url(:/qss_icons/dark/rc/checkbox_indeterminate@IND@.png);
}
QCheckBox::indicator:unchecked:disabled {
  image: url(:/qss_icons/dark/rc/checkbox_unchecked_disabled.png);
}
QCheckBox::indicator:checked:disabled {
  image: url(:/qss_icons/dark/rc/checkbox_checked_disabled.png);
}
QCheckBox::indicator:indeterminate:disabled {
  image: url(:/qss_icons/dark/rc/checkbox_indeterminate_disabled.png);
}
QRadioButton::indicator { border-radius: 7px; width: 14px; height: 14px; }
QRadioButton::indicator:unchecked {
  image: url(:/qss_icons/dark/rc/radio_unchecked@IND@.png);
}
QRadioButton::indicator:checked {
  image: url(:/qss_icons/dark/rc/radio_checked@IND@.png);
}
QRadioButton::indicator:unchecked:disabled {
  image: url(:/qss_icons/dark/rc/radio_unchecked_disabled.png);
}
QRadioButton::indicator:checked:disabled {
  image: url(:/qss_icons/dark/rc/radio_checked_disabled.png);
}
/* 分割条把手圆角细条:把手区即块间间隙。实测坑:样式 margin 沿分割
   轴分量叠加进把手分配尺寸,且 :horizontal/:vertical 伪状态与分割
   方向对应关系不可靠(左右分割匹配 :vertical,上下分割也只认
   :vertical),分方向写 margin 必有一向撑宽(曾实际间隙 28px,字节
   视图左侧间隔过宽)。故统一 margin 3px,把手宽设 2px,两方向块间
   总间隙都是 8px 与其它块间隙一致,细条居中,把手几何宽 10px
   拖动热区可用 */
QSplitter::handle { background-color: @BORDER@; border-radius: 3px; margin: 3px; }
/* 深色上游把手带 padding 与方向宽高,伪状态特异性高于上行,会把
   间隙撑到 10px;两方向同写压回(伪状态与分割方向对应不可靠) */
QSplitter::handle:horizontal, QSplitter::handle:vertical {
  width: 2px; height: 2px; padding: 0; margin: 3px; image: none;
}
/* 方块圆角布局:各大面板装进圆角方块容器,块间留间隙露窗口底色,
   块底色与窗口底色拉开一档层次;块内内边距由布局给(8px),
   内容不贴圆角不被裁切。半径与容器档一致 12px */
QMainWindow, QDialog { background-color: @WINDOW@; }
QFrame[cardPane="true"] {
  background-color: @CARD@;
  border: 1px solid @BORDER@;
  border-radius: 12px;
}
/* 块内标题:已在圆角块内,只加粗不另套框,避免框中框 */
QLabel[cardTitle="true"] { background: transparent; font-weight: bold; padding: 2px 4px; }
/* 拓扑 HUD 设置弹出卡片:底色边框圆角随深/浅主题变量走;卡片本体
   不设自带样式表,否则切 Qlementine 主题后调色板冻结旧主题白底。
   Qlementine 时全局 QSS 清空,卡片由其样式按 StyledPanel 自绘 */
QFrame#hudControlCard {
  background-color: @CARD@;
  border: 1px solid @BORDER@;
  border-radius: 12px;
}
/* 三条横带本身是原生横带不圆,只去状态栏条目方框边 */
QStatusBar::item { border: none; }
QToolBar { border: none; spacing: 4px; padding: 2px 4px; }
)QSS");
    const auto sub = [&qss](const char* token, const char* value) {
        qss.replace(QLatin1String(token), QLatin1String(value));
    };
    if (dark) {
        qss.replace(QLatin1String("@BORDER@"), card_border(true).name());
        sub("@BTN@", "#37414F");
        sub("@BTN_HOVER@", "#424F61"); sub("@BTN_PRESS@", "#2E3844");
        qss.replace(QLatin1String("@CHECKED@"), checked_bg(true).name());
        sub("@INPUT@", "#1E2A36");
        sub("@MENU@", "#26313F");      sub("@ACCENT@", "#1A72BB");
        sub("@PRIMARY_HOVER@", "#1E78BC"); sub("@PRIMARY_PRESS@", "#12527F");
        sub("@HANDLE@", "#455364");   sub("@ALT@", "#1E2A36");
        sub("@WINDOW@", "#19232D");
        qss.replace(QLatin1String("@CARD@"), card_bg(true).name());
        sub("@HEADER@", "#455364");   sub("@HEADER_SEP@", "#19232D");
        sub("@DISABLED@", "#788D9C"); sub("@IND@", ""); sub("@ARROW@", "dark");
        sub("@TEXT@", "#DFE1E2");
    } else {
        qss.replace(QLatin1String("@BORDER@"), card_border(false).name());
        sub("@BTN@", "#FFFFFF");
        sub("@BTN_HOVER@", "#EEF3F9"); sub("@BTN_PRESS@", "#E1EBF5");
        qss.replace(QLatin1String("@CHECKED@"), checked_bg(false).name());
        sub("@INPUT@", "#FFFFFF");
        sub("@MENU@", "#FFFFFF");      sub("@ACCENT@", "#3D6F9F");
        sub("@PRIMARY_HOVER@", "#35648F"); sub("@PRIMARY_PRESS@", "#2A5073");
        sub("@HANDLE@", "#C3CAD3");   sub("@ALT@", "#F7F8FA");
        sub("@WINDOW@", "#ECEEF1");
        qss.replace(QLatin1String("@CARD@"), card_bg(false).name());
        sub("@HEADER@", "#F0F0F0");   sub("@HEADER_SEP@", "#D6DAE0");
        sub("@DISABLED@", "#9AA3AD"); sub("@IND@", "_pressed"); sub("@ARROW@", "light");
        sub("@TEXT@", "#202020");
    }
    return qss;
}

/// @brief 浅色调色板(对应旧浅色 QSS 观感,但作用于所有控件的统一底色)
QPalette light_palette() {
    const QColor window(0xf0, 0xf0, 0xf0);
    const QColor text(0x20, 0x20, 0x20);
    QPalette p;
    p.setColor(QPalette::Window,          window);
    p.setColor(QPalette::WindowText,      text);
    p.setColor(QPalette::Base,            Qt::white);
    p.setColor(QPalette::AlternateBase,   QColor(0xf7, 0xf7, 0xf7));
    p.setColor(QPalette::ToolTipBase,     Qt::white);
    p.setColor(QPalette::ToolTipText,     text);
    p.setColor(QPalette::Text,            text);
    p.setColor(QPalette::Button,          window);
    p.setColor(QPalette::ButtonText,      text);
    p.setColor(QPalette::BrightText,      Qt::red);
    p.setColor(QPalette::Highlight,       QColor(0x3d, 0x6f, 0x9f));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link,            QColor(0x3d, 0x6f, 0x9f));
    p.setColor(QPalette::PlaceholderText, QColor(0x80, 0x80, 0x80));
    p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x90, 0x90, 0x90));
    p.setColor(QPalette::Disabled, QPalette::Text,       QColor(0x90, 0x90, 0x90));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x90, 0x90, 0x90));
    return p;
}

/// @brief 暗色调色板(与 QDarkStyleSheet qss 同色系 #19232D,兜底其未覆盖的控件)
QPalette dark_palette() {
    const QColor window(0x19, 0x23, 0x2D);   // #19232D 同 qss QWidget 背景
    const QColor button(0x37, 0x41, 0x4F);   // #37414F 同 qss 按钮面
    const QColor borderish = card_border(true);
    const QColor text(0xDF, 0xE1, 0xE2);     // #DFE1E2 同 qss 前景
    const QColor disabled(0x78, 0x8D, 0x9C); // #788D9C
    const QColor highlight = checked_bg(true);
    QPalette p;
    p.setColor(QPalette::Window,          window);
    p.setColor(QPalette::WindowText,      text);
    p.setColor(QPalette::Base,            window);
    p.setColor(QPalette::AlternateBase,   window);
    p.setColor(QPalette::ToolTipBase,     window);
    p.setColor(QPalette::ToolTipText,     text);
    p.setColor(QPalette::Text,            text);
    p.setColor(QPalette::Button,          button);
    p.setColor(QPalette::ButtonText,      text);
    p.setColor(QPalette::BrightText,      Qt::red);
    p.setColor(QPalette::Highlight,       highlight);
    p.setColor(QPalette::HighlightedText, text);
    p.setColor(QPalette::Link,            QColor(0x1A, 0x72, 0xBB));
    p.setColor(QPalette::PlaceholderText, disabled);
    p.setColor(QPalette::Mid,             borderish);
    p.setColor(QPalette::Disabled, QPalette::WindowText, disabled);
    p.setColor(QPalette::Disabled, QPalette::Text,       disabled);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, disabled);
    p.setColor(QPalette::Disabled, QPalette::Highlight,  disabled);
    return p;
}

/// @brief 读深色 QSS(资源)并追加本地修正,失败返回空
/// @details 上游文件保持原样;仅运行时做两处收窄——剔除三条
///          QMenuBar::item 规则,并把 QWidget::item:selected/hover
///          两条通用条目规则收窄为 QAbstractItemView::item(原意即
///          条目视图选中/悬停底色):有任一规则匹配菜单栏条目时样式表
///          样式接管条目绘制且图标/文字二选一,菜单挂图标后标题消失
///          (激活/悬停态实测),条目改由 MenuBarIconStyle 绘制。
///          QMenuBar 本体规则(底色/边框)保留,不影响条目委托。
QString dark_qss() {
    QFile f(QStringLiteral(":/qdarkstyle/dark/darkstyle.qss"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QString qss = QString::fromUtf8(f.readAll());
    qss.remove(QRegularExpression(
        QStringLiteral(R"(QMenuBar::item[^{]*\{[^}]*\})")));
    qss.replace(QStringLiteral("QWidget::item:"),
                QStringLiteral("QAbstractItemView::item:"));
    return qss + QLatin1String(kDarkExtraQss);
}

}  // namespace

namespace theme {

/// @brief 当前系统深浅色(dark/light);QStyleHints 不可用时回落 light
QString resolve_auto() {
    if (QGuiApplication::styleHints() &&
        QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark)
        return QStringLiteral("dark");
    return QStringLiteral("light");
}

bool is_dark(const QString& name) {
    if (name == QLatin1String("dark")
        || name == QLatin1String("qlementine-dark"))
        return true;
    if (name == QLatin1String("light")
        || name == QLatin1String("qlementine-light"))
        return false;
    return resolve_auto() == QLatin1String("dark");  // auto 与未知值
}

void apply(const QString& name) {
    const QString n = (name == QLatin1String("auto")) ? resolve_auto() : name;

    QApplication* app = qApp;
    const bool qlementine_dark = n == QLatin1String("qlementine-dark");
    const bool qlementine_light = n == QLatin1String("qlementine-light");
    // Qlementine 会把应用字体换成 Inter;其 unpolish 恢复曾实测不生效
    // (切回深色仍是 Inter),故进入前记下原字体、
    // 切回非 Qlementine 主题时显式恢复。
    static std::optional<QFont> pre_qlementine_font;
    if (qlementine_dark || qlementine_light) {
        if (!pre_qlementine_font) pre_qlementine_font = app->font();
        // Qlementine:自带绘制/调色板/字体,全局 QSS 必须清空,否则
        // QStyleSheetStyle 叠在外面会把它的圆角与配色逐项盖掉。
        // 菜单栏图标+标题并排由 QlementineStyle 子类重写,不外包代理
        // (代理层会挡住其内部 qobject_cast 自判,下拉弹层等失效),
        // 选中底取主题 neutralColorHovered;AutoIconColor::None 不给
        // 图标染色,保工具栏/菜单彩色多色图标原色。setTheme 触发其
        // triggerCompleteRepaint,调色板与应用字体随主题落地。
        const oclero::qlementine::Theme qtheme =
            qlementine_dark ? oclero::qlementine::Theme::makeDark()
                            : oclero::qlementine::Theme::makeLight();
        auto* style = new QlementineMenuBarStyle(qtheme.neutralColorHovered);
        style->setAutoIconColor(oclero::qlementine::AutoIconColor::None);
        app->setStyleSheet(QString());
        app->setStyle(style);
        style->setTheme(qtheme);
        const QPalette palette = style->standardPalette();
        app->setPalette(palette);
        topo_anim::set_hud_card_colors(palette.color(QPalette::Base),
                                       palette.color(QPalette::Mid));
        return;
    }

    // 统一 Fusion 基础风格(深/浅均按 Fusion 设计,保证两态一致);
    // 外包菜单栏条目代理样式(图标+标题并排,选中底同 @CHECKED@),
    // 须在 setStyleSheet 前安装,样式表样式才以它为基础样式委托条目
    const bool light = n == QLatin1String("light");
    app->setStyle(new MenuBarIconStyle(
        QStyleFactory::create(QStringLiteral("Fusion")),
        checked_bg(!light)));
    if (pre_qlementine_font) {
        app->setFont(*pre_qlementine_font);
        pre_qlementine_font.reset();
    }

    if (light) {
        // 浅色:调色板统一底色 + 现代圆角覆盖层(不写死控件底色)
        topo_anim::set_hud_card_colors(card_bg(false), card_border(false));
        app->setPalette(light_palette());
        app->setStyleSheet(modern_rounded_qss(false));
        return;
    }
    // 深色:QDarkStyleSheet + 暗色调色板(兜底 qss 未覆盖的控件底色)
    topo_anim::set_hud_card_colors(card_bg(true), card_border(true));
    app->setPalette(dark_palette());
    const QString qss = dark_qss();
    if (qss.isEmpty()) {
        app->setStyleSheet(modern_rounded_qss(true));  // 资源缺失:palette+圆角兜底
        return;
    }
    app->setStyleSheet(qss + modern_rounded_qss(true));
}

}  // namespace theme
