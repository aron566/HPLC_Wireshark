QT += core gui widgets serialport
CONFIG += c++17 console
CONFIG -= app_bundle
TARGET = dlgshot
TEMPLATE = app

INCLUDEPATH += ../../../src \
               ../../../src/app \
               ../../../src/common \
               ../../../src/io \
               ../../../src/protocol \
               ../../../src/protocol/common \
               ../../../src/topo

# commconfigdialog 依赖:ReaderConfig(bplcframe.h)/i18n/appconfig/theme;
# 协议注册表只取声明,空注册表桩在 dlgshot.cpp(截图工具不链协议实现)
SOURCES += dlgshot.cpp \
           ../../../src/app/commconfigdialog.cpp \
           ../../../src/app/app_theme.cpp \
           ../../../src/app/toolbaricons.cpp \
           ../../../src/common/i18n.cpp

HEADERS += ../../../src/app/commconfigdialog.h \
           ../../../src/app/toolbaricons.h

RESOURCES += ../../../src/app/qdarkstyle/darkstyle.qrc \
             ../../../src/app/toolbaricons.qrc

# app_theme.cpp 含 Qlementine 主题,与主程序同走 3rdparty 独立 pri
include(../../../3rdparty/qlementine/qlementine.pri)
