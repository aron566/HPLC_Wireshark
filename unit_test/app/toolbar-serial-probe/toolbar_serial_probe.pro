# 工具栏彩色字体图标 + 串口拔插差集/防抖 + 主题控件面探针
# 真实接线:MCP/报文封装菜单直接链真实启动器源码实例化断言;
# 主窗口/市场/插件面板太重不实例化,靠 BPLC_REPO_DIR 读真实源码
# 断言图标/主按钮接线行存在(漏挂即红),其余控件为主题渲染复刻。
QT += core gui widgets network
CONFIG += c++17 console
CONFIG -= app_bundle
TARGET = toolbar_serial_probe
TEMPLATE = app

REPO = $$PWD/../../..
DEFINES += BPLC_REPO_DIR=\\\"$$REPO\\\"
INCLUDEPATH += $$REPO/src/app $$REPO/src/common $$REPO/src/protocol $$REPO/src/topo
HEADERS += $$REPO/src/app/app_theme.h \
           $$REPO/src/app/toolbaricons.h \
           $$REPO/src/app/serialwatch.h \
           $$REPO/src/app/mcp_launcher.h \
           $$REPO/src/app/frame_wrap_launcher.h \
           $$REPO/src/protocol/statistics.h
SOURCES += main.cpp \
           $$REPO/src/app/app_theme.cpp \
           $$REPO/src/app/toolbaricons.cpp \
           $$REPO/src/app/mcp_launcher.cpp \
           $$REPO/src/app/frame_wrap_launcher.cpp \
           $$REPO/src/common/i18n.cpp \
           $$REPO/src/protocol/statistics.cpp
RESOURCES += $$REPO/src/app/toolbaricons.qrc \
             $$REPO/src/app/qdarkstyle/darkstyle.qrc
# Qlementine 主题(qlementine-dark/light)与主程序同走 3rdparty pri
include($$REPO/3rdparty/qlementine/qlementine.pri)
