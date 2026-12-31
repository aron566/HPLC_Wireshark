# qlementine.pri - Qlementine 1.6.0(MIT,见 LICENSE 与 README.vendor.md)
# 上游 oclero/qlementine 的 Qt Widgets 现代风格库,静态编入主程序与探针,
# 供界面主题 qlementine-dark / qlementine-light 使用(src/app/theme.cpp)。
# 源文件清单与上游 lib/CMakeLists.txt 的 SOURCES/HEADERS 一致(不含
# QlementineStylePlugin 风格插件,本工程直接实例化 QlementineStyle);
# 平台后端按上游条件:win32 用 WinWindowBackend,mac 用 MacWindowBackend
# (.mm,Objective-C++),其余 unix 用 Linux 后端。Linux 上游另可选
# DBus/XCB(QLEMENTINE_WITH_DBUS/QLEMENTINE_WITH_XCB),此处不启用:
# 系统强调色/窗口按钮布局走无 DBus 回落,不新增运行时依赖。
# 导出头 include/oclero/qlementine/qlementine_export.h 为本地按静态库
# 生成的等价件(QLEMENTINE_STATIC_DEFINE 口径,宏为空),上游由 CMake
# GenerateExportHeader 产出,不在上游源码树内。

QT += svg

INCLUDEPATH += $$PWD/include $$PWD/src

