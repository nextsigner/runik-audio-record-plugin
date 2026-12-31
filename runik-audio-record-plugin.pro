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

HEADERS += src/microfono.h src/audiorecordqml.h src/sonido.h src/colchon.h src/mezclador.h \
           src/multipista.h src/transferencia.h src/plugin.h src/mp3.h src/efectos.h src/ritmo.h src/ogg.h stb/stb_vorbis.h
SOURCES += src/microfono.cpp src/audiorecordqml.cpp src/sonido.cpp src/mezclador.cpp \
           src/multipista.cpp src/transferencia.cpp src/plugin.cpp src/mp3.cpp src/efectos.cpp src/ritmo.cpp src/ogg.cpp
# Codificador MP3 (shine, LGPL 2: ver shine/COPYING)
SOURCES += $$files(shine/*.c)
# Para leer .ogg: Vorbis (stb_vorbis, dominio público) y Opus (BSD: ver opus/COPYING)
SOURCES += stb/stb_vorbis.c $$files(opus/celt/*.c) $$files(opus/silk/*.c) $$files(opus/src/*.c)
INCLUDEPATH += opus/include opus/celt opus/silk opus/silk/float opus/src
# Cambiar el ritmo sin cambiar el tono: Signalsmith Stretch (MIT: ver signalsmith/LICENSE)
INCLUDEPATH += signalsmith
DEFINES += OPUS_BUILD VAR_ARRAYS HAVE_LRINTF HAVE_LRINT OPUS_EXPORT=
QMAKE_CFLAGS += -fsigned-char -funroll-loops
QMAKE_CFLAGS_RELEASE -= -Oz -O2
QMAKE_CFLAGS_RELEASE += -O3

OTHER_FILES += plugin.json README.md compilar.sh main.qml

linux:!android {        # Runik Linux: AAudio hecho con ALSA
    INCLUDEPATH += linux
    HEADERS += linux/aaudio/AAudio.h linux/aaudio/celular_usb.h
    SOURCES += linux/aaudio/aaudio_alsa.cpp linux/aaudio/celular_usb.cpp
    LIBS += -lasound
}
android {
    LIBS += -laaudio
    # Páginas de 16k (Android 15/16), igual que Runik
    QMAKE_LFLAGS += -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384
}
