QT += core gui qml quick quickcontrols2 network dbus

CONFIG += c++17 release
TARGET = beam
TEMPLATE = app

HEADERS += \
    src/airdrop_native.h \
    src/backend.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/airdrop_native.cpp \
    src/main.cpp \
    src/backend.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
