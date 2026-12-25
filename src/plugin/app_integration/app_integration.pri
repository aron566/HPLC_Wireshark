# app_integration.pri: 主界面插件功能面板(3A 单实例)
# 面板数据全部经 PluginManager IPC 来自插件 host 进程;主进程不再
# 编入 JS/Lua/Native 后端、不再载入第二份插件(native .so 只进 host)。

INCLUDEPATH += $$PWD/../manager $$PWD/../common $$PWD/../ipc $$PWD \
               $$PWD/../../common $$PWD/../../protocol
DEPENDPATH  += $$PWD/../manager $$PWD/../common $$PWD/../ipc $$PWD \
               $$PWD/../../common $$PWD/../../protocol

HEADERS += \
    $$PWD/plugin_panels.h

SOURCES += \
    $$PWD/plugin_panels.cpp
