QT += core gui quick quickcontrols2 network testlib dbus
CONFIG += c++17 testcase
TARGET = beam_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/airdrop_native.h ../src/backend.h ../src/theme.h ../src/translator.h
SOURCES += beam_tests.cpp ../src/airdrop_native.cpp ../src/backend.cpp ../src/theme.cpp ../src/translator.cpp