HEADERS += \
    $$PWD/include/oclero/qlementine/animation/WidgetAnimation.hpp \
    $$PWD/include/oclero/qlementine/animation/WidgetAnimationManager.hpp \
    $$PWD/include/oclero/qlementine/animation/WidgetAnimator.hpp \
    $$PWD/include/oclero/qlementine/Common.hpp \
    $$PWD/include/oclero/qlementine/resources/ResourceInitialization.hpp \
    $$PWD/include/oclero/qlementine/style/Delegates.hpp \
    $$PWD/include/oclero/qlementine/style/QlementineStyle.hpp \
    $$PWD/include/oclero/qlementine/style/QlementineStyleOption.hpp \
    $$PWD/include/oclero/qlementine/style/Theme.hpp \
    $$PWD/include/oclero/qlementine/style/ThemeManager.hpp \
    $$PWD/include/oclero/qlementine/tools/ThemeEditor.hpp \
    $$PWD/include/oclero/qlementine/utils/BadgeUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/BlurUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/ColorUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/DropShadowUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/FontUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/GeometryUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/IconUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/ImageUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/LayoutUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/MenuUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/PrimitiveUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/RadiusesF.hpp \
    $$PWD/include/oclero/qlementine/utils/StateUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/StyleUtils.hpp \
    $$PWD/include/oclero/qlementine/utils/WidgetUtils.hpp \
    $$PWD/include/oclero/qlementine/widgets/AboutDialog.hpp \
    $$PWD/include/oclero/qlementine/widgets/AbstractItemListWidget.hpp \
    $$PWD/include/oclero/qlementine/widgets/Action.hpp \
    $$PWD/include/oclero/qlementine/widgets/ActionButton.hpp \
    $$PWD/include/oclero/qlementine/widgets/ColorButton.hpp \
    $$PWD/include/oclero/qlementine/widgets/ColorEditor.hpp \
    $$PWD/include/oclero/qlementine/widgets/CommandLinkButton.hpp \
    $$PWD/include/oclero/qlementine/widgets/EmptyState.hpp \
    $$PWD/include/oclero/qlementine/widgets/Expander.hpp \
    $$PWD/include/oclero/qlementine/widgets/FlowLayout.hpp \
    $$PWD/include/oclero/qlementine/widgets/GroupBox.hpp \
    $$PWD/include/oclero/qlementine/widgets/IconSelector.hpp \
    $$PWD/include/oclero/qlementine/widgets/IconWidget.hpp \
    $$PWD/include/oclero/qlementine/widgets/Label.hpp \
    $$PWD/include/oclero/qlementine/widgets/LineEdit.hpp \
    $$PWD/include/oclero/qlementine/widgets/LoadingRing.hpp \
    $$PWD/include/oclero/qlementine/widgets/LoadingSpinner.hpp \
    $$PWD/include/oclero/qlementine/widgets/Menu.hpp \
    $$PWD/include/oclero/qlementine/widgets/NavigationBar.hpp \
    $$PWD/include/oclero/qlementine/widgets/NavigationSidebar.hpp \
    $$PWD/include/oclero/qlementine/widgets/NavigationView.hpp \
    $$PWD/include/oclero/qlementine/widgets/NotificationBadge.hpp \
    $$PWD/include/oclero/qlementine/widgets/PageDots.hpp \
    $$PWD/include/oclero/qlementine/widgets/PillButton.hpp \
    $$PWD/include/oclero/qlementine/widgets/PlainTextEdit.hpp \
    $$PWD/include/oclero/qlementine/widgets/Popover.hpp \
    $$PWD/include/oclero/qlementine/widgets/PopoverButton.hpp \
    $$PWD/include/oclero/qlementine/widgets/RankingControl.hpp \
    $$PWD/include/oclero/qlementine/widgets/RoundedFocusFrame.hpp \
    $$PWD/include/oclero/qlementine/widgets/SegmentedControl.hpp \
    $$PWD/include/oclero/qlementine/widgets/Sheet.hpp \
    $$PWD/include/oclero/qlementine/widgets/StatusBadgeWidget.hpp \
    $$PWD/include/oclero/qlementine/widgets/Switch.hpp \
    $$PWD/include/oclero/qlementine/widgets/TitleBar.hpp \
    $$PWD/include/oclero/qlementine/widgets/UnifiedWindow.hpp \
    $$PWD/include/oclero/qlementine/qlementine_export.h \
    $$PWD/include/oclero/qlementine.hpp \
    $$PWD/src/style/eventFilters/ComboboxItemViewFilter.hpp \
    $$PWD/src/style/eventFilters/CommandLinkButtonEventFilter.hpp \
    $$PWD/src/style/eventFilters/DestructionEventFilter.hpp \
    $$PWD/src/style/eventFilters/LineEditButtonEventFilter.hpp \
    $$PWD/src/style/eventFilters/LineEditMenuEventFilter.hpp \
    $$PWD/src/style/eventFilters/MenuEventFilter.hpp \
    $$PWD/src/style/eventFilters/MouseWheelBlockerEventFilter.hpp \
    $$PWD/src/style/eventFilters/TabBarEventFilter.hpp \
    $$PWD/src/style/eventFilters/TextEditEventFilter.hpp \
    $$PWD/src/style/eventFilters/WidgetWithFocusFrameEventFilter.hpp \
    $$PWD/src/style/EventFilters.hpp \
    $$PWD/src/style/PolishedWidgetRegistry.hpp \
    $$PWD/src/style/PolishUtils.hpp \
    $$PWD/src/utils/window/WindowBackend.hpp \
    $$PWD/src/widgets/TitleBarRenderer.hpp \
    $$PWD/src/utils/SystemAccentColor.hpp

