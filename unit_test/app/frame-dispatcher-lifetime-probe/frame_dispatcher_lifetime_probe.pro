# FrameDispatcher 生命周期回归(77b89dc):shutdown() 提前 quit 线程后再析构,
# 旧实现 worker 已被 deleteLater、析构再调 request_stop 即释放后使用。
# 建议以 ASan 构建运行: qmake CONFIG+=sanitizer CONFIG+=sanitize_address
QT       += core gui widgets serialport
CONFIG   += c++17 console
CONFIG   -= app_bundle
TARGET    = frame_dispatcher_lifetime_probe
TEMPLATE  = app

REPO = $$PWD/../../..
INCLUDEPATH += $$REPO/src $$REPO/src/app $$REPO/src/common $$REPO/src/io $$REPO/src/protocol $$REPO/src/protocol/common $$REPO/src/topo $$REPO/3rdparty/qslog
include($$REPO/3rdparty/qslog/QsLog.pri)
include($$REPO/src/protocol/protocol.pri)
# A-1: framedispatcher.cpp 现调 PluginManager(须编 plugin_manager.cpp 及
# 其依赖,并找 plugin_manager.h/plugin_ipc.h):复用 plugin.pri(与
# msdu-feed-probe 同做法,后者编同一 framedispatcher.cpp)。
include($$REPO/src/plugin/plugin.pri)

SOURCES += frame_dispatcher_lifetime_probe.cpp \
           $$REPO/src/app/framedispatcher.cpp \
           $$REPO/src/common/i18n.cpp
HEADERS += $$REPO/src/app/framedispatcher.h
