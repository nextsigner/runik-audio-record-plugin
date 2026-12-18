# Plugin para grabar el micrófono y mezclar pistas en Runik (se carga en tiempo de ejecución).
# Compilar con el mismo Qt que Runik (6.11.1). Ver README.md
TEMPLATE = lib
CONFIG += plugin c++17 hide_symbols release
CONFIG -= debug debug_and_release
QT = core qml network
TARGET = runikaudiorecord

# Leer un mp3 y convertirlo lleva mucho cálculo: conviene velocidad
CONFIG -= optimize_size
QMAKE_CXXFLAGS_RELEASE -= -Oz -O2
QMAKE_CXXFLAGS_RELEASE += -O3

HEADERS += src/microfono.h src/audiorecordqml.h src/sonido.h src/mezclador.h \
           src/multipista.h src/transferencia.h src/plugin.h
SOURCES += src/microfono.cpp src/audiorecordqml.cpp src/sonido.cpp src/mezclador.cpp \
           src/multipista.cpp src/transferencia.cpp src/plugin.cpp
OTHER_FILES += plugin.json README.md compilar.sh main.qml

android {
    LIBS += -laaudio
    # Páginas de 16k (Android 15/16), igual que Runik
    QMAKE_LFLAGS += -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384
}
