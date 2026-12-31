QT += core gui widgets
CONFIG += console c++17
CONFIG -= app_bundle
TARGET = input_history_probe
INCLUDEPATH += $$PWD/../../../src/common
SOURCES += main.cpp
HEADERS += $$PWD/../../../src/common/inputhistory.h
HEADERS += $$PWD/../../../src/common/historyedit.h
