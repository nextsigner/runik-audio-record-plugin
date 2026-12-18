#!/bin/sh
# Compila el plugin con qmake para Android y lo deja donde lo busca Runik:
#   lib/arm64-v8a/librunikaudiorecord.so     (64 bits: Moto g86, Edge 60)
#   lib/armeabi-v7a/librunikaudiorecord.so   (32 bits: radio del auto)
#
# Uso, desde la carpeta del repositorio:
#   sh compilar.sh          -> los dos
#   sh compilar.sh 64       -> solo 64 bits
#   sh compilar.sh 32       -> solo 32 bits
#
# Si no encuentra Qt o el NDK, indicarlos así:
#   QT=/ruta/a/Qt/6.11.1 ANDROID_NDK_ROOT=/ruta/al/ndk sh compilar.sh
#
# Qt tiene que ser el MISMO con el que se compila Runik.
set -e
cd "$(dirname "$0")"
AQUI=$(pwd)
QUE="${1:-todos}"
VERSION="${VERSION:-6.11.1}"

# ----- Qt -----
if [ -z "$QT" ]; then
    Q=$(find "$HOME" /opt -maxdepth 6 -path "*/$VERSION/android_*/bin/qmake" 2>/dev/null | head -n 1)
    [ -n "$Q" ] && QT=$(dirname "$(dirname "$(dirname "$Q")")")
fi
if [ -z "$QT" ] || [ ! -d "$QT" ]; then
    echo "compilar.sh: no encontré Qt $VERSION para Android."
    echo "Indicalo así: QT=/ruta/a/Qt/$VERSION sh compilar.sh"
    exit 1
fi
echo "Qt:  $QT"

# ----- NDK -----
if [ -z "$ANDROID_NDK_ROOT" ]; then
    for d in "$HOME/android-ndk-r27d" $(ls -d "$HOME"/Android/Sdk/ndk/* 2>/dev/null | sort -rV); do
        if [ -d "$d/toolchains/llvm" ]; then ANDROID_NDK_ROOT="$d"; break; fi
    done
fi
if [ -z "$ANDROID_NDK_ROOT" ] || [ ! -d "$ANDROID_NDK_ROOT" ]; then
    echo "compilar.sh: no encontré el NDK de Android."
    echo "Indicalo así: ANDROID_NDK_ROOT=/ruta/al/ndk sh compilar.sh"
    exit 1
fi
export ANDROID_NDK_ROOT
export ANDROID_SDK_ROOT="${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}"
echo "NDK: $ANDROID_NDK_ROOT"

compilar() {   # $1 = kit de Qt, $2 = ABI de Android
    QMAKE="$QT/$1/bin/qmake"
    if [ ! -x "$QMAKE" ]; then
        echo "compilar.sh: no está instalado el kit $1 en $QT"
        exit 1
    fi
    echo "== $2 =="
    rm -rf "build/$2"
    mkdir -p "build/$2" "lib/$2"
    ( cd "build/$2" && "$QMAKE" "$AQUI/runik-audio-record-plugin.pro" CONFIG+=release \
        && make -j"$(nproc)" )
    SO=$(find "build/$2" -name 'librunikaudiorecord*.so' -type f | head -n 1)
    if [ -z "$SO" ]; then
        echo "compilar.sh: no se generó la librería para $2"
        exit 1
    fi
    cp "$SO" "lib/$2/librunikaudiorecord.so"
    STRIP=$(ls "$ANDROID_NDK_ROOT"/toolchains/llvm/prebuilt/*/bin/llvm-strip 2>/dev/null | head -n 1)
    [ -n "$STRIP" ] && "$STRIP" --strip-unneeded "lib/$2/librunikaudiorecord.so"
    ls -la "lib/$2/librunikaudiorecord.so"
}

case "$QUE" in
    64) compilar android_arm64_v8a arm64-v8a ;;
    32) compilar android_armv7 armeabi-v7a ;;
    todos) compilar android_arm64_v8a arm64-v8a
           compilar android_armv7 armeabi-v7a ;;
    *) echo "Uso: sh compilar.sh [64|32]"; exit 1 ;;
esac

echo
echo "Listo. Para que Runik lo descargue, subir la carpeta lib:"
echo "  git add lib && git commit -m 'Plugin compilado' && git push"