SOURCES += \
    $$PWD/src/animation/WidgetAnimationManager.cpp \
    $$PWD/src/animation/WidgetAnimator.cpp \
    $$PWD/src/resources/ResourceInitialization.cpp \
    $$PWD/src/style/Delegates.cpp \
    $$PWD/src/style/EventFilters.cpp \
    $$PWD/src/style/PolishedWidgetRegistry.cpp \
    $$PWD/src/style/PolishUtils.cpp \
    $$PWD/src/style/QlementineStyle.cpp \
    $$PWD/src/style/Theme.cpp \
    $$PWD/src/style/ThemeManager.cpp \
    $$PWD/src/tools/ThemeEditor.cpp \
    $$PWD/src/utils/BadgeUtils.cpp \
    $$PWD/src/utils/ColorUtils.cpp \
    $$PWD/src/utils/DropShadowUtils.cpp \
    $$PWD/src/utils/FontUtils.cpp \
    $$PWD/src/utils/GeometryUtils.cpp \
    $$PWD/src/utils/IconUtils.cpp \
    $$PWD/src/utils/ImageUtils.cpp \
    $$PWD/src/utils/LayoutUtils.cpp \
    $$PWD/src/utils/MenuUtils.cpp \
    $$PWD/src/utils/PrimitiveUtils.cpp \
    $$PWD/src/utils/RadiusesF.cpp \
    $$PWD/src/utils/StateUtils.cpp \
    $$PWD/src/utils/StyleUtils.cpp \
    $$PWD/src/utils/WidgetUtils.cpp \
    $$PWD/src/utils/window/WindowBackend.cpp \
    $$PWD/src/widgets/AboutDialog.cpp \
    $$PWD/src/widgets/AbstractItemListWidget.cpp \
    $$PWD/src/widgets/Action.cpp \
    $$PWD/src/widgets/ActionButton.cpp \
    $$PWD/src/widgets/AdwaitaTitleBarRenderer.cpp \
    $$PWD/src/widgets/ColorButton.cpp \
    $$PWD/src/widgets/ColorEditor.cpp \
    $$PWD/src/widgets/CommandLinkButton.cpp \
    $$PWD/src/widgets/EmptyState.cpp \
    $$PWD/src/widgets/Expander.cpp \
    $$PWD/src/widgets/FlowLayout.cpp \
    $$PWD/src/widgets/GroupBox.cpp \
    $$PWD/src/widgets/IconSelector.cpp \
    $$PWD/src/widgets/IconWidget.cpp \
    $$PWD/src/widgets/Label.cpp \
    $$PWD/src/widgets/LineEdit.cpp \
    $$PWD/src/widgets/LoadingRing.cpp \
    $$PWD/src/widgets/LoadingSpinner.cpp \
    $$PWD/src/widgets/Menu.cpp \
    $$PWD/src/widgets/NavigationBar.cpp \
    $$PWD/src/widgets/NavigationSidebar.cpp \
    $$PWD/src/widgets/NavigationView.cpp \
    $$PWD/src/widgets/NotificationBadge.cpp \
    $$PWD/src/widgets/PageDots.cpp \
    $$PWD/src/widgets/PillButton.cpp \
    $$PWD/src/widgets/PlainTextEdit.cpp \
    $$PWD/src/widgets/Popover.cpp \
    $$PWD/src/widgets/PopoverButton.cpp \
    $$PWD/src/widgets/QlementineTitleBarRenderer.cpp \
    $$PWD/src/widgets/RankingControl.cpp \
    $$PWD/src/widgets/RoundedFocusFrame.cpp \
    $$PWD/src/widgets/SegmentedControl.cpp \
    $$PWD/src/widgets/Sheet.cpp \
    $$PWD/src/widgets/StatusBadgeWidget.cpp \
    $$PWD/src/widgets/Switch.cpp \
    $$PWD/src/widgets/TitleBar.cpp \
    $$PWD/src/widgets/UnifiedWindow.cpp

# 平台后端(与上游 CMake 条件一致)
win32 {
    SOURCES += $$PWD/src/utils/window/WinWindowBackend.cpp \
               $$PWD/src/utils/SystemAccentColor.cpp
    LIBS += -ldwmapi -luser32 -lshell32 -ladvapi32
} else:macx {
    OBJECTIVE_SOURCES += $$PWD/src/utils/window/MacWindowBackend.mm \
                         $$PWD/src/utils/SystemAccentColor.mm
    LIBS += -framework AppKit
    QMAKE_CXXFLAGS += -fobjc-arc
} else:unix {
    SOURCES += $$PWD/src/utils/window/LinuxButtonLayout.cpp \
               $$PWD/src/utils/window/LinuxWindowBackend.cpp \
               $$PWD/src/utils/SystemAccentColor.cpp
    HEADERS += $$PWD/src/utils/window/LinuxButtonLayout.hpp
}

RESOURCES += $$PWD/resources/qlementine.qrc \
             $$PWD/resources/qlementine_font_inter.qrc \
             $$PWD/resources/qlementine_font_roboto.qrc

OTHER_FILES += $$PWD/LICENSE \
               $$PWD/README.vendor.md
