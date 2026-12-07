# A-1 MsduInfo feed 回归探针(见 msdu_feed_probe.cpp 头注释)。
# 建议以 ASan 构建运行: qmake CONFIG+=sanitizer CONFIG+=sanitize_address
QT       += core gui widgets network serialport
CONFIG   += c++17 console
CONFIG   -= app_bundle
TARGET    = msdu_feed_probe
TEMPLATE  = app

REPO = $$PWD/../../..
INCLUDEPATH += $$REPO/src $$REPO/src/app $$REPO/src/common $$REPO/src/io $$REPO/src/plugin $$REPO/src/protocol $$REPO/src/protocol/common $$REPO/3rdparty/qslog
include($$REPO/3rdparty/qslog/QsLog.pri)
include($$REPO/src/protocol/protocol.pri)
include($$REPO/src/plugin/plugin.pri)

SOURCES += msdu_feed_probe.cpp \
           $$REPO/src/app/framedispatcher.cpp \
           $$REPO/src/io/serialreader.cpp \
           $$REPO/src/common/i18n.cpp
HEADERS += $$REPO/src/app/framedispatcher.h \
           $$REPO/src/io/serialreader.h
