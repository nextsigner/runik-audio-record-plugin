# Plugin para grabar el micrófono en Runik (se carga en tiempo de ejecución).
# Compilar con el mismo Qt que Runik (6.11.1). Ver README.md
TEMPLATE = lib
CONFIG += plugin c++17 hide_symbols release
CONFIG -= debug debug_and_release
QT = core qml
TARGET = runikaudiorecord

HEADERS += src/microfono.h src/audiorecordqml.h src/plugin.h
SOURCES += src/microfono.cpp src/audiorecordqml.cpp src/plugin.cpp
OTHER_FILES += plugin.json README.md compilar.sh main.qml

android {
    LIBS += -laaudio
    # Páginas de 16k (Android 15/16), igual que Runik
    QMAKE_LFLAGS += -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384
}
